/**
 ******************************************************************************
 * @file        rgb_lcd.c
 * @version     V1.0
 * @brief       rgblcd驱动代码
 ******************************************************************************
 * @attention   Waiken-Smart 慧勤智远
 *
 * 实验平台:     慧勤智远 ESP32-S31 开发板
 ******************************************************************************
 */

#include "rgb_lcd.h"
#include "lcd.h"
#include "esp_rom_sys.h"
#include <inttypes.h>

static const char *rgb_lcd_tag = "rgb_lcd";

/**
 * @brief       填充RGB数据线引脚
 * @param       data_gpio_nums:数据线引脚数组
 * @retval      无
 */
static void rgb_lcd_fill_data_gpio_nums(gpio_num_t data_gpio_nums[16])
{
    data_gpio_nums[0]  = LCD_PIN_NUM_DATA0;
    data_gpio_nums[1]  = LCD_PIN_NUM_DATA1;
    data_gpio_nums[2]  = LCD_PIN_NUM_DATA2;
    data_gpio_nums[3]  = LCD_PIN_NUM_DATA3;
    data_gpio_nums[4]  = LCD_PIN_NUM_DATA4;
    data_gpio_nums[5]  = LCD_PIN_NUM_DATA5;
    data_gpio_nums[6]  = LCD_PIN_NUM_DATA6;
    data_gpio_nums[7]  = LCD_PIN_NUM_DATA7;
    data_gpio_nums[8]  = LCD_PIN_NUM_DATA8;
    data_gpio_nums[9]  = LCD_PIN_NUM_DATA9;
    data_gpio_nums[10] = LCD_PIN_NUM_DATA10;
    data_gpio_nums[11] = LCD_PIN_NUM_DATA11;
    data_gpio_nums[12] = LCD_PIN_NUM_DATA12;
    data_gpio_nums[13] = LCD_PIN_NUM_DATA13;
    data_gpio_nums[14] = LCD_PIN_NUM_DATA14;
    data_gpio_nums[15] = LCD_PIN_NUM_DATA15;
}

/**
 * @brief       读取屏幕ID
 * @note        利用RGB数据线中R/G/B的最高位(R7/G7/B7)识别屏幕, 必须在RGB外设初始化之前调用
 * @param       无
 * @retval      屏幕ID
 */
uint8_t rgb_lcd_read_id(void)
{
    uint8_t m0, m1, m2;
    uint8_t id;

    gpio_config_t gpio_init_struct = {0};
    gpio_init_struct.intr_type    = GPIO_INTR_DISABLE;          /* 失能引脚中断 */
    gpio_init_struct.mode         = GPIO_MODE_INPUT;            /* 输入模式 */
    gpio_init_struct.pull_up_en   = GPIO_PULLUP_ENABLE;         /* 使能上拉 */
    gpio_init_struct.pull_down_en = GPIO_PULLDOWN_DISABLE;      /* 失能下拉 */
    gpio_init_struct.pin_bit_mask = (1ull << LCD_PIN_NUM_ID_M0) | (1ull << LCD_PIN_NUM_ID_M1) | (1ull << LCD_PIN_NUM_ID_M2);
    ESP_ERROR_CHECK(gpio_config(&gpio_init_struct));            /* 配置ID引脚 */

    esp_rom_delay_us(1000);                                     /* 等待引脚电平稳定 */

    m0 = gpio_get_level(LCD_PIN_NUM_ID_M0);                     /* 读取M0(R7) */
    m1 = gpio_get_level(LCD_PIN_NUM_ID_M1);                     /* 读取M1(G7) */
    m2 = gpio_get_level(LCD_PIN_NUM_ID_M2);                     /* 读取M2(B7) */
    id = (uint8_t)((m2 << 2) | (m1 << 1) | m0);                 /* 组合成屏幕ID */

    gpio_init_struct.mode         = GPIO_MODE_DISABLE;          /* 关闭输入 */
    gpio_init_struct.pull_up_en   = GPIO_PULLUP_DISABLE;        /* 关闭上拉 */
    ESP_ERROR_CHECK(gpio_config(&gpio_init_struct));            /* 释放ID引脚, 之后由RGB外设接管 */

    ESP_LOGI(rgb_lcd_tag, "RGB屏幕ID:%d (M2:M1:M0 = %d:%d:%d)", id, m2, m1, m0);    /* 串口打印屏幕ID */

    return id;
}

