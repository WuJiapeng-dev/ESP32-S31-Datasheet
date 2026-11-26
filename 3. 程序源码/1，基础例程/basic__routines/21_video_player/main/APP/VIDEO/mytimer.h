/**
 ******************************************************************************
 * @file        mytimer.h
 * @version     V1.0
 * @brief       视频播放器实验定时器 驱动代码
 ******************************************************************************
 * @attention   Waiken-Smart 慧勤智远
 * 
 * 实验平台:     慧勤智远 ESP32-S31 开发板
 ******************************************************************************
 */

#ifndef __MYTIMER_H
#define __MYTIMER_H

#include <stdint.h>



/* 函数声明 */
void frame_timer_init(uint64_t tps);        /* 初始化用于等待帧间隔时间定时器 */
void frame_timer_stop(void);                /* 定时器暂停工作 */
void frame_rate_timer(void);                /* 用于帧率显示的定时器初始化函数 */

#endif
