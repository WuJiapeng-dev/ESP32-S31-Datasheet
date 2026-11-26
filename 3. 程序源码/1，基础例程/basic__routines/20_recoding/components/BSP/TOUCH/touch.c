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
#include "rgb_lcd.h"        

/* 触摸屏控制器初始化参数 */
_m_tp_dev tp_dev =
{
    .init = tp_init,
    .scan = 0,
    .x = {0},
    .y = {0},
    .sta = 0,
    .touchtype = 0x00
};

/**
 * @brief       触摸屏初始化
 * @note        根据屏幕ID(lcddev.id)选择触摸驱动, 因此必须在lcd_init()之后调用:             
 * @param       无
 * @retval      ESP_OK:触摸屏初始化成功; 其他:FT5446U初始化失败
 */
esp_err_t tp_init(void)
{
    esp_err_t ret = ESP_OK;

    tp_dev.touchtype = 0;                      /* 默认设置竖屏 */
    tp_dev.touchtype |= lcddev.dir & 0X01;     /* 根据LCD判定是横屏还是竖屏 */

    if (lcddev.id == RGB_LCD_ID_1024600)      /* 7寸 1024×600 RGB屏: 触摸IC为FT5446U */
    {
        ret = ft5446u_init();                  /* 初始化ft5446u器件 */
        tp_dev.scan = ft5446u_scan;            /* 扫描函数指向FT5446U触摸屏扫描 */
    }
    else                                       /* 其他屏幕: 触摸IC为GT9xxx */
    {
        gt9xxx_init();                         /* 初始化gt9xxx器件 */
        tp_dev.scan = gt9xxx_scan;             /* 扫描函数指向GT触摸屏扫描 */
    }

    tp_dev.touchtype |= 0X80;                  /* 电容屏 */
    return ret;
}
