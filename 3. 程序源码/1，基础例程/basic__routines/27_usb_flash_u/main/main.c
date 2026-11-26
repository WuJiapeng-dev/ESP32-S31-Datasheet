/**
 ******************************************************************************
 * @file        main.c
 * @version     V1.0
 * @brief       USB模拟Flash实验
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
#include "tinyusb.h"
#include "tinyusb_msc.h"
#include "tinyusb_default_config.h"
#include "esp_partition.h"
#include "wear_levelling.h"
#include <stdio.h>

static const char *TAG = "example_main";

#define TUSB_DESC_TOTAL_LEN (TUD_CONFIG_DESC_LEN + TUD_MSC_DESC_LEN)

enum {
    ITF_NUM_MSC = 0,
    ITF_NUM_TOTAL
};

enum {
    EDPT_MSC_OUT = 0x01,
    EDPT_MSC_IN  = 0x81,
};

/**
 * @brief       子分区初始化
 * @param       wl_handle:wear levelling handle
 * @retval      ESP_OK:初始化成功
 */
static esp_err_t storage_init_spiflash(wl_handle_t *wl_handle)
{
    ESP_LOGI(TAG, "Initializing wear levelling");

    const esp_partition_t *data_partition = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_SPIFFS, "storage");

    if (data_partition == NULL)
    {
        ESP_LOGE(TAG, "Failed to find FATFS partition. Check the partition table.");
        return ESP_ERR_NOT_FOUND;
    }

    return wl_mount(data_partition, wl_handle);
}

/* USB设备描述符 */
static const tusb_desc_device_t descriptor_config = {
    .bLength            = sizeof(descriptor_config), /* 描述符长度 */
    .bDescriptorType    = TUSB_DESC_DEVICE,          /* 描述符类型 */
    .bcdUSB             = 0x0200,                    /* USB规格版本号 */
    .bDeviceClass       = TUSB_CLASS_MISC,           /* IAD复合设备 */
    .bDeviceSubClass    = MISC_SUBCLASS_COMMON,      /* 子类代码(由USB-IF分配) */
    .bDeviceProtocol    = MISC_PROTOCOL_IAD,         /* 协议代码(由USB-IF分配) */
    .bMaxPacketSize0    = CFG_TUD_ENDPOINT0_SIZE,    /* 端点0最大包大小 */
    .idVendor           = 0x303A,                    /* 供应商ID */
    .idProduct          = 0x4002,                    /* 产品ID */
    .bcdDevice          = 0x100,                     /* 设备版本号 */
    .iManufacturer      = 0x01,                      /* 厂商字符串索引 */
    .iProduct           = 0x02,                      /* 产品字符串索引 */
    .iSerialNumber      = 0x03,                      /* 序列号字符串索引 */
    .bNumConfigurations = 0x01                       /* 配置数量 */
};

/* 配置描述符(配置号, 接口数, 字符串索引, 总长度, 属性, 功耗mA) */
static uint8_t const msc_fs_configuration_desc[] = {
    TUD_CONFIG_DESCRIPTOR(1, ITF_NUM_TOTAL, 0, TUSB_DESC_TOTAL_LEN, TUSB_DESC_CONFIG_ATT_REMOTE_WAKEUP, 100),
    /* MSC接口(接口号, 字符串索引, OUT端点, IN端点, 包大小) */
    TUD_MSC_DESCRIPTOR(ITF_NUM_MSC, 0, EDPT_MSC_OUT, EDPT_MSC_IN, 64),
};

#if (TUD_OPT_HIGH_SPEED)
/* 高速设备限定符 */
static const tusb_desc_device_qualifier_t device_qualifier = {
    .bLength            = sizeof(tusb_desc_device_qualifier_t), /* 描述符长度 */
    .bDescriptorType    = TUSB_DESC_DEVICE_QUALIFIER,           /* 设备限定符类型 */
    .bcdUSB             = 0x0200,                               /* USB规格版本号 */
    .bDeviceClass       = TUSB_CLASS_MISC,                      /* 类代码 */
    .bDeviceSubClass    = MISC_SUBCLASS_COMMON,                 /* 子类代码 */
    .bDeviceProtocol    = MISC_PROTOCOL_IAD,                    /* 协议代码 */
    .bMaxPacketSize0    = CFG_TUD_ENDPOINT0_SIZE,               /* 端点0最大包大小 */
    .bNumConfigurations = 0x01,                                 /* 其他速度配置数量 */
    .bReserved          = 0                                     /* 保留, 必须为0 */
};