/**
 * @brief       根据屏幕ID选择时序
 * @param       id: 屏幕ID   timing : 时序参数
 * @retval      无
 */
static void rgb_lcd_select_timing(uint8_t id, esp_lcd_rgb_timing_t *timing)
{
    if (id == RGB_LCD_ID_480272)                          /* 4.3寸 480×272 RGB屏 */
    {
        timing->pclk_hz           = 9 * 1000 * 1000;        /* 像素时钟(Hz) */
        timing->h_res             = 480;                    /* 水平有效像素 */
        timing->v_res             = 272;                    /* 垂直有效行数 */
        timing->hsync_pulse_width = 4;                      /* 水平同步脉冲宽度(HSW) */
        timing->hsync_back_porch  = 43;                     /* 水平后廊(HBP) */
        timing->hsync_front_porch = 8;                      /* 水平前廊(HFP) */
        timing->vsync_pulse_width = 4;                      /* 垂直同步脉冲宽度(VSW) */
        timing->vsync_back_porch  = 12;                     /* 垂直后廊(VBP) */
        timing->vsync_front_porch = 8;                      /* 垂直前廊(VFP) */
        timing->flags.pclk_active_neg = true;               /* 数据在PCLK下降沿输出 */
    }
    else if (id == RGB_LCD_ID_1024600)                      /* 7寸 1024×600 RGB屏 */
    {
        timing->pclk_hz           = 30 * 1000 * 1000;     /* 像素时钟(Hz) */
        timing->h_res             = 1024;                   /* 水平有效像素 */
        timing->v_res             = 600;                    /* 垂直有效行数 */
        timing->hsync_pulse_width = 20;                     /* 水平同步脉冲宽度(HSW) */
        timing->hsync_back_porch  = 160;                    /* 水平后廊(HBP) */
        timing->hsync_front_porch = 140;                    /* 水平前廊(HFP) */
        timing->vsync_pulse_width = 6;                      /* 垂直同步脉冲宽度(VSW) */
        timing->vsync_back_porch  = 23;                     /* 垂直后廊(VBP) */
        timing->vsync_front_porch = 6;                      /* 垂直前廊(VFP) */
        timing->flags.pclk_active_neg = true;               /* 数据在PCLK下降沿输出 */
    }
    else                                                    /* 4.3寸 800*480 RGB屏 */
    {
        timing->pclk_hz           = 25 * 1000 * 1000;       /* 像素时钟: 25MHz */
        timing->h_res             = 800;                    /* 水平有效像素 */
        timing->v_res             = 480;                    /* 垂直有效行数 */
        timing->hsync_pulse_width = 48;                     /* 水平同步脉冲宽度(HSW) */
        timing->hsync_back_porch  = 88;                     /* 水平后廊(HBP) */
        timing->hsync_front_porch = 40;                     /* 水平前廊(HFP) */
        timing->vsync_pulse_width = 3;                      /* 垂直同步脉冲宽度(VSW) */
        timing->vsync_back_porch  = 32;                     /* 垂直后廊(VBP) */
        timing->vsync_front_porch = 13;                     /* 垂直前廊(VFP) */
        timing->flags.pclk_active_neg = true;               /* 数据在PCLK下降沿输出 */
    }
}

/**
 * @brief       新建rgblcd句柄,并配置参数
 * @param       timing:屏幕时序参数
 * @param       panel_handle:RGB LCD屏句柄
 * @retval      ESP_OK:创建成功
 */
