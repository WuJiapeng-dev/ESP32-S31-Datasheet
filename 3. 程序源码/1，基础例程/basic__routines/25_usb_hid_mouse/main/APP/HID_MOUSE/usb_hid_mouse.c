/**
 ******************************************************************************
 * @file        usb_hid_mouse.c
 * @version     V1.0
 * @brief       USB HID MOUSE实验
 ******************************************************************************
 * @attention   Waiken-Smart 慧勤智远
 *
 * 实验平台:     慧勤智远 ESP32-S31 开发板
 ******************************************************************************
 */

#include "usb_hid_mouse.h"
#include <stdio.h>
#include <assert.h>


QueueHandle_t app_event_queue = NULL;
static const char *usb_hid_mouse_tag = "usb_hid_mouse";

/* HID 协议名称 */
static const char *hid_proto_name_str[] = {
    "NONE",
    "KEYBOARD",
    "MOUSE"
};

/**
 * @brief       USB HID主机鼠标接口报告回调处理程序
 * @param       data:输入报表数据缓冲区的指针
 * @param       length:输入报表数据缓冲区的长度
 * @retval      无
 */
static void hid_host_mouse_report_callback(const uint8_t *const data, const int length)
{
    hid_mouse_input_report_boot_t *mouse_report = (hid_mouse_input_report_boot_t *)data;

    if (length < sizeof(hid_mouse_input_report_boot_t))
    {
        return;
    }

    static int x_pos = 0;
    static int y_pos = 0;

    /* 从位移计算绝对位置 */
    x_pos += mouse_report->x_displacement;
    y_pos += mouse_report->y_displacement;

    /* 限制LCD刷新频率：每50ms最多更新一次，避免屏幕闪烁 */
    static TickType_t last_lcd_update = 0;
    TickType_t now = xTaskGetTickCount();
    if ((now - last_lcd_update) >= pdMS_TO_TICKS(50))
    {
        last_lcd_update = now;

        app_event_queue_t evt_queue = {0};
        evt_queue.event_group = APP_EVENT_HID_HOST;     /* HID事件 */
        evt_queue.mouse_flag = COORDINATE_DATA;         /* 坐标数据 */
        /* 存储坐标数据 */
        sprintf(evt_queue.coordinate_buf, "X:%06d,Y:%06d,|%c|%c|",
                x_pos, y_pos,
                (mouse_report->buttons.button1 ? 'o' : ' '),
                (mouse_report->buttons.button2 ? 'o' : ' '));

        if (app_event_queue)
        {
            xQueueSend(app_event_queue, &evt_queue, 0);     /* 发送消息 */
        }
    }
}

/**
 * @brief       USB HID主机通用接口报告回调处理程序
 * @param       data:输入报表数据缓冲区的指针
 * @param       length:输入报表数据缓冲区的长度
 * @retval      无
 */
static void hid_host_generic_report_callback(const uint8_t *const data, const int length)
{
    /* 未知HID设备报告，打印原始hex数据用于调试 */
    char hex_buf[128] = {0};
    size_t offset = 0;
    for (int i = 0; i < length && offset < sizeof(hex_buf) - 4; i++)
    {
        offset += sprintf(hex_buf + offset, "%02X ", data[i]);
    }
    ESP_LOGI(usb_hid_mouse_tag, "Generic report [%d]: %s", length, hex_buf);
}

/**
 * @brief       USB HID Host 接口事件
 * @param       hid_device_handle:设备句柄
 * @param       event:设备事件
 * @param       arg:未使用
 * @retval      无
 */
void hid_host_interface_callback(hid_host_device_handle_t hid_device_handle,
                                 const hid_host_interface_event_t event,
                                 void *arg)
{
    uint8_t data[64] = { 0 };
    size_t data_length = 0;
    hid_host_dev_params_t dev_params;
    ESP_ERROR_CHECK(hid_host_device_get_params(hid_device_handle, &dev_params));

    switch (event)
    {
        case HID_HOST_INTERFACE_EVENT_INPUT_REPORT:
            ESP_ERROR_CHECK(hid_host_device_get_raw_input_report_data(hid_device_handle,
                                                                    data,
                                                                    64,
                                                                    &data_length));

            if (HID_PROTOCOL_MOUSE == dev_params.proto)
            {
                hid_host_mouse_report_callback(data, data_length);
            }
            else if (HID_SUBCLASS_BOOT_INTERFACE == dev_params.sub_class)
            {
                /* 非鼠标的BOOT设备（如键盘）*/
            }
            else if (data_length >= sizeof(hid_mouse_input_report_boot_t))
            {
                /* proto=0的非标准鼠标（如部分无线鼠标），尝试按鼠标解析 */
                hid_host_mouse_report_callback(data, data_length);
            }
            else
            {
                hid_host_generic_report_callback(data, data_length);
            }

            break;
        case HID_HOST_INTERFACE_EVENT_DISCONNECTED:
            ESP_LOGI(usb_hid_mouse_tag, "HID Device, protocol '%s' DISCONNECTED",
                    hid_proto_name_str[dev_params.proto]);

            const app_event_queue_t evt_queue = {
                .event_group = APP_EVENT,   /* 一般事件 */
                .hid_host_device = {0},     /* 设备信息清零 */
                .mouse_flag = DISCONNECT,   /* 鼠标处于离线状态 */
                .coordinate_buf = {0},      /* 无坐标数据 */
            };

            if (app_event_queue)
            {
                xQueueSend(app_event_queue, &evt_queue, 0);     /* 发送消息 */
            }

            ESP_ERROR_CHECK(hid_host_device_close(hid_device_handle));
            break;
        case HID_HOST_INTERFACE_EVENT_TRANSFER_ERROR:
            ESP_LOGI(usb_hid_mouse_tag, "HID Device, protocol '%s' TRANSFER_ERROR",
                    hid_proto_name_str[dev_params.proto]);
            break;
        default:
            ESP_LOGE(usb_hid_mouse_tag, "HID Device, protocol '%s' Unhandled event",
                    hid_proto_name_str[dev_params.proto]);
            break;
    }
}

