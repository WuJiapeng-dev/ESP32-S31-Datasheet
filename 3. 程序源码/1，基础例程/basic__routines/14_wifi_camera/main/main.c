/**
 ******************************************************************************
 * @file        main.c
 * @version     V1.0
 * @brief       DVP 摄像头 WiFi 推流实验
 ******************************************************************************
 * @attention   Waiken-Smart 慧勤智远
 *
 * 实验平台:     慧勤智远 ESP32-S31 开发板
 ******************************************************************************
 */

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs_flash.h"
#include "esp_log.h"
#include "led.h"
#include "myiic.h"
#include "dvp_cam.h"
#include "wifi_stream.h"

static const char *main_tag = "main";

void app_main(void)
{
    esp_err_t ret;

    ret = nvs_flash_init();                                   /* 初始化NVS */
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND)
    {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ESP_ERROR_CHECK(nvs_flash_init());
    }

    led_init();                                               /* LED初始化 */
    myiic_init();                                             /* MYIIC初始化 */

    ESP_LOGI(main_tag, "WiFi摄像头推流模式启动");

    ret = wifi_stream_init();                                 /* 初始化WiFi并启动HTTP推流服务器 */
    if (ret != ESP_OK)
    {
        ESP_LOGE(main_tag, "WiFi推流初始化失败: 0x%x", ret);
    }
    
    dvp_cam_init();                                           /* 摄像头初始化并启动推流 */

    while (1)
    {
        led_blink();
        vTaskDelay(pdMS_TO_TICKS(500));
    }
}
