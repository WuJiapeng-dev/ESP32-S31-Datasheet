/**
 ******************************************************************************
 * @file        mjpeg.c
 * @version     V1.0
 * @brief       MJPEG视频处理 代码
 ******************************************************************************
 * @attention   Waiken-Smart 慧勤智远
 *
 * 实验平台:     慧勤智远 ESP32-S31 开发板
 ******************************************************************************
 */

#include "mjpeg.h"
#include "lcd.h"
#include "ppa.h"
#include "driver/jpeg_decode.h"
#include "esp_heap_caps.h"
#include "esp_log.h"


static jpeg_decoder_handle_t jpgd_handle;               /* JPEG解码器句柄 */

static const jpeg_decode_cfg_t decode_cfg_rgb = {       /* JPEG解码器配置参数 */
    .output_format = JPEG_DECODE_OUT_FORMAT_RGB565,     /* 解码输出的颜色格式RGB565 */
    .rgb_order     = JPEG_DEC_RGB_ELEMENT_ORDER_BGR,    /* 解码输出的RGB顺序 */
};

/* 缩放显示相关变量 */
static uint32_t disp_w = 0;                             /* 目标显示宽度(PPA量化后的实际宽度) */
static uint32_t disp_h = 0;                             /* 目标显示高度(PPA量化后的实际高度) */
static uint32_t disp_scale_q = 0;                       /* PPA缩放系数(1/16精度) */
static int disp_x_off = 0;                              /* 目标显示X偏移 */
static int disp_y_off = 0;                              /* 目标显示Y偏移 */

#define UI_RESERVED_HEIGHT  110                         /* 顶部UI保留高度(像素) */

/**
 * @brief       初始化JPEG解码器和PPA缩放模块
 * @param       width: 视频源图像的宽度
 * @param       height: 视频源图像的高度
 * @param       malloc_size: 申请到BUF大小
 * @retval      JPEG解码器申请到内存的地址, NULL表示失败
 */
uint8_t *mjpegdec_init(uint32_t width, uint32_t height, uint32_t *malloc_size)
{
    jpeg_decode_engine_cfg_t decode_eng_cfg = {                                 /* JPEG解码器引擎配置 */
        .intr_priority = 0,                                                     /* 中断优先级,0选择默认 */
        .timeout_ms    = -1,                                                    /* 超时时间 */
    };

    if (ppa_init() != ESP_OK)                                                   /* 注册PPA SRM客户端 */
    {
        ESP_LOGE("mjpeg", "ppa init failed");
        return NULL;
    }

    if (jpeg_new_decoder_engine(&decode_eng_cfg, &jpgd_handle) != ESP_OK)       /* 安装JPEG解码器驱动 */
    {
        ESP_LOGE("mjpeg", "jpeg engine init failed");
        ppa_deinit();
        return NULL;
    }

    if (lcddev.height <= UI_RESERVED_HEIGHT)
    {
        ESP_LOGE("mjpeg", "lcd height is too small");
        goto init_failed;
    }

    /* 计算最佳显示尺寸: 尽量填满屏幕宽度, 保持宽高比, 顶部留UI空间 */
    uint32_t avail_h = lcddev.height - UI_RESERVED_HEIGHT;

    if (ppa_calc_scaled_size(width, height, lcddev.width, avail_h,
                             &disp_w, &disp_h, &disp_scale_q) != ESP_OK)
    {
        ESP_LOGE("mjpeg", "invalid video size:%ux%u", (unsigned)width, (unsigned)height);
        goto init_failed;
    }

    /* 计算居中偏移 */
    disp_x_off = (int)(lcddev.width - disp_w) / 2;
    disp_y_off = (int)(UI_RESERVED_HEIGHT + (avail_h - disp_h) / 2);
    ESP_LOGI("mjpeg", "视频缩放(PPA): %ux%u -> %ux%u, 偏移(%d,%d)",
             (unsigned)width, (unsigned)height, (unsigned)disp_w, (unsigned)disp_h, disp_x_off, disp_y_off);

    /* 输出缓冲区: RGB565, 行宽按32像素对齐(硬件JPEG的MCU对齐要求) */
    uint32_t buf_w = (width + 31) & ~31u;
    uint32_t buf_h = (height + 31) & ~31u;
    jpeg_decode_memory_alloc_cfg_t rx_mem_cfg = {
        .buffer_direction = JPEG_DEC_ALLOC_OUTPUT_BUFFER,
    };
    uint8_t *dec_buf = (uint8_t *)jpeg_alloc_decoder_mem(buf_w * buf_h * 2, &rx_mem_cfg, (size_t *)malloc_size);

    if (dec_buf == NULL)
    {
        ESP_LOGE("mjpeg", "jpeg decode buffer alloc failed");
        goto init_failed;
    }

    return dec_buf;

init_failed:
    ESP_ERROR_CHECK(jpeg_del_decoder_engine(jpgd_handle));
    ppa_deinit();
    return NULL;
}

