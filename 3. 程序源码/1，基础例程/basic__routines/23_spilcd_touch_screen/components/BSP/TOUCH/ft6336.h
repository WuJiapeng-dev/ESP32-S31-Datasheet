/**
 ******************************************************************************
 * @file        ft6336.h
 * @version     V1.0
 * @brief       FT6336电容触摸屏驱动代码
 ******************************************************************************
 * @attention   Waiken-Smart 慧勤智远
 * 
 * 实验平台:     慧勤智远 ESP32-S31 开发板
 ******************************************************************************
 */

#ifndef __FT6336_H
#define __FT6336_H

#include "driver/gpio.h"
#include "esp_err.h"


#define FT6336_INT_GPIO_PIN             GPIO_NUM_55
#define FT6336_RST_GPIO_PIN             GPIO_NUM_39

/* 触摸屏复位引脚 */
#define FT_RST(x)       do { x ?                                     \
                             gpio_set_level(FT6336_RST_GPIO_PIN, 1): \
                             gpio_set_level(FT6336_RST_GPIO_PIN, 0); \
                        } while(0)

/* FT6336器件地址(7位) */
#define FT6336_DEV_ADDR                 0x38

/* I2C读写超时时间(ms) */
#define FT6336_I2C_TIMEOUT_MS           100

/* FT6336 寄存器定义 (寄存器地址为8位) */
#define FT6336_DEVICE_MODE_REG          0x00        /* 设备模式: 0x00正常模式 */
#define FT6336_TD_STATUS_REG            0x02        /* 当前触摸点数(b3~b0) */
#define FT6336_CTRL_REG                 0x86        /* 控制寄存器: 0x00保持Active, 0x01自动进入Monitor */
#define FT6336_CHIP_ID_REG              0xA3        /* 芯片ID寄存器 */

#define FT6336_CHIP_ID                  0x64        /* FT6336芯片ID */
#define FT6336_TP_REG_SIZE              6           /* 每个触摸点占用的寄存器字节数 */
#define FT6336_MAX_TOUCH                2           /* FT6336最多支持2点触摸 */

/* 函数声明 */
esp_err_t ft6336_init(void);                                        /* 初始化ft6336触摸屏 */
uint8_t ft6336_scan(uint8_t mode);                                  /* 扫描触摸屏 */
esp_err_t ft6336_rd_reg(uint8_t reg, uint8_t *buf, uint8_t len);    /* 从ft6336读出数据 */
esp_err_t ft6336_wr_reg(uint8_t reg, uint8_t *buf, uint8_t len);    /* 向ft6336写入数据 */
esp_err_t ft6336_read_id(uint8_t *id);                              /* 读取ft6336芯片ID(不建立常驻设备) */

#endif
