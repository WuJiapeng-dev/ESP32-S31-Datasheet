/**
 ******************************************************************************
 * @file        main.c
 * @version     V1.0
 * @brief       USB模拟U盘实验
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
#include "driver/sdmmc_host.h"
#include "sdmmc_cmd.h"
#include <stdio.h>

static const char *TAG = "example_main";
static sdmmc_card_t card;                   /* SD卡对象, MSC存储层长期引用 */

#define TUSB_DESC_TOTAL_LEN (TUD_CONFIG_DESC_LEN + TUD_MSC_DESC_LEN)

enum {
    ITF_NUM_MSC = 0,
    ITF_NUM_TOTAL
};

enum {
    EDPT_MSC_OUT = 0x01,
    EDPT_MSC_IN  = 0x81,
};

/* 初始化SDMMC(4线), 未插卡时每500ms重试 */
static void sdmmc_init(void)
{
    sdmmc_slot_config_t slot_config = SDMMC_SLOT_CONFIG_DEFAULT();
    slot_config.width = 4;
    slot_config.clk = GPIO_NUM_24;
    slot_config.cmd = GPIO_NUM_25;
    slot_config.d0  = GPIO_NUM_20;
    slot_config.d1  = GPIO_NUM_21;
    slot_config.d2  = GPIO_NUM_22;
    slot_config.d3  = GPIO_NUM_23;
    slot_config.flags |= SDMMC_SLOT_FLAG_INTERNAL_PULLUP;

    sdmmc_host_t host = SDMMC_HOST_DEFAULT();
    host.max_freq_khz = SDMMC_FREQ_HIGHSPEED;   /* 40MHz */

    ESP_ERROR_CHECK((*host.init)());
    ESP_ERROR_CHECK(sdmmc_host_init_slot(host.slot, &slot_config));

    while (sdmmc_card_init(&host, &card) != ESP_OK)
    {
        ESP_LOGE(TAG, "No SD card, insert card and retry...");
        lcd_show_string(30, 130, 200, 16, 16, "No SD Card!     ", RED);
        vTaskDelay(pdMS_TO_TICKS(500));
    }
    lcd_show_string(30, 130, 200, 16, 16, "SD Card OK      ", BLUE);
    sdmmc_card_print_info(stdout, &card);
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
    lcd_show_string(30, 70, 200, 16, 16, "USB SD TEST", RED);
    lcd_show_string(30, 90, 200, 16, 16, "WKS SMART", RED);

    sdmmc_init();       /* 阻塞直到检测到SD卡 */

    tinyusb_msc_storage_handle_t storage_hdl;
    const tinyusb_msc_storage_config_t msc_cfg = {
        .medium.card = &card,       /* SD卡作为MSC存储介质 */
    };
    ESP_ERROR_CHECK(tinyusb_msc_new_storage_sdmmc(&msc_cfg, &storage_hdl));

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
