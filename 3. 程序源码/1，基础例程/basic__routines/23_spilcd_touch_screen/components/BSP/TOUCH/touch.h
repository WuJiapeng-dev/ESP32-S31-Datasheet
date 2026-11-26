/**
 ******************************************************************************
 * @file        touch.h
 * @version     V1.0
 * @brief       触摸屏 驱动代码
 ******************************************************************************
 * @attention   Waiken-Smart 慧勤智远
 * 
 * 实验平台:     慧勤智远 ESP32-S31 开发板
 ******************************************************************************
 */

#ifndef __TOUCH_H
#define __TOUCH_H

#include "spilcd.h"
#include "gt9xxx.h"
#include "myiic.h"


#define TP_PRES_DOWN    0x8000    /* 触屏被按下 */
#define TP_CATH_PRES    0x4000    /* 有按键按下了 */
#define CT_MAX_TOUCH    10        /* 电容屏支持的点数,固定为5点 */

/* 触摸IC类型 */
#define TOUCH_IC_GT9XXX 0         /* GT9xxx系列 */
#define TOUCH_IC_FT6336 1         /* FT6336 */

/* 触摸屏控制器 */
typedef struct
{
    esp_err_t (*init)(void);    /* 初始化触摸屏控制器 */
    uint8_t (*scan)(uint8_t);   /* 扫描触摸屏.0,屏幕扫描;1,物理坐标; */
    uint16_t x[CT_MAX_TOUCH];   /* 当前坐标 */
    uint16_t y[CT_MAX_TOUCH];   /* 电容屏有最多10组坐标,电阻屏则用x[0],y[0]代表:此次扫描时,触屏的坐标,用
                                 * x[9],y[9]存储第一次按下时的坐标.
                                 */

    uint16_t sta;               /* 笔的状态
                                 * b15:按下1/松开0;
                                 * b14:0,没有按键按下;1,有按键按下.
                                 * b13~b10:保留
                                 * b9~b0:电容触摸屏按下的点数(0,表示未按下,1表示按下)
                                 */
    uint8_t touchtype;
    uint8_t ic_type;            /* 触摸IC类型: TOUCH_IC_GT9XXX / TOUCH_IC_FT6336 */
} _m_tp_dev;

extern _m_tp_dev tp_dev;    

/* 函数声明 */
esp_err_t tp_init(void);        /* 触摸屏初始化 */
uint8_t touch_ic_detect(void);  /* 读取触摸IC的ID,判断触摸IC类型 */

#endif