static esp_err_t rgb_lcd_new_panel(const esp_lcd_rgb_timing_t *timing, esp_lcd_panel_handle_t *panel_handle)
{
    ESP_RETURN_ON_FALSE(timing && panel_handle, ESP_ERR_INVALID_ARG, rgb_lcd_tag, "invalid argument");
    ESP_RETURN_ON_FALSE(timing->pclk_hz && timing->h_res && timing->v_res, ESP_ERR_INVALID_ARG, rgb_lcd_tag,
                        "timing not filled, check rgb_lcd_select_timing()");      /* 该ID的时序还未填写 */

    /* 7寸1024x600屏像素时钟高(PSRAM读取约102MB/s), 帧缓冲在PSRAM易触发LCD underrun;
     * 给该屏分配内部SRAM弹跳缓冲, 让DMA从SRAM取数(bb_size须能整除帧大小: 600/20=30) */
    size_t bounce_px = 0;
    if (timing->h_res == 1024 && timing->v_res == 600)
    {
        bounce_px = timing->h_res * 20;                 /* 20行像素 */
    }

    esp_lcd_rgb_panel_config_t panel_config = {
        .clk_src               = LCD_CLK_SRC_PLL160M,     /* 时钟源 */
        .dma_burst_size        = 64,                      /* DMA突发传输64字节 */
        .data_width            = 16,                      /* RGB565并行16线 */
        .in_color_format       = LCD_COLOR_FMT_RGB565,    /* 颜色格式 */
        .num_fbs               = LCD_RGB_PANEL_NUM_FBS,   /* 帧缓冲区数量 */
        .bounce_buffer_size_px = bounce_px,               /* 弹跳缓冲(仅7寸屏启用) */
        .disp_gpio_num         = -1,                      /* -1:不使用显示使能引脚 */
        .pclk_gpio_num         = LCD_PIN_NUM_PCLK,        /* PCLK引脚 */
        .vsync_gpio_num        = LCD_PIN_NUM_VSYNC,       /* VSYNC引脚 */
        .hsync_gpio_num        = LCD_PIN_NUM_HSYNC,       /* HSYNC引脚 */
        .de_gpio_num           = LCD_PIN_NUM_DE,          /* DE引脚 */
        .timings               = *timing,                 /* 时序参数(根据屏幕ID选择) */
        .flags.fb_in_psram     = true,                    /* 帧缓冲分配在PSRAM */
    };

    rgb_lcd_fill_data_gpio_nums(panel_config.data_gpio_nums);   /* 填充数据线引脚 */

    return esp_lcd_new_rgb_panel(&panel_config, panel_handle);
}

/**
 * @brief       rgb_lcd初始化
 * @param       无
 * @retval      LCD控制句柄
 */
esp_lcd_panel_handle_t rgb_lcd_init(void)
{
    esp_lcd_panel_handle_t rgb_lcd_ctrl_panel;                  /* RGB LCD控制句柄 */
    esp_lcd_rgb_timing_t timing = {0};                          /* 屏幕时序 */
    uint8_t id;                                                 /* 屏幕ID */

    id = rgb_lcd_read_id();                                     /* 读取屏幕ID */
    rgb_lcd_select_timing(id, &timing);                         /* 根据屏幕ID选择时序 */

    ESP_ERROR_CHECK(rgb_lcd_new_panel(&timing, &rgb_lcd_ctrl_panel));   /* 新建RGB LCD面板 */
    ESP_ERROR_CHECK(esp_lcd_panel_reset(rgb_lcd_ctrl_panel));   /* 复位RGB LCD屏 */
    ESP_ERROR_CHECK(esp_lcd_panel_init(rgb_lcd_ctrl_panel));    /* 初始化RGB LCD屏(启动DMA) */

    lcddev.id     = id;                                         /* 屏幕ID */
    lcddev.width  = timing.h_res;                               /* 宽度 */
    lcddev.height = timing.v_res;                               /* 高度 */
    lcddev.dir    = 1;                                          /* 1,横屏 */
    ESP_LOGI(rgb_lcd_tag, "RGB屏幕参数: %" PRIu32 "x%" PRIu32 ", pclk:%" PRIu32 "Hz", timing.h_res, timing.v_res, timing.pclk_hz);

    return rgb_lcd_ctrl_panel;
}
