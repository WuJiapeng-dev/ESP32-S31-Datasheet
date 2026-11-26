/**
 ******************************************************************************
 * @file        main.c
 * @version     V1.0
 * @brief       U盘读取与操作实验
 ******************************************************************************
 * @attention   Waiken-Smart 慧勤智远
 *
 * 实验平台:     慧勤智远 ESP32-S31 开发板
 ******************************************************************************
 */

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs_flash.h"
#include "esp_console.h"
#include "led.h"
#include "lcd.h"
#include "usb_hid_msc.h"
#include "esp_timer.h"
#include <errno.h>
#include <dirent.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <assert.h>


#define MNT_PATH         "/usb:"                /* 虚拟文件系统路径 */
static const char *TAG = "example_main";        /* 消息名称 */
msc_host_device_handle_t msc_device = NULL;     /* msc设备句柄 */
msc_host_vfs_handle_t vfs_handle = NULL;        /* vfs文件系统设备句柄 */
usb_message_t msg = {0};                        /* 定义接收消息 */

static int console_test_speed(int argc, char **argv);
static int console_file_browsing(int argc, char **argv);
static int console_read(int argc, char **argv);
static int console_write(int argc, char **argv);
static int console_info(int argc, char **argv);
static int console_device_cfg(int argc, char **argv);

/* REPL控制器命令 */
const esp_console_cmd_t cmds[] = {
    {
        .command = "file",
        .help = "file browsing",
        .hint = NULL,
        .func = &console_file_browsing,
    },
    {
        .command = "read",
        .help = "read PATH   .eg: read /usb:/README.MD",
        .hint = NULL,
        .func = &console_read,
    },
    {
        .command = "write",
        .help = "write PATH Data   .eg: write /usb:/README.MD Hello ALIENTEK",
        .hint = NULL,
        .func = &console_write,
    },
    {
        .command = "info",
        .help = "Usb flash drive information",
        .hint = NULL,
        .func = &console_info,
    },
    {
        .command = "speed",
        .help = "Test read/write speed,eg: speed /usb:/README.MD",
        .hint = NULL,
        .func = &console_test_speed,
    },
    {
        .command = "device_cfg",
        .help = "Device configuration information",
        .hint = NULL,
        .func = &console_device_cfg,
    },
};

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
 * @brief       递归列出目录下的所有文件和文件夹
 * @param       path 需要列出的目录路径
 * @param       depth 当前目录层级
 * @retval      无
 */
static void list_files(const char *path, int depth)
{
    static uint8_t level = 0;
    DIR *dh = opendir(path);
    const char *full_path = malloc(2048);

    if (!dh)
    {
        ESP_LOGE(TAG, "Unable to open directory %s", path);
        free((void *)full_path);
        return;
    }

    if (!full_path)
    {
        ESP_LOGE(TAG, "No memory for path buffer");
        closedir(dh);
        return;
    }

    struct dirent *d;
    while ((d = readdir(dh)) != NULL)
    {
        vTaskDelay(pdMS_TO_TICKS(10));

        if (strcmp(d->d_name, ".") != 0 && strcmp(d->d_name, "..") != 0)
        {
            snprintf((char *)full_path, 2048, "%s/%s", path, d->d_name);

            if (d->d_type == DT_DIR)
            {
                printf("%s\n", d->d_name);
                level = 1;
                list_files(full_path, depth + 1);  /* 递归列出子目录中的文件和文件夹 */
                level = 0;
            }
            else if (level == 1)
            {
                printf("|___%s\n", d->d_name);
            }
            else
            {
                printf("%s\n", d->d_name);
            }
        }
    }

    free((void *)full_path);
    closedir(dh);
}

/**
 * @brief       测试读写速度
 * @param       argc:传入参数的数量
 * @param       argv:传入参数
 * @retval      -1:读取失败。0:读取成功
 */
static int console_test_speed(int argc, char **argv)
{
    if (msg.id != USB_DEVICE_CONNECTED)
    {
        ESP_LOGE(TAG, "The USB flash drive is not mounted");
        return 0;
    }

    /* 检查是否有参数 */
    if (argc < 2)
    {
        ESP_LOGE(TAG, "Command error!!!. speed PATH   .eg: speed /usb:/README.MD");
        return -1;
    }

    const char *filename = argv[1];
#define ITERATIONS  256     /* 256 * 4kb = 1MB */
#define BUFFER_SIZE 4096    /* 以RAM为代价，更大的缓冲区可以提高读/写性能，对于大多数情况，4kB就足够了 */

    int64_t test_start, test_end;

    FILE *f = fopen(filename, "wb+");

    if (f == NULL)
    {
        ESP_LOGE(TAG, "Failed to open file for writing");
        return -1;
    }
    /* 为这个文件设置更大的缓冲区。它导致更大，更有效的UsB传输 */
    setvbuf(f, NULL, _IOFBF, BUFFER_SIZE);

    /* 分配用于读/写的应用程序缓冲区 */
    uint8_t *data = malloc(BUFFER_SIZE);
    assert(data);

    ESP_LOGI(TAG, "Writing to file %s", filename);
    test_start = esp_timer_get_time();

    for (int i = 0; i < ITERATIONS; i++)
    {
        if (fwrite(data, BUFFER_SIZE, 1, f) == 0)
        {
            fclose(f);
            free(data);
            return -1;
        }
    }

    test_end = esp_timer_get_time();
    ESP_LOGI(TAG, "Write speed %1.2f MiB/s", (BUFFER_SIZE * ITERATIONS) / (float)(test_end - test_start));
    rewind(f);

    ESP_LOGI(TAG, "Reading from file %s", filename);
    test_start = esp_timer_get_time();

    for (int i = 0; i < ITERATIONS; i++)
    {
        if (0 == fread(data, BUFFER_SIZE, 1, f))
        {
            fclose(f);
            free(data);
            return -1;
        }
    }

    test_end = esp_timer_get_time();
    ESP_LOGI(TAG, "Read speed %1.2f MiB/s", (BUFFER_SIZE * ITERATIONS) / (float)(test_end - test_start));

    fclose(f);
    free(data);

    return 0;
}

