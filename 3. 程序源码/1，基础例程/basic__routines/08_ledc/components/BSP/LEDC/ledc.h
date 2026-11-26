/**
 ******************************************************************************
 * @file        ledc.h
 * @version     V1.0
 * @brief       LEDC驱动代码
 ******************************************************************************
 * @attention   Waiken-Smart 慧勤智远
 * 
 * 实验平台:     慧勤智远 ESP32-S31 开发板
 ******************************************************************************
 */

#ifndef __LEDC_H
#define __LEDC_H

#include "driver/gpio.h"
#include "driver/ledc.h"


/* 引脚以及重要参数定义 */
#define LEDC_PWM_TIMER          LEDC_TIMER_0        /* 使用定时器(0~3) */
#define LEDC_PWM_CH0_GPIO       GPIO_NUM_18         /* PWM输出管脚 */
#define LEDC_PWM_CH0_CHANNEL    LEDC_CHANNEL_0      /* PWM输出通道(0~7) */

/* LEDC配置结构体 */
typedef struct
{
    ledc_clk_cfg_t clk_cfg;                         /* 时钟源配置 */
    ledc_timer_t  timer_num;                        /* 定时器（LEDC_TIMER_0~LEDC_TIMER_3） */
    uint32_t freq_hz;                               /* 频率（系统自动计算分频系数） */
    ledc_timer_bit_t duty_resolution;               /* 占空比分辨率 */
    ledc_channel_t channel;                         /* 通道（LEDC_CHANNEL_0~LEDC_CHANNEL_7） */
    uint32_t duty;                                  /* 初始占空比 */
    int gpio_num;                                   /* PWM输出管脚 */
}ledc_config_t;


/* 函数声明 */
void ledc_init(ledc_config_t *ledc_config);                             /* ledc初始化 */
void ledc_pwm_set_duty(ledc_config_t *ledc_config, uint16_t duty);      /* PWM占空比设置 */

#endif
