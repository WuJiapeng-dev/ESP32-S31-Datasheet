/**
 ******************************************************************************
 * @file        myes8389.h
 * @version     V1.0
 * @brief       ES8389 codec 驱动
 ******************************************************************************
 * @attention   Waiken-Smart 慧勤智远
 *
 * 实验平台:     慧勤智远 ESP32-S31 开发板
 ******************************************************************************
 */

#ifndef __MYES8389_H_
#define __MYES8389_H_

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_err.h"
#include "driver/i2c_master.h"
#include "driver/gpio.h"
#include "driver/i2s_std.h"
#include "myi2s.h"
#include "esp_codec_dev_defaults.h"
#include "esp_codec_dev.h"


/* 引脚定义 */
#define PA_CTRL_GPIO_PIN            GPIO_NUM_7                  /* NS4150B SHDN, 高电平开启功放 */
#define ES8389_IIC_NUM_PORT         I2C_NUM_0                   /* I2C 端口号 */
#define ES8389_IIC_SDA_GPIO_PIN     GPIO_NUM_0                  /* I2C SDA */
#define ES8389_IIC_SCL_GPIO_PIN     GPIO_NUM_1                  /* I2C SCL */

/* codec 默认参数(播放时按文件重设) */
#define ES8389_SAMPLE_RATE          (16000)                     /* 采样率 */
#define ES8389_BITS_PER_SAMPLE      (16)                        /* 位宽 */
#define ES8389_CHANNELS             (2)                         /* 声道数(立体声) */
#define ES8389_DEFAULT_VOLUME       (50)                        /* 输出音量, 0~100 */

uint8_t myes8389_init(void);
uint8_t myes8389_set_fs(uint32_t sample_rate, uint16_t bits_per_sample);
void myes8389_set_vol(int volume);

#endif
