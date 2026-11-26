/**
 ******************************************************************************
 * @file        main.c
 * @version     V1.0
 * @brief       视频播放器实验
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
#include "myes8389.h"
#include "myi2s.h"
#include "sdmmc.h"
#include "text.h"
#include "fonts.h"
#include "exfuns.h"
#include "videoplay.h"
#include "mytimer.h"


/**
 * @brief       LED闪烁任务
 * @param       arg: 任务参数(未使用)
 * @retval      无
 */
static void led_blink_task(void *arg)
{
    while (1)
    {
        led_blink();                        /* 翻转LED: 亮色/熄灭 */
        vTaskDelay(pdMS_TO_TICKS(250));     /* 延时250ms */
    }
}


/**
 * @brief       主函数(NVS → LED/KEY/LCD → I2S → ES8389 → SDMMC → 字库 → 循环播放视频)
 * @param       无
 * @retval      无
 */
void app_main(void)
{
    esp_err_t ret;
    uint8_t key = 0;

    ret = nvs_flash_init();     /* 初始化NVS */

    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND)
    {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ESP_ERROR_CHECK(nvs_flash_init());
    }

    led_init();                 /* LED初始化 */
    xTaskCreate(led_blink_task, "led", 2048, NULL, 2, NULL);   /* 创建LED闪烁指示任务 */
    key_init();                 /* KEY初始化 */
    lcd_init();                 /* LCD屏初始化 */

    if (myi2s_init() != ESP_OK)
    {
        lcd_show_string(30, 110, 200, 16, 16, "I2S Error", RED);
        while (1) { vTaskDelay(pdMS_TO_TICKS(1000)); }
    }

    while (myes8389_init())     /* ES8389初始化(内部使能功放) */
    {
        lcd_show_string(30, 110, 200, 16, 16, "ES8389 Error", RED);
        vTaskDelay(pdMS_TO_TICKS(200));
        lcd_fill(30, 110, 239, 126, WHITE);
        vTaskDelay(pdMS_TO_TICKS(200));
    }

    while (sdmmc_init())        /* 检测不到SD卡 */
    {
        lcd_show_string(30, 110, 200, 16, 16, "SD Card Error!", RED);
        vTaskDelay(pdMS_TO_TICKS(200));
        lcd_fill(30, 110, 239, 126, WHITE);
        vTaskDelay(pdMS_TO_TICKS(300));
    }

    exfuns_init();              /* 为fatfs相关变量申请内存 */

    while (fonts_init())        /* 初始化字库 */
    {
        lcd_clear(WHITE);
        lcd_show_string(30, 30, 200, 16, 16, "ESP32-S31", RED);

        key = fonts_update_font(30, 50, 16, (uint8_t *)"0:", RED);   /* 更新字库 */

        while (key)             /* 更新失败 */
        {
            lcd_show_string(30, 50, 200, 16, 16, "Font Update Failed!", RED);
            vTaskDelay(pdMS_TO_TICKS(200));
            lcd_fill(20, 50, 220, 106, WHITE);
            vTaskDelay(pdMS_TO_TICKS(200));
        }

        lcd_show_string(30, 50, 200, 16, 16, "Font Update Success!   ", RED);
        vTaskDelay(pdMS_TO_TICKS(1000));
        lcd_clear(WHITE);
    }

    text_show_string(30, 30,  200, 16, "慧勤智远ESP32-S31开发板", 16, 0, RED);
    text_show_string(30, 50,  200, 16, "视频播放器 实验", 16, 0, RED);
    text_show_string(30, 70,  200, 16, "WKS SMART", 16, 0, RED);
    text_show_string(30, 90,  200, 16, "KEY0:NEXT", 16, 0, RED);

    vTaskDelay(pdMS_TO_TICKS(1000));

    frame_rate_timer();         /* 帧率统计定时器初始化(每秒打印一次帧率) */

    while (1)
    {
        video_play();           /* 循环播放SD卡VIDEO文件夹里的视频 */
    }
}
