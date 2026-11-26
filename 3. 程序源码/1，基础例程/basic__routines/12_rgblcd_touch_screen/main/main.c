/**
 ******************************************************************************
 * @file        main.c
 * @version     V1.0
 * @brief       触摸屏实验
 ******************************************************************************
 * @attention   Waiken-Smart 慧勤智远
 *
 * 实验平台:     慧勤智远 ESP32-S31 开发板
 ******************************************************************************
 */

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs_flash.h"
#include "touch.h"
#include "led.h"
#include "lcd.h"
#include <stdio.h>

/**
 * @brief       清空屏幕并在右上角显示"RST"
 * @param       无
 * @retval      无
 */
void load_draw_dialog(void)
{
    lcd_clear(WHITE);                                                   /* 清屏 */
    lcd_show_string(lcddev.width - 48, 0, 200, 32, 32, "RST", BLUE);    /* 显示清屏区域 */
}

/**
 * @brief       画粗线(用实心圆沿路径绘制)
 * @param       x1,y1: 起点坐标
 * @param       x2,y2: 终点坐标
 * @param       size : 线条粗细程度
 * @param       color: 线的颜色
 * @retval      无
 */
void lcd_draw_bline(uint16_t x1, uint16_t y1, uint16_t x2, uint16_t y2, uint8_t size, uint32_t color)
{
    uint16_t t;
    int xerr = 0, yerr = 0, delta_x, delta_y, distance;
    int incx, incy, row, col;

    delta_x = x2 - x1;                          /* 计算坐标增量 */
    delta_y = y2 - y1;
    row = x1;
    col = y1;

    if (delta_x > 0)           incx = 1;        /* 设置单步方向 */
    else if (delta_x == 0)     incx = 0;        /* 垂直线 */
    else                      { incx = -1; delta_x = -delta_x; }

    if (delta_y > 0)           incy = 1;
    else if (delta_y == 0)     incy = 0;        /* 水平线 */
    else                      { incy = -1; delta_y = -delta_y; }

    distance = (delta_x > delta_y) ? delta_x : delta_y;     /* 选取基本增量坐标轴 */

    for (t = 0; t <= distance + 1; t++) {           /* 画线输出 */
        lcd_fill_circle(row, col, size, color);     /* 用实心圆沿路径填充, 形成粗线 */
        xerr += delta_x;
        yerr += delta_y;
        if (xerr > distance) { xerr -= distance; row += incx; }
        if (yerr > distance) { yerr -= distance; col += incy; }
    }
}

/* 5个触控点的颜色(电容触摸屏用) */
const uint32_t POINT_COLOR_TBL[5] = {RED, GREEN, BLUE, YELLOW, BLACK};

/**
 * @brief       触摸画线测试
 * @param       无
 * @retval      无
 */
void ctp_test(void)
{
    uint8_t t = 0;
    uint16_t lastpos[10][2];                        /* 最后一次的数据 */
    uint8_t maxp = 5;                               /* 最大触控点数 */
    memset(lastpos, 0xFF, sizeof(lastpos));         /* 全部置 0xFF, 表示未按下 */

    while (1) {
        tp_dev.scan(0);                             /* 扫描触摸屏 */

        for (t = 0; t < maxp; t++) {
            if ((tp_dev.sta) & (1 << t)) {          /* 触摸点t被按下 */
                if (tp_dev.x[t] < lcddev.width && tp_dev.y[t] < lcddev.height) {        /* 坐标在屏幕范围内 */
                    if (lastpos[t][0] == 0xFFFF) {      /* 第一次按下, 记录起始坐标 */
                        lastpos[t][0] = tp_dev.x[t];
                        lastpos[t][1] = tp_dev.y[t];
                    }
                    lcd_draw_bline(lastpos[t][0], lastpos[t][1], tp_dev.x[t], tp_dev.y[t], 4, POINT_COLOR_TBL[t]);    /* 从上一次坐标画线到当前坐标 */
                    lastpos[t][0] = tp_dev.x[t];        /* 更新上一次的坐标 */
                    lastpos[t][1] = tp_dev.y[t];

                    /* 点击右上角 "RST" 清屏 */
                    if (tp_dev.x[t] > (lcddev.width - 48) && tp_dev.y[t] < 40) {
                        load_draw_dialog();
                    }
                }
            } else {
                lastpos[t][0] = 0xFFFF;             /* 触摸点松开, 重置起始坐标 */
            }
        }

        vTaskDelay(pdMS_TO_TICKS(5));               /* 延时5ms */
    }
}

/**
 * @brief       LED闪烁任务
 * @param       arg: 传入参数(未使用)
 * @retval      无
 */
static void led_blink_task(void *arg)
{
    while (1)
    {
        led_blink();                        /* 翻转LED: 绿色/熄灭 */
        vTaskDelay(pdMS_TO_TICKS(500));     /* 延时500ms */
    }
}

/**
 * @brief       程序入口
 * @param       无
 * @retval      无
 */
void app_main(void)
{
    esp_err_t ret;

    ret = nvs_flash_init();     /* 初始化NVS */
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ESP_ERROR_CHECK(nvs_flash_init());
    }

    led_init();                 /* LED初始化 */
    lcd_init();                 /* LCD屏初始化 */
    tp_dev.init();              /* 初始化触摸屏 */

    /* 创建LED闪烁任务, 程序运行期间LED持续闪烁 */
    xTaskCreate(led_blink_task, "LED_BLINK_TASK", 2048, NULL, 5, NULL);

    lcd_show_string(30, 50, 200, 16, 16, "ESP32-S31", RED);         /* 显示实验信息 */
    lcd_show_string(30, 70, 200, 16, 16, "RGB TOUCH", RED);
    lcd_show_string(30, 90, 200, 16, 16, "WKS SMART", RED);

    vTaskDelay(1500);           /* 延时1500ms */

    load_draw_dialog();         /* 清屏并显示"RST"区域 */
    ctp_test();                 /* 进入触摸画线测试 */
}