/* 高速配置描述符(端点包大小512) */
static uint8_t const msc_hs_configuration_desc[] = {
    TUD_CONFIG_DESCRIPTOR(1, ITF_NUM_TOTAL, 0, TUSB_DESC_TOTAL_LEN, TUSB_DESC_CONFIG_ATT_REMOTE_WAKEUP, 100),
    TUD_MSC_DESCRIPTOR(ITF_NUM_MSC, 0, EDPT_MSC_OUT, EDPT_MSC_IN, 512),
};
#endif

/* 字符串描述符 */
static char const *string_desc_arr[] = {
    (const char[]) { 0x09, 0x04 },  /* 0: 支持英文 (0x0409) */
    "TinyUSB",                      /* 1: 生产商 */
    "TinyUSB Device",               /* 2: 产品 */
    "123456",                       /* 3: 序列号 */
};

/**
 * @brief       程序入口
 */
void app_main(void)
{
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND)
    {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ESP_ERROR_CHECK(nvs_flash_init());
    }

    led_init();
    lcd_init();
    lcd_show_string(30, 50, 200, 16, 16, "ESP32-S31", RED);
    lcd_show_string(30, 70, 200, 16, 16, "USB Flash TEST", RED);
    lcd_show_string(30, 90, 200, 16, 16, "WKS SMART", RED);

    /* 初始化storage子分区并挂载磨损均衡 */
    static wl_handle_t wl_handle = WL_INVALID_HANDLE;
    ESP_ERROR_CHECK(storage_init_spiflash(&wl_handle));
    lcd_show_string(30, 130, 200, 16, 16, "Flash OK        ", BLUE);

    /* Flash作为MSC存储介质: 启动时挂载到应用侧(无文件系统时自动格式化),
       USB连接后由驱动自动切换给主机 */
    tinyusb_msc_storage_handle_t storage_hdl;
    const tinyusb_msc_storage_config_t msc_cfg = {
        .medium.wl_handle = wl_handle,                          /* 磨损均衡句柄指向storage分区 */
        .fat_fs = {
            .config.max_files = 5,                              /* 应用侧最多同时打开5个文件 */
        },
        .mount_point = TINYUSB_MSC_STORAGE_MOUNT_APP,           /* 启动时挂载到应用侧 */
    };
    ESP_ERROR_CHECK(tinyusb_msc_new_storage_spiflash(&msc_cfg, &storage_hdl));

    /* ESP32-S31 只有1个USB控制器(DWC2 HS), port 0 即该HS控制器 */
    const tinyusb_config_t tusb_cfg = {
        .port = TINYUSB_PORT_FULL_SPEED_0,                         /* S31唯一端口, 实为HS控制器 */
        .phy.skip_setup = false,                                   /* 由驱动自动初始化USB PHY */
        .task = TINYUSB_TASK_DEFAULT(),                            /* 默认栈4096/优先级5 */
        .descriptor.device = &descriptor_config,                   /* 设备描述符 */
        .descriptor.string = string_desc_arr,                      /* 字符串描述符表 */
        .descriptor.string_count = sizeof(string_desc_arr) / sizeof(string_desc_arr[0]), /* 字符串数量 */
#if (TUD_OPT_HIGH_SPEED)
        .descriptor.full_speed_config = msc_fs_configuration_desc, /* 全速配置描述符 */
        .descriptor.high_speed_config = msc_hs_configuration_desc, /* 高速配置描述符 */
        .descriptor.qualifier = &device_qualifier,                 /* 高速设备限定符 */
#else
        .descriptor.full_speed_config = msc_fs_configuration_desc, /* 全速配置描述符 */
#endif
    };
    ESP_ERROR_CHECK(tinyusb_driver_install(&tusb_cfg));

    while (1)
    {
        led_blink();
        vTaskDelay(pdMS_TO_TICKS(500));
    }
}
