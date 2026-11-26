/**
 ******************************************************************************
 * @file        usb_hid_mouse.h
 * @version     V1.0
 * @brief       USB HID MOUSE实验
 ******************************************************************************
 * @attention   Waiken-Smart 慧勤智远
 *
 * 实验平台:     慧勤智远 ESP32-S31 开发板
 ******************************************************************************
 */

#ifndef __USB_HID_MOUSE_H
#define __USB_HID_MOUSE_H

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "usb/usb_host.h"
#include "usb/hid_host.h"
#include "usb/hid_usage_mouse.h"
#include "esp_log.h"


/* 事件组 */
typedef enum {
    APP_EVENT = 0,      /* 一般事件 */
    APP_EVENT_HID_HOST  /* HID事件 */
} app_event_group_t;

/* 鼠标事件 */
typedef enum
{
    DISCONNECT,         /* 断开连接 */
    CONNECT,            /* 连接成功 */
    COORDINATE_DATA     /* 坐标数据 */
} mouse_event_t;

/* APP事件 */
typedef struct {
    app_event_group_t event_group;          /* 事件类型 */

    struct {
        hid_host_device_handle_t handle;    /* 句柄 */
        hid_host_driver_event_t event;      /* 主机设备事件 */
        void *arg;                          /* 事件传入参数 */
    } hid_host_device;                      /* 主机设备 */

    mouse_event_t mouse_flag;               /* 鼠标连接标志位 */
    char coordinate_buf[255];               /* 存储坐标数据 */
} app_event_queue_t;

/* 外部文件调用 */
extern QueueHandle_t app_event_queue;
/* 函数声明 */
esp_err_t usb_hid_mouse(void);
void hid_host_device_event(hid_host_device_handle_t hid_device_handle, const hid_host_driver_event_t event, void *arg);

#endif
