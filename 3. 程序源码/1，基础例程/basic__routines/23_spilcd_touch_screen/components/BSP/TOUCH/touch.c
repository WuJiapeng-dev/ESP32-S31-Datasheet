/**
 ******************************************************************************
 * @file        touch.c
 * @version     V1.0
 * @brief       触摸屏 驱动代码
 ******************************************************************************
 * @attention   Waiken-Smart 慧勤智远
 * 
 * 实验平台:     慧勤智远 ESP32-S31 开发板
 ******************************************************************************
 */

#include "touch.h"
#include "ft6336.h"


/* 触摸屏控制器初始化参数 */
_m_tp_dev tp_dev =
{
    .init = tp_init,
    .scan = 0,
    .x = {0},
    .y = {0},
    .sta = 0,
    .touchtype = 0x00,
    .ic_type = TOUCH_IC_GT9XXX
};

/**
 * @brief       读取触摸IC的ID,判断使用的是FT6336还是GT9xxx
 * @param       无
 * @retval      TOUCH_IC_FT6336:FT6336触摸IC
 *              TOUCH_IC_GT9XXX:GT9xxx系列触摸IC(读不到FT6336ID时默认按GT处理)
 */
uint8_t touch_ic_detect(void)
{
    uint8_t id = 0;
    uint8_t i;

    /* 检测需要用到I2C总线, 未初始化时先初始化 */
    if (bus_handle == NULL)
    {
        ESP_ERROR_CHECK(myiic_init());
    }

    for (i = 0; i < 3; i++)
    {
        if (ft6336_read_id(&id) == ESP_OK && id == FT6336_CHIP_ID)
        {
            return TOUCH_IC_FT6336;
        }

        vTaskDelay(pdMS_TO_TICKS(10));
    }

    return TOUCH_IC_GT9XXX;
}

/**
 * @brief       触摸屏初始化
 * @param       无
 * @retval      0,触摸屏初始化成功
 *              1,触摸屏有问题
 */
esp_err_t tp_init(void)
{
    esp_err_t ret;

    tp_dev.touchtype = 0;                      /* 默认设置竖屏 */
    tp_dev.touchtype |= spilcddev.dir & 0X01;  /* 根据LCD判定是横屏还是竖屏 */

    if (tp_dev.ic_type == TOUCH_IC_FT6336)     /* 根据检测到的触摸IC型号选择驱动 */
    {
        ret = ft6336_init();                   /* 初始化FT6336器件 */
        if (ret != ESP_OK)
        {
            ESP_LOGE("TOUCH", "FT6336 init failed, touch screen unavailable");
            return ret;
        }

        tp_dev.scan = ft6336_scan;          /* 扫描函数指向FT6336触摸屏扫描 */
    }
    else
    {
        ret = gt9xxx_init();                /* 初始化gt9xxx器件 */
        if (ret != ESP_OK)
        {
            ESP_LOGE("TOUCH", "GT9XXX init failed, touch screen unavailable");
            return ret;
        }

        tp_dev.scan = gt9xxx_scan;          /* 扫描函数指向GT触摸屏扫描 */
    }

    tp_dev.touchtype |= 0X80;               /* 电容屏 */
    return ESP_OK;
}