/**
 * @brief       解码一副JPEG图片并用PPA缩放显示
 * @param       inbuf: jpeg数据流数组
 * @param       inbuf_size: jpeg数据流大小
 * @param       outbuf: jpeg解码器申请的内存缓冲区
 * @param       outbuf_size: jpeg解码器申请到内存大小
 * @param       width: 视频源图像宽度
 * @param       height: 视频源图像高度
 * @retval      0,成功; 1,错误帧/解码错误/显示错误
 */
uint8_t mjpegdec_decode(uint8_t *inbuf, uint32_t inbuf_size,  uint8_t *outbuf, uint32_t outbuf_size, uint32_t width, uint32_t height)
{
    if (inbuf_size == 0)    /* 帧错误,跳过解码 */
    {
        return 1;
    }

    static uint32_t out_size = 0;
    esp_err_t ret = jpeg_decoder_process(jpgd_handle, &decode_cfg_rgb, inbuf, inbuf_size, outbuf, outbuf_size, &out_size);  /* 解码JPEG图片 */

    if ((ret != ESP_OK) || (out_size == 0))     /* 解码失败或长度错误(跳过这一帧, 不中断播放) */
    {
        return 1;
    }

    void *fb = lcd_get_frame_buffer();          /* 当前正在显示的帧缓冲区 */

    if (fb == NULL)
    {
        return 1;
    }

    uint32_t draw_w = 0;
    uint32_t draw_h = 0;
    ret = ppa_scale_rgb565(outbuf, width, height, disp_scale_q,
                           fb, lcddev.width, lcddev.height,
                           (uint32_t)disp_x_off, (uint32_t)disp_y_off,
                           &draw_w, &draw_h);    /* PPA硬件缩放后写入LCD帧缓冲区 */

    if (ret != ESP_OK)
    {
        return 1;
    }

    /* 绘制缓冲落在帧缓冲区范围内, 驱动只做cache回写, 不再拷贝一遍 */
    esp_lcd_panel_draw_bitmap(lcddev.lcd_panel_handle, disp_x_off, disp_y_off,
                              disp_x_off + draw_w, disp_y_off + draw_h, (uint8_t *)fb);

    return 0;
}

/**
 * @brief       卸载JPEG解码器/PPA模块并释放内存
 * @param       buf: JPEG解码器申请的内存
 * @retval      无
 */
void mjpegdec_free(uint8_t *buf)
{
    if (buf != NULL)
    {
        heap_caps_free(buf);                    /* 释放JPEG解码器申请的内存 */
    }

    /* 重置缩放参数 */
    disp_w = 0;
    disp_h = 0;
    disp_scale_q = 0;
    disp_x_off = 0;
    disp_y_off = 0;

    if (jpgd_handle != NULL)
    {
        ESP_ERROR_CHECK(jpeg_del_decoder_engine(jpgd_handle));  /* 卸载JPEG解码器引擎 */
        jpgd_handle = NULL;
    }

    ppa_deinit();                               /* 注销PPA客户端 */
}
