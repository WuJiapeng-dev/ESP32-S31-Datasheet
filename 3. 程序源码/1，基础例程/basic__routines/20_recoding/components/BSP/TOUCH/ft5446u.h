/**
 ******************************************************************************
 * @file        ft5446u.h
 * @version     V1.0
 * @brief       电容触摸屏-FT5446U 驱动代码
 *   @note      FocalTech FT5446U 与 FT5206/FT5x06 系列寄存器兼容,
 *              支持单点/多点坐标读取, 使用 I2C 查询模式。
 ******************************************************************************
 * @attention   Waiken-Smart 慧勤智远
 *
 * 实验平台:     慧勤智远 ESP32-S31 开发板
 ******************************************************************************
 */

#ifndef __FT5446U_H
#define __FT5446U_H

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "esp_log.h"
#include "touch.h"
#include "string.h"
#include "myiic.h"

/* 触摸芯片引脚 */
#define FT5446U_RST_GPIO_PIN            GPIO_NUM_39     /* TP_RST */
#define FT5446U_INT_GPIO_PIN            GPIO_NUM_55     /* TP_INT */

#define FT5446U_INT                     gpio_get_level(FT5446U_INT_GPIO_PIN)

/* 触摸屏复位引脚 */
#define FT_RST(x)       do { x ?                                     \
                             gpio_set_level(FT5446U_RST_GPIO_PIN, 1): \
                             gpio_set_level(FT5446U_RST_GPIO_PIN, 0); \
                        } while(0)

#define FT5446U_DEV_ADDR_PRIMARY        0x38            /* 常用地址 (7位) */
#define FT5446U_DEV_ADDR_ALTERNATE      0x5D            /* 备用地址 (7位) */
#define FT5446U_I2C_TIMEOUT_MS          100             /* 单次传输超时 */

/* FT5446U 寄存器定义 */
#define FT_DEVIDE_MODE                  0x00    /* 模式控制寄存器 */
#define FT_REG_NUM_FINGER               0x02    /* 触摸状态寄存器 (低4位=触摸点数) */

#define FT_MAX_TOUCH                    5       /* 支持的最大触摸点数 */

#define FT_TP1_REG                      0x03    /* 第一个触摸点数据地址 */
#define FT_TP2_REG                      0x09    /* 第二个触摸点数据地址 */
#define FT_TP3_REG                      0x0F    /* 第三个触摸点数据地址 */
#define FT_TP4_REG                      0x15    /* 第四个触摸点数据地址 */
#define FT_TP5_REG                      0x1B    /* 第五个触摸点数据地址 */

#define FT_ID_G_THGROUP                 0x80    /* 触摸有效值设置寄存器 */
#define FT_ID_G_PERIODACTIVE            0x88    /* 激活状态周期设置寄存器 */
#define FT_ID_G_LIB_VERSION             0xA1    /* 固件版本寄存器 */
#define FT_ID_G_MODE                    0xA4    /* 中断模式控制寄存器 */

#define FT_ID_G_THGROUP_DEFAULT         22      /* 触摸有效值, 越小越灵敏 */
#define FT_ID_G_PERIODACTIVE_DEFAULT    12      /* 激活周期, 不能小于12, 最大14 */

#define FT_EVENT_PRESS_DOWN     0
#define FT_EVENT_LIFT_UP        1
#define FT_EVENT_CONTACT        2
#define FT_EVENT_NO_EVENT       3

#define FT_EVENT_GET(xh)        (((xh) >> 6) & 0x03)    /* 从 Px_XH 取出事件类型 */
#define FT_EVENT_IS_VALID(evt)  ((evt) == FT_EVENT_PRESS_DOWN || (evt) == FT_EVENT_CONTACT)

/* Px_YH: bit7:4 = Touch ID (同一根手指按下期间不变, 0xF 无效), bit3:0 = Y[11:8] */
#define FT_TOUCH_ID_GET(yh)     (((yh) >> 4) & 0x0F)    /* 从 Px_YH 取出 Touch ID */

/* 5 个触摸点的寄存器地址表 */
extern const uint8_t FT5446U_TPX_TBL[FT_MAX_TOUCH];

esp_err_t ft5446u_init(void);                           /* 初始化 FT5446U 触摸屏 */
uint8_t   ft5446u_scan(uint8_t mode);                   /* 扫描触摸屏 */
esp_err_t ft5446u_wr_reg(uint8_t reg, uint8_t *buf, uint8_t len);   /* 写寄存器 */
esp_err_t ft5446u_rd_reg(uint8_t reg, uint8_t *buf, uint8_t len);   /* 读寄存器 */

#endif