/**
 * @brief       文件浏览
 * @param       argc:传入参数的数量
 * @param       argv:传入参数
 * @retval      -1:读取失败。0:读取成功
 */
static int console_file_browsing(int argc, char **argv)
{
    if (msg.id != USB_DEVICE_CONNECTED)
    {
        ESP_LOGE(TAG, "The USB flash drive is not mounted");
        return 0;
    }

    list_files(MNT_PATH, 0);
    return 0;
}

/**
 * @brief       读取存储设备的文件
 * @param       argc:传入参数的数量
 * @param       argv:传入参数
 * @retval      -1:读取失败。0:读取成功
 */
static int console_read(int argc, char **argv)
{
    if (msg.id != USB_DEVICE_CONNECTED)
    {
        ESP_LOGE(TAG, "The USB flash drive is not mounted");
        return 0;
    }

    /* 检查是否有参数 */
    if (argc < 2)
    {
        ESP_LOGE(TAG, "Command error!!!. read PATH   .eg: read /usb:/README.MD");
        return -1;
    }

    const char *filename = argv[1];
    FILE *ptr = fopen(filename, "r");

    if (ptr == NULL)
    {
        ESP_LOGE(TAG, "Filename not present - %s", filename);
        return -1;
    }

    char buf[1024];

    while (fgets(buf, 1000, ptr) != NULL)
    {
        printf("%s", buf);
    }

    fclose(ptr);

    return 0;
}

/**
 * @brief       写入存储设备的文件
 * @param       argc:传入参数的数量
 * @param       argv:传入参数
 * @retval      -1:读取失败。0:读取成功
 */
static int console_write(int argc, char **argv)
{
    if (msg.id != USB_DEVICE_CONNECTED)
    {
        ESP_LOGE(TAG, "The USB flash drive is not mounted");
        return 0;
    }

    /* 检查是否有参数 */
    if (argc < 3)
    {
        ESP_LOGE(TAG, "Command error!!!. write PATH Data   .eg: write /usb:/README.MD Hello ALIENTEK");
        return -1;
    }

    const char *filename = argv[1];
    FILE *fd = fopen(filename, "r");
    /* 存储设备没有该文件，则创建该文件 */
    if (!fd)
    {
        fd = fopen(filename, "w");

        if (!fd)
        {
            ESP_LOGE(TAG, "Unable to create file %s", filename);
            return -1;
        }

        fprintf(fd, "%s\n", argv[2]);
        fclose(fd);
    }
    else
    {
        fclose(fd);  /* 关闭只读模式下打开的文件 */

        fd = fopen(filename, "w");

        if (!fd)
        {
            ESP_LOGE(TAG, "Unable to open file %s for writing", filename);
            return -1;
        }

        fprintf(fd, "%s\n", argv[2]);
        fclose(fd);
    }

    return 0;
}

/**
 * @brief       获取U盘信息
 * @param       argc:传入参数的数量
 * @param       argv:传入参数
 * @retval      -1:读取失败。0:读取成功
 */
static int console_info(int argc, char **argv)
{
    if (msg.id != USB_DEVICE_CONNECTED)
    {
        ESP_LOGE(TAG, "The USB flash drive is not mounted");
        return 0;
    }
    /* 获取磁盘信息 */
    msc_host_device_info_t info;
    ESP_ERROR_CHECK(msc_host_get_device_info(msc_device, &info));
    /* 打印磁盘设备信息 */
    uint64_t capacity = ((uint64_t)info.sector_size * info.sector_count) / (1024 * 1024);

    ESP_LOGI(TAG, "Device info:");
    ESP_LOGI(TAG, "Capacity: %llu MB", capacity);
    ESP_LOGI(TAG, "Sector size: %"PRIu32"", info.sector_size);
    ESP_LOGI(TAG, "Sector count: %"PRIu32"", info.sector_count);
    ESP_LOGI(TAG, "PID: 0x%04X", info.idProduct);
    ESP_LOGI(TAG, "VID: 0x%04X", info.idVendor);
#ifndef CONFIG_NEWLIB_NANO_FORMAT
    ESP_LOGI(TAG, "iProduct: %S", info.iProduct);
    ESP_LOGI(TAG, "iManufacturer: %S", info.iManufacturer);
    ESP_LOGI(TAG, "iSerialNumber: %S", info.iSerialNumber);
#endif
    return 0;
}

