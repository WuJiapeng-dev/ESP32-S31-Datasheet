/**
 ******************************************************************************
 * @file        ppa.c
 * @version     V1.0
 * @brief       PPA 驱动
 ******************************************************************************
 * @attention   Waiken-Smart 慧勤智远
 *
 * 实验平台:     慧勤智远 ESP32-S31 开发板
 ******************************************************************************
 */

#include <string.h>
#include "ppa.h"
#include "driver/ppa.h"
#include "esp_heap_caps.h"
#include "esp_log.h"


static const char *PPA_TAG = "ppa";
static ppa_client_handle_t s_ppa_srm_handle = NULL;             /* PPA SRM 客户端句柄 */
static void *s_out_buf = NULL;                                  /* 缩放输出缓存(PPA DMA目标) */
static size_t s_out_buf_size = 0;                               /* 缩放输出缓存实际大小 */

/* PPA缩放系数的整数与小数部分为4bit, 即1/16精度 */
#define PPA_SCALE_FRAG_MAX      16
#define PPA_SCALE_Q_MAX         (16 * PPA_SCALE_FRAG_MAX - 1)   /* 最大15.9375倍(q=255) */

/* 输出缓存需要按缓存行对齐(ESP32-S31的L1 D-Cache行大小为64字节) */
#define PPA_MEM_ALIGN           64

/**
 * @brief       注册PPA SRM客户端
 * @note        同一个客户端可以反复执行缩放事务, 不需要每次缩放都注册.
 *              使用阻塞模式, 函数返回时本次缩放已经完成.
 * @param       无
 * @retval      ESP_OK:成功; 其他:失败
 */
esp_err_t ppa_init(void)
{
    if (s_ppa_srm_handle != NULL)           /* 已经注册过, 直接返回 */
    {
        return ESP_OK;
    }

    ppa_client_config_t config = {
        .oper_type = PPA_OPERATION_SRM,     /* 使用缩放/旋转/镜像功能 */
        .max_pending_trans_num = 1,         /* 阻塞模式下一个挂起事务即可 */
    };

    esp_err_t ret = ppa_register_client(&config, &s_ppa_srm_handle);

    if (ret != ESP_OK)
    {
        ESP_LOGE(PPA_TAG, "register client failed: %s", esp_err_to_name(ret));
    }

    return ret;
}

/**
 * @brief       注销PPA SRM客户端并释放输出缓存
 * @note        调用前必须保证没有正在进行的PPA事务(本模块全部使用阻塞模式).
 * @param       无
 * @retval      ESP_OK:成功; 其他:失败
 */
esp_err_t ppa_deinit(void)
{
    esp_err_t ret = ESP_OK;

    if (s_out_buf != NULL)                  /* 释放缩放输出缓存 */
    {
        heap_caps_free(s_out_buf);
        s_out_buf = NULL;
        s_out_buf_size = 0;
    }

    if (s_ppa_srm_handle != NULL)           /* 注销PPA客户端 */
    {
        ret = ppa_unregister_client(s_ppa_srm_handle);
        s_ppa_srm_handle = NULL;
    }

    return ret;
}

/**
 * @brief       获取按缓存行对齐的缩放输出缓存
 * @param       size: 本帧缩放结果需要的字节数(w * h * 2)
 * @param       buf : 返回缓存地址
 * @retval      ESP_OK:成功; ESP_ERR_NO_MEM:内存不足
 */
static esp_err_t ppa_get_out_buf(size_t size, void **buf)
{
    /* 按缓存行向上取整, 满足PPA对buffer_size的对齐要求 */
    size = (size + PPA_MEM_ALIGN - 1) & ~(size_t)(PPA_MEM_ALIGN - 1);

    if (size > s_out_buf_size)              /* 当前缓存不够大, 重新申请 */
    {
        /* 地址按64字节对齐, 大小也按64字节对齐, 是PPA的要求 */
        void *new_buf = heap_caps_aligned_calloc(PPA_MEM_ALIGN, 1, size,
                                                 MALLOC_CAP_SPIRAM | MALLOC_CAP_DMA | MALLOC_CAP_8BIT);

        if (new_buf == NULL)
        {
            ESP_LOGE(PPA_TAG, "no mem for out buffer:%u", (unsigned)size);
            return ESP_ERR_NO_MEM;
        }

        if (s_out_buf != NULL)              /* 释放旧的较小缓存 */
        {
            heap_caps_free(s_out_buf);
        }

        s_out_buf = new_buf;
        s_out_buf_size = size;
    }

    *buf = s_out_buf;

    return ESP_OK;
}

/**
 * @brief       计算PPA量化后的缩放系数(1/16精度)
 * @note        返回的 q 满足: 实际缩放倍数 = q / 16.
 *              PPA硬件内部把缩放系数拆成 "整数部分 + 4bit小数部分",
 *              等价于 scale = q / 16. 这里提前用整数 q 表示,
 *              后面计算输出尺寸时就能和PPA驱动的公式保持一致.
 * @param       src_w : 源图像宽度
 * @param       src_h : 源图像高度
 * @param       max_w : 输出区域最大宽度
 * @param       max_h : 输出区域最大高度
 * @retval      缩放系数q(1~255); 0表示参数错误
 */
