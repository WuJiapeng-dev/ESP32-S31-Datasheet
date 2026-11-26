/**
 ******************************************************************************
 * @file        main.c
 * @version     V1.0
 * @brief       SPILCD触摸屏实验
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
#include "spilcd.h"
#include "esp_log.h"
#include <stdlib.h>


/**
 * @brief       清空屏幕并在右上角显示"RST"
 * @param       无
 * @retval      无
 */
void load_draw_dialog(void)
{
    spilcd_clear(WHITE);                                                    /* 清屏 */
    spilcd_show_string(spilcddev.width - 24, 0, 200, 16, 16, "RST", BLUE);  /* 显示清屏区域 */
}

/**
 * @brief       画粗线
 * @param       x1,y1: 起点坐标
 * @param       x2,y2: 终点坐标
 * @param       size : 线条粗细程度
 * @param       color: 线的颜色
 * @retval      无
 */
void lcd_draw_bline(uint16_t x1, uint16_t y1, uint16_t x2, uint16_t y2, uint8_t size, uint32_t color)
{
    int dx = abs(x2 - x1);
    int dy = abs(y2 - y1);
    int sx = (x1 < x2) ? 1 : -1;
    int sy = (y1 < y2) ? 1 : -1;
    int err = dx - dy;
    int half_size = size / 2;

    while (1)
	{
        if (size <= 1)
		{
            spilcd_draw_point(x1, y1, color);
        }
		else
		{
            uint16_t sx_block = (x1 > half_size) ? (x1 - half_size) : 0;
            uint16_t sy_block = (y1 > half_size) ? (y1 - half_size) : 0;
            uint16_t ex_block = ((x1 + half_size) < spilcddev.width) ? (x1 + half_size) : (spilcddev.width - 1);
            uint16_t ey_block = ((y1 + half_size) < spilcddev.height) ? (y1 + half_size) : (spilcddev.height - 1);

            spilcd_fill(sx_block, sy_block, ex_block, ey_block, color);
        }

        if (x1 == x2 && y1 == y2) break;

        int e2 = 2 * err;
        if (e2 > -dy)
		{
            err -= dy;
            x1 += sx;
        }
        if (e2 < dx)
		{
            err += dx;
            y1 += sy;
        }
    }
}

/* 5个触控点的颜色(电容触摸屏用) */
const uint32_t POINT_COLOR_TBL[5] = {RED, GREEN, BLUE, YELLOW, BLACK};

/* 相邻两次坐标跳变超过该距离时断开笔画,避免鬼点/索引切换画出跨屏直线 */
#define CTP_JUMP_BREAK_PX   60

/**
 * @brief       电容触摸屏测试函数
 * @param       无
 * @retval      无
 */
void ctp_test(void)
{
    uint8_t t = 0;
    uint16_t lastpos[10][2];    /* 最后一次的数据 */
    uint8_t maxp = 5;
    uint16_t led_cnt = 0;       /* LED心跳计数 */

    for (t = 0; t < 10; t++)
    {
        lastpos[t][0] = 0xFFFF;
        lastpos[t][1] = 0xFFFF;
    }

    while (1)
    {
        tp_dev.scan(0);

        for (t = 0; t < maxp; t++)
        {
            if ((tp_dev.sta) & (1 << t))
            {
                if (tp_dev.x[t] < spilcddev.width && tp_dev.y[t] < spilcddev.height)       /* 坐标在屏幕范围内 */
                {
                    if (lastpos[t][0] == 0xFFFF)
                    {
                        lastpos[t][0] = tp_dev.x[t];
                        lastpos[t][1] = tp_dev.y[t];
                    }
                    else
                    {
                        int32_t dx = (int32_t)tp_dev.x[t] - (int32_t)lastpos[t][0];
                        int32_t dy = (int32_t)tp_dev.y[t] - (int32_t)lastpos[t][1];

                        /* 只有位移在合理范围内才连线,否则只更新位置(断开笔画) */
                        if ((dx * dx + dy * dy) <= (CTP_JUMP_BREAK_PX * CTP_JUMP_BREAK_PX))
                        {
                            lcd_draw_bline(lastpos[t][0], lastpos[t][1], tp_dev.x[t], tp_dev.y[t], 3, POINT_COLOR_TBL[t]); /* 画线 */
                        }
                        lastpos[t][0] = tp_dev.x[t];
                        lastpos[t][1] = tp_dev.y[t];
                    }

                    if (tp_dev.x[t] > (spilcddev.width - 24) && tp_dev.y[t] < 24)
                    {
                        load_draw_dialog();

                        /* 清屏后所有点重新起笔,避免清屏前的位置残留成连线起点 */
                        for (uint8_t k = 0; k < maxp; k++)
                        {
                            lastpos[k][0] = 0xFFFF;
                            lastpos[k][1] = 0xFFFF;
                        }
                    }
                }
            }
            else 
            {
                lastpos[t][0] = 0xFFFF;
            }
        }

        /* LED心跳:每100次循环(约0.5s)翻转一次 */
        if (++led_cnt >= 100)
        {
            led_cnt = 0;
            led_blink();
        }

        vTaskDelay(pdMS_TO_TICKS(5));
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
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND)
    {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ESP_ERROR_CHECK(nvs_flash_init());
    }

    led_init();                 /* LED初始化 */

    ret = spilcd_init();        /* SPILCD初始化 */
    if (ret != ESP_OK)
    {
        ESP_LOGE("MAIN", "SPILCD init failed, stop");   /* 初始化失败时panel_handle为空,继续执行会崩溃 */
        return;
    }

    ret = tp_dev.init();        /* 初始化触摸屏 */
    if (ret != ESP_OK)
    {
        ESP_LOGE("MAIN", "Touch init failed, stop");    /* 触摸屏初始化失败 */
        return;
    }

    spilcd_show_string(30, 50, 200, 16, 16, "ESP32-S31", RED);
    spilcd_show_string(30, 70, 200, 16, 16, "TOUCH TEST", RED);
    spilcd_show_string(30, 90, 200, 16, 16, "WKS SMART", RED);

    vTaskDelay(1500);

    load_draw_dialog();
    ctp_test();         /* 电容触摸屏测试 */
}
