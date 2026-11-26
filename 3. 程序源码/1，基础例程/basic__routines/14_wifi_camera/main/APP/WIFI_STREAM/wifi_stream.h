/**
 ******************************************************************************
 * @file        wifi_stream.h
 * @version     V1.0
 * @brief       WiFi MJPEG推流模块
 ******************************************************************************
 * @attention   Waiken-Smart 慧勤智远
 *
 * 实验平台:     慧勤智远 ESP32-S31 开发板
 ******************************************************************************
 */

#ifndef __WIFI_STREAM_H
#define __WIFI_STREAM_H

#include "esp_err.h"
#include <stdint.h>
#include <stddef.h>

/**
 * @brief  初始化WiFi(STA模式)并启动HTTP MJPEG流服务器
 * @retval ESP_OK:成功; ESP_FAIL:失败
 */
esp_err_t wifi_stream_init(void);

/**
 * @brief     将一帧RGB565数据编码为JPEG并推送给所有在线客户端
 * @param     rgb565_buf  RGB565原始帧数据指针
 * @param     width       图像宽度(像素)
 * @param     height      图像高度(像素)
 * @retval    ESP_OK:成功; ESP_FAIL:失败或无客户端
 */
esp_err_t wifi_stream_push_frame(const uint8_t *rgb565_buf, uint32_t width, uint32_t height);

#endif /* __WIFI_STREAM_H */
