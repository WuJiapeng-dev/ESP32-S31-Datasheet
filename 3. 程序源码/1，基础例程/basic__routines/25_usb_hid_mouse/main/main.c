/**
 ******************************************************************************
 * @file        main.c
 * @version     V1.0
 * @brief       HID MOUSE实验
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
#include "lcd.h"
#include "usb_hid_mouse.h"


/**
 * @brief       LED闪烁任务, 提示系统正在运行
 * @param       args:未使用
 * @retval      无
 */
static void led_task_fun(void *args)
{
    while (1)
    {
        led_blink();
        vTaskDelay(pdMS_TO_TICKS(500));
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
    app_event_queue_t evt_queue;
    ret = nvs_flash_init();     /* 初始化NVS */

    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND)
    {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ESP_ERROR_CHECK(nvs_flash_init());
    }

    led_init();                 /* LED初始化 */
    lcd_init();                 /* LCD屏初始化 */
    ESP_ERROR_CHECK(usb_hid_mouse());    /* HID mouse初始化 */

    /* 创建LED闪烁任务, 提示系统正在运行 */
    xTaskCreate(led_task_fun, "led_task", 2048, NULL, 1, NULL);

    /* 实验信息 */
    lcd_show_string(30, 50, 200, 16, 16, "ESP32-S31", RED);
    lcd_show_string(30, 70, 200, 16, 16, "USB mouse TEST", RED);
    lcd_show_string(30, 90, 200, 16, 16, "WKS SMART", RED);
    lcd_show_string(30, 110, 200, 16, 16, "status:disconnect", RED);

    while (1)
    {
        /* 等待消息队列 */
        if (xQueueReceive(app_event_queue, &evt_queue, portMAX_DELAY))
        {
            if (APP_EVENT_HID_HOST == evt_queue.event_group)
            {
                if (CONNECT == evt_queue.mouse_flag)
                {
                    lcd_show_string(84, 110, 200, 16, 16, "connected.", BLUE);
                    hid_host_device_event(evt_queue.hid_host_device.handle,
                                        evt_queue.hid_host_device.event,
                                        evt_queue.hid_host_device.arg);
                }
                else if (COORDINATE_DATA == evt_queue.mouse_flag)
                {
                    lcd_show_string(30, 130, lcddev.width - 30, 16, 16, evt_queue.coordinate_buf, BLUE);
                }
            }
            else if (APP_EVENT == evt_queue.event_group)
            {
                if (DISCONNECT == evt_queue.mouse_flag)
                {
                    lcd_show_string(84, 110, 200, 16, 16, "disconnect", BLUE);
                }
            }
        }
    }
}