/**
 * @brief       USB HID Host 设备事件
 * @param       hid_device_handle:设备句柄
 * @param       event:设备事件
 * @param       arg:未使用
 * @retval      无
 */
void hid_host_device_event(hid_host_device_handle_t hid_device_handle,
                           const hid_host_driver_event_t event,
                           void *arg)
{
    switch (event)
    {
        case HID_HOST_DRIVER_EVENT_CONNECTED:
        {
            hid_host_dev_params_t dev_params;
            ESP_ERROR_CHECK(hid_host_device_get_params(hid_device_handle, &dev_params));
            ESP_LOGI(usb_hid_mouse_tag, "HID Device, protocol '%s' CONNECTED (sub_class=%d, addr=%d, iface=%d)",
                    hid_proto_name_str[dev_params.proto], dev_params.sub_class, dev_params.addr, dev_params.iface_num);

            const hid_host_device_config_t dev_config = {
                .callback = hid_host_interface_callback,    /* hid接口回调函数 */
                .callback_arg = NULL                        /* 回调函数传入参数 */
            };
            /* 打开hid host设备 */
            ESP_ERROR_CHECK(hid_host_device_open(hid_device_handle, &dev_config));

            if (HID_SUBCLASS_BOOT_INTERFACE == dev_params.sub_class)
            {
                ESP_ERROR_CHECK(hid_class_request_set_protocol(hid_device_handle, HID_REPORT_PROTOCOL_BOOT));

                if (HID_PROTOCOL_KEYBOARD == dev_params.proto)
                {
                    ESP_ERROR_CHECK(hid_class_request_set_idle(hid_device_handle, 0, 0));
                }
            }
            /* 开始hid host 设备 */
            ESP_ERROR_CHECK(hid_host_device_start(hid_device_handle));
            break;
        }
        default:
            break;
    }
}

/**
 * @brief       USB主机库的任务函数
 * @param       arg:未使用
 * @retval      无
 */
static void usb_lib_task(void *arg)
{
    /* 主机配置 */
    const usb_host_config_t host_config = {
        .skip_phy_setup = false,
        .intr_flags = ESP_INTR_FLAG_LEVEL1,
    };
    /* usb host安装 */
    ESP_ERROR_CHECK(usb_host_install(&host_config));
    xTaskNotifyGive(arg);

    while (true)
    {
        uint32_t event_flags;
        usb_host_lib_handle_events(portMAX_DELAY, &event_flags);
        /* 只能注册一个客户端 */
        if (event_flags & USB_HOST_LIB_EVENT_FLAGS_NO_CLIENTS)
        {
            ESP_ERROR_CHECK(usb_host_device_free_all());
            break;
        }
    }

    vTaskDelay(10); /* 必须延时 */
    /* 注销USB HOST */
    ESP_ERROR_CHECK(usb_host_uninstall());
    /* 删除当前任务 */
    vTaskDelete(NULL);
}

/**
 * @brief       HID设备回调函数
 * @param       hid_device_handle:HID设备句柄
 * @param       event:HID设备事件
 * @param       arg:未使用
 * @retval      无
 */
void hid_host_device_callback(hid_host_device_handle_t hid_device_handle,
                              const hid_host_driver_event_t event,
                              void *arg)
{
    const app_event_queue_t evt_queue = {
        .event_group = APP_EVENT_HID_HOST,              /* HID事件 */
        .hid_host_device.handle = hid_device_handle,    /* hid句柄 */
        .hid_host_device.event = event,                 /* 事件 */
        .hid_host_device.arg = arg,                     /* 传入参数 */
        .mouse_flag = CONNECT,                          /* 鼠标处于在线状态 */
        .coordinate_buf = {0},                          /* 无坐标数据 */
    };

    if (app_event_queue)
    {
        xQueueSend(app_event_queue, &evt_queue, 0);     /* 发送消息 */
    }
}

/**
 * @brief       鼠标初始化
 * @param       无
 * @retval      ESP_OK:初始化成功
 */
esp_err_t usb_hid_mouse(void)
{
    /* 先创建消息队列，避免HID设备事件在队列创建前到达而丢失 */
    app_event_queue = xQueueCreate(10, sizeof(app_event_queue_t));
    if (app_event_queue == NULL)
    {
        return ESP_ERR_NO_MEM;
    }

    /* 创建USB线程 */
    BaseType_t task_created = xTaskCreatePinnedToCore(usb_lib_task,
                                                     "usb_events",
                                                     4096,
                                                     xTaskGetCurrentTaskHandle(),
                                                     2, NULL, 0);
    assert(task_created == pdTRUE);

    /* 等待usb_lib_task的通知继续 */
    ulTaskNotifyTake(false, 1000);

    /* HID 主机配置 */
    const hid_host_driver_config_t hid_host_driver_config = {
        .create_background_task = true,             /* 创建回调函数任务 */
        .task_priority = 5,                         /* 优先级5 */
        .stack_size = 4096,                         /* 任务堆栈 */
        .core_id = 0,                               /* 内核ID */
        .callback = hid_host_device_callback,       /* 回调函数，即任务函数 */
        .callback_arg = NULL                        /* 回调函数传入参数 */
    };
    /* 初始化hid host */
    ESP_ERROR_CHECK(hid_host_install(&hid_host_driver_config));

    return ESP_OK;
}
