/**
 ******************************************************************************
 * @file        main.c
 * @version     V1.0
 * @brief       SPILCD实验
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
#include "spilcd.h"
#include <stdio.h>


/**
 * @brief       程序入口
 * @param       无
 * @retval      无
 */
void app_main(void)
{
    esp_err_t ret;
    uint8_t x = 0;
	uint8_t lcd_id[12];                     /* 存放LCD ID字符串 */
    
    ret = nvs_flash_init();     /* 初始化NVS */
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND)
    {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ESP_ERROR_CHECK(nvs_flash_init());
    }

    led_init();                 /* LED初始化 */
    spilcd_init();              /* SPILCD初始化 */

	sprintf((char *)lcd_id, "LCD ID:%04X", spilcddev.id);  /* 将LCD ID打印到lcd_id数组 */

    while(1)
    {
        switch (x)
        {
            case 0:
            {
                spilcd_clear(WHITE);
                break;
            }
            case 1:
            {
                spilcd_clear(BLACK);
                break;
            }
            case 2:
            {
                spilcd_clear(BLUE);
                break;
            }
            case 3:
            {
                spilcd_clear(RED);
                break;
            }
            case 4:
            {
                spilcd_clear(MAGENTA);
                break;
            }
            case 5:
            {
                spilcd_clear(GREEN);
                break;
            }
            case 6:
            {
                spilcd_clear(CYAN);
                break;
            }
            case 7:
            {
                spilcd_clear(YELLOW);
                break;
            }
            case 8:
            {
                spilcd_clear(BRRED);
                break;
            }
            case 9:
            {
                spilcd_clear(GRAY);
                break;
            }
            case 10:
            {
                spilcd_clear(LGRAY);
                break;
            }
            case 11:
            {
                spilcd_clear(BROWN);
                break;
            }
        }

        spilcd_show_string(10, 40,  200, 32, 32, "ESP32-S31", RED);
        spilcd_show_string(10, 80,  200, 24, 24, "SPILCD TEST", RED);
        spilcd_show_string(10, 110, 200, 16, 16, "WKS SMART", RED);
        spilcd_show_string(10, 130, 200, 16, 16, (char *)lcd_id, RED); /* 显示LCD ID */     
        x++;
        if (x == 12)
        {
            x = 0;
        }

        led_blink();
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}