static uint32_t ppa_calc_scale_q(uint32_t src_w, uint32_t src_h, uint32_t max_w, uint32_t max_h)
{
    if ((src_w == 0) || (src_h == 0) || (max_w == 0) || (max_h == 0))
    {
        return 0;
    }

    /* 分别计算横向和纵向最多能放大/缩小多少倍 */
    float scale_x = (float)max_w / src_w;
    float scale_y = (float)max_h / src_h;

    /* 取较小的比例, 保证缩放后宽高比不变, 并且宽高都不超出可用区域 */
    float scale = (scale_x < scale_y) ? scale_x : scale_y;

    /* 量化到1/16精度. 向下取整, 保证输出尺寸不会超过 max_w/max_h */
    uint32_t q = (uint32_t)(scale * PPA_SCALE_FRAG_MAX);

    if (q == 0)                             /* 至少放大/缩小1/16倍 */
    {
        q = 1;
    }

    if (q > PPA_SCALE_Q_MAX)                /* 限制在PPA可表达的范围内 */
    {
        q = PPA_SCALE_Q_MAX;
    }

    /* 极小的源图像量化后可能变成0像素, 逐步增大q直到输出尺寸不为0 */
    while ((q < PPA_SCALE_Q_MAX) && (((q * src_w) / PPA_SCALE_FRAG_MAX) == 0 || ((q * src_h) / PPA_SCALE_FRAG_MAX) == 0))
    {
        q++;
    }

    return q;
}

/**
 * @brief       计算保持宽高比、且能放进 max_w×max_h 的 PPA 缩放参数
 * @param       src_w   : 源图像宽度
 * @param       src_h   : 源图像高度
 * @param       max_w   : 输出区域最大宽度
 * @param       max_h   : 输出区域最大高度
 * @param       out_w   : 实际输出宽度
 * @param       out_h   : 实际输出高度
 * @param       scale_q : 量化后的缩放系数, 实际缩放倍数 = scale_q / 16
 * @retval      ESP_OK:成功; ESP_ERR_INVALID_ARG:参数错误
 */
esp_err_t ppa_calc_scaled_size(uint32_t src_w, uint32_t src_h,
                               uint32_t max_w, uint32_t max_h,
                               uint32_t *out_w, uint32_t *out_h,
                               uint32_t *scale_q)
{
    /* 先得到保持宽高比、且不超出可用区域的量化缩放系数 */
    uint32_t q = ppa_calc_scale_q(src_w, src_h, max_w, max_h);

    if (q == 0)
    {
        return ESP_ERR_INVALID_ARG;
    }

    /* 由量化系数反推实际输出像素尺寸: out = q * src / 16 */
    uint32_t w = q * src_w / PPA_SCALE_FRAG_MAX;
    uint32_t h = q * src_h / PPA_SCALE_FRAG_MAX;

    if ((w == 0) || (h == 0) || (w > max_w) || (h > max_h))
    {
        return ESP_ERR_INVALID_ARG;
    }

    if (out_w)
    {
        *out_w = w;
    }

    if (out_h)
    {
        *out_h = h;
    }

    if (scale_q)
    {
        *scale_q = q;                       /* 调用者保存q, 缩放时直接复用 */
    }

    return ESP_OK;
}

/**
 * @brief       用PPA把RGB565图像按指定缩放系数写入目标缓冲区的指定位置
 * @param       src       : 源图像(RGB565)
 * @param       src_w     : 源图像宽度(像素)
 * @param       src_h     : 源图像高度(像素)
 * @param       scale_q   : 缩放系数(1/16精度), 来自 ppa_calc_scaled_size
 * @param       dst       : 目标缓冲区基地址(RGB565)
 * @param       dst_stride: 目标缓冲区每行像素数(可以大于输出宽度, 例如LCD整屏宽度)
 * @param       dst_h     : 目标缓冲区高度(像素)
 * @param       x         : 输出块左上角X坐标(相对dst基地址)
 * @param       y         : 输出块左上角Y坐标(相对dst基地址)
 * @param       out_w     : 实际输出宽度(可为NULL)
 * @param       out_h     : 实际输出高度(可为NULL)
 * @retval      ESP_OK:成功; 其他:失败
 */
