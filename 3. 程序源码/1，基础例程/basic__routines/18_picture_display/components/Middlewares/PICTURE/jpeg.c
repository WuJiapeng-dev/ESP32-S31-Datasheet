/**
 ******************************************************************************
 * @file        jpeg.c
 * @version     V1.0
 * @brief       图片解码-jpeg解码 代码
 ******************************************************************************
 * @attention   Waiken-Smart 慧勤智远
 * 
 * 实验平台:     慧勤智远 ESP32-S31 开发板
 ******************************************************************************
 */

#include "jpeg.h"
#include "ppa_rotate.h"
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#include <string.h>

static const char *TAG = "jpeg";

/* Configuration parameters for the JPEG decoder engine */
static jpeg_decode_engine_cfg_t decode_eng_cfg = {
    .intr_priority = 0,
    .timeout_ms = 40,
};

/* Configuration parameters for a JPEG decoder image process */
static jpeg_decode_cfg_t decode_cfg_rgb = {
    .output_format = JPEG_DECODE_OUT_FORMAT_RGB565, /* RGB565 */
    .rgb_order = JPEG_DEC_RGB_ELEMENT_ORDER_BGR,
};

/* JPEG decoder memory allocation config */
static jpeg_decode_memory_alloc_cfg_t rx_mem_cfg = {
    .buffer_direction = JPEG_DEC_ALLOC_OUTPUT_BUFFER,
};
static jpeg_decode_memory_alloc_cfg_t tx_mem_cfg = {
    .buffer_direction = JPEG_DEC_ALLOC_INPUT_BUFFER,
};

TickType_t jpeg_decode(const char *filename, int width, int height)
{
    jpeg_decoder_handle_t jpgd_handle = NULL;
    uint8_t *tx_buf = NULL;
    uint8_t *rx_buf = NULL;
    int fd = -1;
    TickType_t startTick, endTick, diffTick;
    size_t jpeg_size = 0;

    startTick = xTaskGetTickCount();

    /* Convert FatFs path "0:/..." to VFS path "/sdcard/..." */
    char vfs_path[256];
    if (strncmp(filename, "0:", 2) == 0)
    {
        snprintf(vfs_path, sizeof(vfs_path), "/sdcard%s", filename + 2);
    }
    else
    {
        strncpy(vfs_path, filename, sizeof(vfs_path) - 1);
        vfs_path[sizeof(vfs_path) - 1] = '\0';
    }

    /* Open file using POSIX API */
    fd = open(vfs_path, O_RDONLY);
    if (fd < 0)
    {
        ESP_LOGW(__FUNCTION__, "Failed to open file [%s] -> [%s]", filename, vfs_path);
        return 0;
    }

    /* Get file size using fstat */
    struct stat st;
    if (fstat(fd, &st) != 0)
    {
        ESP_LOGE(__FUNCTION__, "fstat failed for [%s]", vfs_path);
        close(fd);
        return 0;
    }
    jpeg_size = st.st_size;
    ESP_LOGI(__FUNCTION__, "file: %s, size: %u", filename, (unsigned)jpeg_size);

    if (jpeg_size == 0)
    {
        ESP_LOGE(__FUNCTION__, "file size is 0, skip: %s", filename);
        close(fd);
        return 0;
    }

    /* Allocate tx buffer for JPEG data */
    size_t tx_buffer_size = 0;
    tx_buf = (uint8_t *)jpeg_alloc_decoder_mem(jpeg_size, &tx_mem_cfg, &tx_buffer_size);
    if (tx_buf == NULL)
    {
        ESP_LOGE(__FUNCTION__, "alloc tx buffer error, size: %u", (unsigned)jpeg_size);
        close(fd);
        return 0;
    }

    /* Read file data */
    ssize_t bytes_read = read(fd, tx_buf, jpeg_size);
    close(fd);
    fd = -1;

    if (bytes_read != (ssize_t)jpeg_size)
    {
        ESP_LOGE(TAG, "read error, file size: %u, read: %d", (unsigned)jpeg_size, (int)bytes_read);
        goto cleanup;
    }

    /* Create JPEG decoder engine AFTER file operations complete */
    if (jpeg_new_decoder_engine(&decode_eng_cfg, &jpgd_handle) != ESP_OK)
    {
        ESP_LOGE(__FUNCTION__, "Failed to create JPEG decoder engine");
        goto cleanup;
    }

    /* Parse JPEG header */
    jpeg_decode_picture_info_t header_info;
    if (jpeg_decoder_get_info(tx_buf, jpeg_size, &header_info) != ESP_OK)
    {
        ESP_LOGE(TAG, "jpeg_decoder_get_info failed");
        goto cleanup;
    }
    ESP_LOGI(__FUNCTION__, "header parsed, width is %" PRId32 ", height is %" PRId32, header_info.width, header_info.height);

    /* Allocate rx buffer for decoded output */
    size_t rx_buffer_size = 0;
    rx_buf = (uint8_t *)jpeg_alloc_decoder_mem(header_info.width * header_info.height * 2 * 2, &rx_mem_cfg, &rx_buffer_size);
    if (rx_buf == NULL)
    {
        ESP_LOGE(__FUNCTION__, "alloc rx buffer error");
        goto cleanup;
    }

    /* Decode JPEG */
    uint32_t out_size = 0;
    if (jpeg_decoder_process(jpgd_handle, &decode_cfg_rgb, tx_buf, tx_buffer_size, rx_buf, rx_buffer_size, &out_size) != ESP_OK)
    {
        ESP_LOGE(TAG, "jpeg_decoder_process failed");
        goto cleanup;
    }

    int disp_w = header_info.width;
    int disp_h = header_info.height;
    uint16_t *disp_buf = (uint16_t *)rx_buf;

    /* PPA 硬件缩放 (图片超出屏幕时触发) */
    if (header_info.width > width || header_info.height > height)
    {
        int rot_w, rot_h;
        uint16_t *rotated = ppa_scale_rgb565((uint16_t *)rx_buf, header_info.width, header_info.height,
                                              &rot_w, &rot_h, width, height);

        if (rotated != NULL && rotated != (uint16_t *)rx_buf)
        {
            disp_buf = rotated;
            disp_w = rot_w;
            disp_h = rot_h;
        }
    }

    /* 计算居中绘制的起始坐标 */
    int x_offset = (width - disp_w) / 2;
    int y_offset = (height - disp_h) / 2;

    /* 确保坐标合法性 */
    x_offset = x_offset < 0 ? 0 : x_offset;
    y_offset = y_offset < 0 ? 0 : y_offset;

    /* LCD draw */
    pic_phy.multicolor(x_offset, y_offset, disp_w + x_offset, disp_h + y_offset, disp_buf);

    /* 如果 PPA 分配了新 buffer, 释放它 */
    if (disp_buf != (uint16_t *)rx_buf)
    {
        free(disp_buf);
    }

    jpeg_del_decoder_engine(jpgd_handle);
    free(rx_buf);
    free(tx_buf);

    endTick = xTaskGetTickCount();
    diffTick = endTick - startTick;
    ESP_LOGI(__FUNCTION__, "elapsed time[ms]:%" PRIu32, diffTick * portTICK_PERIOD_MS);

    return diffTick;

cleanup:
    if (fd >= 0) close(fd);
    if (rx_buf) free(rx_buf);
    if (tx_buf) free(tx_buf);
    if (jpgd_handle) jpeg_del_decoder_engine(jpgd_handle);
    return 0;
}
