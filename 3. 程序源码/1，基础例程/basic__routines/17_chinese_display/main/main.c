/**
 ******************************************************************************
 * @file        main.c
 * @version     V1.0
 * @brief       汉字显示实验
 ******************************************************************************
 * @attention   Waiken-Smart 慧勤智远
 * 
 * 实验平台:     慧勤智远 ESP32-S31 开发板
 ******************************************************************************
 */

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs_flash.h"
#include "led.h"
#include "key.h"
#include "lcd.h"
#include "sdmmc.h"
#include "text.h"
#include "fonts.h"
#include <stdio.h>


/**
 * @brief       更新字库(从SD卡更新, 更新失败闪烁提示, 按KEY0重新更新)
 * @param       无
 * @retval      无
 */
static void fonts_update(void)
{
    uint8_t key;

    do
    {
        lcd_clear(WHITE);
        lcd_show_string(30, 30, 200, 16, 16, "ESP32-S31", RED);

        key = fonts_update_font(30, 50, 16, (uint8_t *)"0:", RED);  /* 更新字库 */

        while (key)             /* 更新失败: 闪烁提示, 按KEY0重试 */
        {
            lcd_show_string(30, 50, 200, 16, 16, "Font Update Failed!", RED);
            vTaskDelay(pdMS_TO_TICKS(200));
            lcd_fill(20, 50, 200 + 20, 90 + 16, WHITE);
            vTaskDelay(pdMS_TO_TICKS(200));

            if (key_scan(0) == KEY0_PRES)break;     /* 按KEY0: 退出提示, 重新更新 */
        }
    } while (key);

    lcd_show_string(30, 50, 200, 16, 16, "Font Update Success!", RED);
    vTaskDelay(pdMS_TO_TICKS(1000));
    lcd_clear(WHITE);
}


/**
 * @brief       遍历显示GBK字库(按KEY0返回, 由调用者重新加载字库)
 * @param       无
 * @retval      KEY0_PRES: 按下了KEY0; 0: 一遍显示完成
 */
static uint8_t fonts_scan_show(void)
{
    uint8_t t = 0;
    uint32_t fontcnt = 0;
    uint8_t i = 0;
    uint8_t j = 0;
    uint8_t fontx[2] = {0};

    for (i = 0x81; i < 0xFF; i++)               /* GBK内码高字节范围为0x81~0xFE */
    {
        fontx[0] = i;
        lcd_show_num(118, 110, i, 3, 16, BLUE); /* 显示内码高字节 */
            
        for (j = 0x40; j < 0xFF; j ++)          /* GBK内码低字节范围为0x40~0x7E、0x80~0xFE) */
        {
            if (j == 0x7F)
            {
                continue;
            }
                
            fontcnt++;
            lcd_show_num(118, 130, j, 3, 16, BLUE);        /* 显示内码低字节 */
            lcd_show_num(118, 150, fontcnt, 5, 16, BLUE);  /* 汉字计数显示 */
            fontx[1] = j;
            text_show_font(30 + 132, 180, fontx, 24, 0, BLUE);
            text_show_font(30 + 144, 204, fontx, 16, 0, BLUE);
            text_show_font(30 + 108, 220, fontx, 12, 0, BLUE);
                
            t = 200;
                
            while ((t--) != 0)      /* 延时，同时扫描按键 */
            {
                vTaskDelay(pdMS_TO_TICKS(1));
                    
                if (key_scan(0) == KEY0_PRES)
                {
                    return KEY0_PRES;   /* 按KEY0: 退出显示, 重新加载字库 */
                }
            }
                
            led_blink();
            vTaskDelay(pdMS_TO_TICKS(200));
        }
    }
    return 0;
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
    key_init();                 /* KEY初始化 */
    lcd_init();                 /* LCD屏初始化 */

    while (sdmmc_init())        /* 检测不到SD卡 */
    {
        lcd_show_string(30, 110, 200, 16, 16, "SD Card Error!", RED);
        vTaskDelay(pdMS_TO_TICKS(200));
        lcd_fill(30, 110, 239, 126, WHITE);
        vTaskDelay(pdMS_TO_TICKS(300));
    }

    while (fonts_init())        /* 检查字库 */
    {
        fonts_update();         /* 字库不存在: 从SD卡更新字库 */
    }

    while (1)
    {
        text_show_string(30, 30,  200, 16, "慧勤智远ESP32-S31开发板", 16, 0, RED);
        text_show_string(30, 50,  200, 16, "GBK字库测试程序", 16, 0, RED);
        text_show_string(30, 70,  200, 16, "WKS SMART", 16, 0, RED);
        text_show_string(30, 90,  200, 16, "KEY0: 更新字库", 16, 0, RED);
    
        text_show_string(30, 110, 200, 16, "内码高字节:", 16, 0, BLUE);
        text_show_string(30, 130, 200, 16, "内码低字节:", 16, 0, BLUE);
        text_show_string(30, 150, 200, 16, "汉字计数器:", 16, 0, BLUE);
    
        text_show_string(30, 180, 200, 24, "对应汉字为:", 24, 0, BLUE);
        text_show_string(30, 204, 200, 16, "对应汉字(16*16)为:", 16, 0, BLUE);
        text_show_string(30, 220, 200, 12, "对应汉字(12*12)为:", 12, 0, BLUE);

        if (fonts_scan_show() == KEY0_PRES)      /* 遍历显示GBK字库, 按KEY0返回 */
        {
            fonts_update();                      /* KEY0: 重新加载字库 */
        }
    }
}