/**
 * @brief       获取MSC配置信息
 * @param       argc:传入参数的数量
 * @param       argv:传入参数
 * @retval      -1:读取失败。0:读取成功
 */
static int console_device_cfg(int argc, char **argv)
{
    if (msg.id != USB_DEVICE_CONNECTED)
    {
        ESP_LOGE(TAG, "The USB flash drive is not mounted");
        return 0;
    }
    /* 输出MSC配置信息 */
    msc_host_print_descriptors(msc_device);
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
    uint8_t repl_state = 0xAA;

    ret = nvs_flash_init();     /* 初始化NVS */

    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND)
    {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ESP_ERROR_CHECK(nvs_flash_init());
    }

    led_init();         /* LED初始化 */
    lcd_init();         /* LCD初始化 */
    usb_hid_msc_init(); /* USB MSC HOST初始化 */

    /* 创建LED闪烁任务, 提示系统正在运行 */
    xTaskCreate(led_task_fun, "led_task", 2048, NULL, 1, NULL);

    /* 实验信息 */
    lcd_show_string(30, 50, 200, 16, 16, "ESP32-S31", RED);
    lcd_show_string(30, 70, 200, 16, 16, "USB disk TEST", RED);
    lcd_show_string(30, 90, 200, 16, 16, "WKS SMART", RED);
    lcd_show_string(30, 110, 200, 16, 16, "status:disconnect", RED);
    lcd_show_string(30, 130, 200, 16, 16, "Total:          GB", RED);

    while (1)
    {
        /* 接收消息 */
        xQueueReceive(usb_queue, &msg, portMAX_DELAY);

        if (msg.id == USB_DEVICE_CONNECTED)
        {
            ESP_LOGI(TAG, "The USB flash drive is mounted successfully. Procedure");
            /* 检查到U盘，则安装设备 */
            ESP_ERROR_CHECK(msc_host_install_device(msg.data.new_dev_address, &msc_device));
            /* 使用文件系统挂载U盘 */
            const esp_vfs_fat_mount_config_t mount_config = {
                .format_if_mount_failed = false,    /* 挂载失败时不格式化 */
                .max_files = 3,                     /* 打开文件最大数量 */
                .allocation_unit_size = 8192,       /* 簇大小 */
            };
            /* 注册文件系统 */
            ESP_ERROR_CHECK(msc_host_vfs_register(msc_device, MNT_PATH, &mount_config, &vfs_handle));

            if (repl_state == 0xAA)
            {
                /* 交互监视器 */
                esp_console_repl_t *repl = NULL;
                /* 默认配置 */
                esp_console_repl_config_t repl_config = ESP_CONSOLE_REPL_CONFIG_DEFAULT();
                repl_config.prompt = CONFIG_IDF_TARGET ">"; /* 提示符名称 */
                repl_config.max_cmdline_length = 64;        /* 命令行的最大长度。如果为0，则使用默认值 */
                esp_console_register_help_command();        /* 帮助命令 */
                /* 交互监视器使用串口那个通道输出 */
                esp_console_dev_uart_config_t hw_config = ESP_CONSOLE_DEV_UART_CONFIG_DEFAULT();
                /* 新建REPL控制器 */
                ESP_ERROR_CHECK(esp_console_new_repl_uart(&hw_config, &repl_config, &repl));

                for (int count = 0; count < sizeof(cmds) / sizeof(esp_console_cmd_t); count++)
                {
                    /* 添加命令 */
                    ESP_ERROR_CHECK(esp_console_cmd_register(&cmds[count]));
                }
                /* 开始REPL控制器 */
                ESP_ERROR_CHECK(esp_console_start_repl(repl));
                repl_state = 0x00;
            }

            /* 获取磁盘信息 */
            msc_host_device_info_t info;
            ESP_ERROR_CHECK(msc_host_get_device_info(msc_device, &info));
            /* 容量以GB为单位显示(按1024进制) */
            uint64_t capacity_gb = ((uint64_t)info.sector_size * info.sector_count) / (1024ULL * 1024 * 1024);
            lcd_show_string(84, 110, 200, 16, 16, "connected.  ", BLUE);
            lcd_show_num(80, 130, (uint32_t)capacity_gb, 5, 16, BLUE); /* 最大可显示5位数字 */
        }
        if ((msg.id == USB_DEVICE_DISCONNECTED))
        {
            lcd_show_string(84, 110, 200, 16, 16, "disconnect  ", BLUE);

            if (vfs_handle)
            {
                ESP_ERROR_CHECK(msc_host_vfs_unregister(vfs_handle));
                vfs_handle = NULL;
            }
            if (msc_device)
            {
                ESP_ERROR_CHECK(msc_host_uninstall_device(msc_device));
                msc_device = NULL;
            }
        }
    }
}