esp_err_t ppa_scale_rgb565(const void *src, uint32_t src_w, uint32_t src_h, uint32_t scale_q,
                           void *dst, uint32_t dst_stride, uint32_t dst_h,
                           uint32_t x, uint32_t y,
                           uint32_t *out_w, uint32_t *out_h)
{
    if ((s_ppa_srm_handle == NULL) || (src == NULL) || (dst == NULL))
    {
        return ESP_ERR_INVALID_STATE;
    }

    if ((scale_q == 0) || (scale_q > PPA_SCALE_Q_MAX) || (src_w == 0) || (src_h == 0))
    {
        return ESP_ERR_INVALID_ARG;
    }

    /* 由量化系数计算PPA实际输出尺寸 */
    uint32_t w = scale_q * src_w / PPA_SCALE_FRAG_MAX;
    uint32_t h = scale_q * src_h / PPA_SCALE_FRAG_MAX;

    /* 输出块必须完整落在目标缓冲区范围内 */
    if ((w == 0) || (h == 0) || ((x + w) > dst_stride) || ((y + h) > dst_h))
    {
        return ESP_ERR_INVALID_ARG;
    }

    /*
     * PPA的输出buffer必须按缓存行对齐, 调用者的dst不一定满足,
     * 所以先缩放到模块内部的64字节对齐缓存, 再拷贝到dst.
     */
    void *out_buf = NULL;
    size_t out_size = (size_t)w * h * sizeof(uint16_t);

    if (ppa_get_out_buf(out_size, &out_buf) != ESP_OK)
    {
        return ESP_ERR_NO_MEM;
    }

    /* PPA 配置 */
    ppa_srm_oper_config_t srm_config = {
        /* ---------- 输入图像 ---------- */
        .in = {
            .buffer         = src,                          /* 输入缓冲区: JPEG解码后的完整RGB565帧 */
            .pic_w          = src_w,                        /* 输入图像每行像素数 */
            .pic_h          = src_h,                        /* 输入图像总高度 */
            .block_w        = src_w,                        /* 要处理的块宽度: 整幅图像 */
            .block_h        = src_h,                        /* 要处理的块高度: 整幅图像 */
            .block_offset_x = 0,                            /* 块在输入图中的X偏移 */
            .block_offset_y = 0,                            /* 块在输入图中的Y偏移 */
            .srm_cm         = PPA_SRM_COLOR_MODE_RGB565,    /* 输入颜色格式: RGB565, 与JPEG解码输出一致 */
        },
        /* ---------- 输出图像 ---------- */
        .out = {
            .buffer         = out_buf,                      /* 输出缓冲区 */
            .buffer_size    = s_out_buf_size,               /* 输出缓冲区实际大小 */
            .pic_w          = w,                            /* 输出图像每行像素数  */
            .pic_h          = h,                            /* 输出图像总高度  */
            .block_offset_x = 0,                            /* 输出块在输出图中的X偏移 */
            .block_offset_y = 0,                            /* 输出块在输出图中的Y偏移 */
            .srm_cm         = PPA_SRM_COLOR_MODE_RGB565,    /* 输出颜色格式: RGB565 */
        },
        /* ---------- 旋转/缩放/镜像 ---------- */
        .rotation_angle = PPA_SRM_ROTATION_ANGLE_0,             /* 旋转角度: 不旋转 */
        .scale_x        = (float)scale_q / PPA_SCALE_FRAG_MAX,  /* 横向缩放倍数 = q/16 */
        .scale_y        = (float)scale_q / PPA_SCALE_FRAG_MAX,  /* 纵向缩放倍数 = q/16, 与横向相同以保持宽高比 */
        .mirror_x       = 0,                                    /* 不进行水平镜像 */
        .mirror_y       = 0,                                    /* 不进行垂直镜像 */
        /* ---------- 输入数据操作 ---------- */
        .rgb_swap       = 0,                                    /* 不交换R/B分量 */
        .byte_swap      = 0,                                    /* 不交换字节序 */
        .alpha_update_mode = PPA_ALPHA_NO_CHANGE,               /* alpha值不做处理 */
        .alpha_fix_val  = 0,                                    /* 仅在PPA_ALPHA_FIX_VALUE模式下使用, 此处无效 */
        /* ---------- 事务属性 ---------- */    
        .mode           = PPA_TRANS_MODE_BLOCKING,              /* 阻塞模式: 函数返回时缩放已经完成 */
        .user_data      = NULL,                                 /* 不使用事务完成回调 */
    };

    esp_err_t ret = ppa_do_scale_rotate_mirror(s_ppa_srm_handle, &srm_config);

    if (ret != ESP_OK)
    {
        ESP_LOGE(PPA_TAG, "scale failed: %s", esp_err_to_name(ret));
        return ret;
    }

    /* 把缩放后的图像拷贝到目标缓冲区 */
    uint16_t *dst_row = (uint16_t *)dst + (size_t)y * dst_stride + x;   /* 目标块左上角 */
    const uint16_t *src_row = (const uint16_t *)out_buf;                /* 源图像第0行 */

    for (uint32_t i = 0; i < h; i++)
    {
        memcpy(dst_row, src_row, (size_t)w * sizeof(uint16_t));         /* 拷贝一行 */
        dst_row += dst_stride;                                          /* 目标移到下一行 */
        src_row += w;                                                   /* 源移到下一行 */
    }

    if (out_w)
    {
        *out_w = w;
    }

    if (out_h)
    {
        *out_h = h;
    }

    return ESP_OK;
}
