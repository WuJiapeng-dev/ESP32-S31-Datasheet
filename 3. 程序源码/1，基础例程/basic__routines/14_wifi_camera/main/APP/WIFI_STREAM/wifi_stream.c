/**
 ******************************************************************************
 * @file        wifi_stream.c
 * @version     V1.0
 * @brief       WiFi MJPEG推流模块
 *              - WiFi STA模式连接路由器
 *              - HTTP服务器提供 /stream 端点 (MJPEG over HTTP)
 *              - RGB565 → JPEG 硬件编码
 ******************************************************************************
 * @attention   Waiken-Smart 慧勤智远
 *
 * 实验平台:     慧勤智远 ESP32-S31 开发板
 ******************************************************************************
 */

#include <string.h>
#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_http_server.h"
#include "nvs_flash.h"
#include "driver/jpeg_encode.h"
#include "wifi_stream.h"

static const char *TAG = "wifi_stream";

#define WIFI_SSID          CONFIG_EXAMPLE_WIFI_SSID            /*WiFi 名称*/
#define WIFI_PASS          CONFIG_EXAMPLE_WIFI_PASSWORD        /*WiFi 密码*/
#define WIFI_MAX_RETRY     10                                  /*WiFi 最大重连次数*/

/* MJPEG multipart boundary */
#define MJPEG_BOUNDARY        "mjpegboundary"
#define MJPEG_CONTENT_TYPE    "multipart/x-mixed-replace;boundary=" MJPEG_BOUNDARY

/* JPEG 编码质量 (1-100) */
#define JPEG_QUALITY          60

/* 推流帧缓冲大小：最大支持 1M JPEG */
#define JPEG_BUF_MAX_SIZE     (1024 * 1024)

static SemaphoreHandle_t s_frame_mutex   = NULL;               /* 保护帧缓冲 */
static SemaphoreHandle_t s_wifi_sem      = NULL;               /* WiFi连接同步 */
static SemaphoreHandle_t s_frame_ready   = NULL;               /* 新帧就绪通知 */

/* 最新帧的JPEG数据（由 wifi_stream_push_frame 写入） */
static uint8_t  *s_jpeg_buf   = NULL;
static size_t    s_jpeg_len   = 0;
static uint32_t  s_frame_seq  = 0;                             /* 帧序号 */

static httpd_handle_t s_server = NULL;
static jpeg_encoder_handle_t s_jpeg_enc = NULL;

/**
 * @brief      分配JPEG输出缓冲并创建硬件JPEG编码引擎
 * @param      无
 * @retval     ESP_OK:成功; ESP_FAIL:失败
 */
static esp_err_t jpeg_encoder_create(void)
{
    jpeg_encode_engine_cfg_t enc_cfg = {
        .timeout_ms = 70,
    };
    esp_err_t ret = jpeg_new_encoder_engine(&enc_cfg, &s_jpeg_enc);
    if (ret != ESP_OK) {
        return ret;
    }

    /* 输出缓冲需满足cache行和DMA2D(16字节)对齐, 使用IDF提供的分配接口 */
    jpeg_encode_memory_alloc_cfg_t mem_cfg = {
        .buffer_direction = JPEG_ENC_ALLOC_OUTPUT_BUFFER,
    };
    size_t allocated_size = 0;
    s_jpeg_buf = jpeg_alloc_encoder_mem(JPEG_BUF_MAX_SIZE, &mem_cfg, &allocated_size);
    if (!s_jpeg_buf) {
        ESP_LOGE(TAG, "JPEG缓冲分配失败");
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

/**
 * @brief       将 RGB565 帧编码为 JPEG，结果写入 s_jpeg_buf/s_jpeg_len
 * @note        传感器侧已调整OV5640输出为小端序(见dvp_cam初始化)
 * @param       rgb565:待编码的一帧 RGB565 原始数据   w:图像宽度    h：图像高度
 * @retval      ESP_OK:成功; ESP_FAIL:失败
 */
static esp_err_t encode_frame_to_jpeg(const uint8_t *rgb565, uint32_t w, uint32_t h)
{
    if (!s_jpeg_enc) return ESP_FAIL;

    /* ESP32-S31 硬件 JPEG 编码器配置 */
    jpeg_encode_cfg_t cfg = {
        .src_type     = JPEG_ENCODE_IN_FORMAT_RGB565,              /* 输入格式：RGB565 */
        .sub_sample   = JPEG_DOWN_SAMPLING_YUV420,                 /* 色度二次采样 */
        .image_quality = JPEG_QUALITY,                             /* 图像质量 1-100 */
        .width        = w,
        .height       = h,
    };

    uint32_t out_len = 0;
    esp_err_t ret = jpeg_encoder_process(s_jpeg_enc,
                                         &cfg,
                                         (const uint8_t *)rgb565,
                                         (uint32_t)(w * h * 2),    /* RGB565: 每像素2字节 */
                                         s_jpeg_buf,
                                         JPEG_BUF_MAX_SIZE,
                                         &out_len);
    if (ret == ESP_OK) {
        s_jpeg_len = out_len;
    }
    return ret;
}

/**
 * @brief        HTTP服务器流处理回调函数
 * @param        req:HTTP 请求对象指针
 * @retval       ESP_OK:成功; ESP_FAIL:失败
 */
static esp_err_t stream_handler(httpd_req_t *req)
{
    char part_hdr[128];

    /* 设置响应类型并允许跨域/禁用缓存 */
    esp_err_t ret = httpd_resp_set_type(req, MJPEG_CONTENT_TYPE);
    if (ret != ESP_OK) return ret;

    httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");
    httpd_resp_set_hdr(req, "Cache-Control", "no-cache");

    ESP_LOGI(TAG, "新客户端连接，开始推流");

    while (1) {
        /* 阻塞等待新帧就绪信号（最多等 200ms，避免客户端超时） */
        if (xSemaphoreTake(s_frame_ready, pdMS_TO_TICKS(200)) != pdTRUE) {
            continue;  /* 超时则继续等待 */
        }

        /* 加锁读取 JPEG 数据(与编码线程互斥) */
        if (xSemaphoreTake(s_frame_mutex, pdMS_TO_TICKS(50)) != pdTRUE) continue;

        size_t  len = s_jpeg_len;                                      /* 当前帧JPEG长度 */

        /* 构造 multipart 头 */
        int hdr_len = snprintf(part_hdr, sizeof(part_hdr),
                               "--" MJPEG_BOUNDARY "\r\n"
                               "Content-Type: image/jpeg\r\n"
                               "Content-Length: %u\r\n\r\n",
                               (unsigned)len);

        /* 发送 part 头 */
        ret = httpd_resp_send_chunk(req, part_hdr, hdr_len);
        if (ret != ESP_OK) { xSemaphoreGive(s_frame_mutex); break; }

        /* 发送 JPEG 数据 */
        ret = httpd_resp_send_chunk(req, (const char *)s_jpeg_buf, len);

        xSemaphoreGive(s_frame_mutex);

        if (ret != ESP_OK) break;

        /* 发送 part 结束 */
        ret = httpd_resp_send_chunk(req, "\r\n", 2);
        if (ret != ESP_OK) break;
    }

    ESP_LOGI(TAG, "客户端断开");
    httpd_resp_send_chunk(req, NULL, 0);
    return ESP_OK;
}

/**
 * @brief        首页处理回调:返回一个内嵌 /stream 视频的HTML页面
 * @param        req:HTTP 请求对象指针
 * @retval       ESP_OK:成功
 */
static esp_err_t index_handler(httpd_req_t *req)
{
    const char *html =
        "<html><head><meta charset='utf-8'>"
        "<title>ESP32-S31 Camera</title></head><body>"
        "<h2>ESP32-S31 DVP Camera WiFi Stream</h2>"
        "<img src='/stream' style='max-width:100%;'/>"         /* img标签直接嵌入MJPEG流 */
        "</body></html>";
    httpd_resp_set_type(req, "text/html");
    httpd_resp_send(req, html, HTTPD_RESP_USE_STRLEN);
    return ESP_OK;
}

/* 路由: 根路径 "/" -> 首页 */
static const httpd_uri_t uri_index = {
    .uri      = "/",
    .method   = HTTP_GET,
    .handler  = index_handler,
};

/* 路由: "/stream" -> MJPEG推流 */
static const httpd_uri_t uri_stream = {
    .uri      = "/stream",
    .method   = HTTP_GET,
    .handler  = stream_handler,
};

/**
 * @brief        启动HTTP服务器并注册路由
 * @param        无
 * @retval       ESP_OK:成功; ESP_FAIL:失败
 */
static esp_err_t start_http_server(void)
{
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.stack_size        = 8192;                             /* 处理任务栈大小 */
    cfg.max_open_sockets  = 7;                                /* 最大并发连接数 */
    cfg.lru_purge_enable  = true;                             /* 连接满时回收最久未用的连接 */
    cfg.recv_wait_timeout = 10;                               /* 接收超时(s) */
    cfg.send_wait_timeout = 10;                               /* 发送超时(s) */

    ESP_LOGI(TAG, "启动HTTP服务器，端口 %d", cfg.server_port);
    if (httpd_start(&s_server, &cfg) != ESP_OK) {
        ESP_LOGE(TAG, "HTTP服务器启动失败");
        return ESP_FAIL;
    }
    httpd_register_uri_handler(s_server, &uri_index);         /* 注册首页路由 */
    httpd_register_uri_handler(s_server, &uri_stream);        /* 注册推流路由 */
    return ESP_OK;
}

/*wifi 事件处理*/
static int s_retry_num = 0;   /* 重连次数计数 */

/**
 * @brief        WiFi/IP 事件回调处理
 * @param        arg:用户参数  base:事件类别  event_id:事件ID  event_data:事件数据
 * @retval       无
 */
static void wifi_event_handler(void *arg, esp_event_base_t base,
                                int32_t event_id, void *event_data)
{
    if (base == WIFI_EVENT && event_id == WIFI_EVENT_STA_START) {
        esp_wifi_connect();                                     /* STA启动后发起连接 */
    } else if (base == WIFI_EVENT && event_id == WIFI_EVENT_STA_DISCONNECTED) {
        if (s_retry_num < WIFI_MAX_RETRY) {                     /* 未达最大次数则重连 */
            esp_wifi_connect();
            s_retry_num++;
            ESP_LOGW(TAG, "WiFi重连 (%d/%d)...", s_retry_num, WIFI_MAX_RETRY);
        } else {
            ESP_LOGE(TAG, "WiFi连接失败，已达最大重试次数");
            xSemaphoreGive(s_wifi_sem);  /* 解除阻塞 */
        }
    } else if (base == IP_EVENT && event_id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *ev = (ip_event_got_ip_t *)event_data;
        /* 连接成功后屏蔽WiFi驱动内部info日志(如(spr)周期打印), 仅保留告警和错误 */
        esp_log_level_set("wifi", ESP_LOG_WARN);
        ESP_LOGI(TAG, "WiFi连接成功，IP: " IPSTR, IP2STR(&ev->ip_info.ip));
        ESP_LOGI(TAG, "浏览器访问: http://" IPSTR "/stream", IP2STR(&ev->ip_info.ip));
        s_retry_num = 0;                                          /* 连接成功,重连计数清零 */
        xSemaphoreGive(s_wifi_sem);                               /* 通知初始化流程连接完成 */
    }
}

/**
 * @brief        初始化WiFi为STA模式并阻塞等待连接结果
 * @param        无
 * @retval       ESP_OK:连接成功; ESP_FAIL/其他:失败
 */
static esp_err_t wifi_sta_init(void)
{
    esp_err_t ret;

    s_wifi_sem = xSemaphoreCreateBinary();
    if (!s_wifi_sem) return ESP_ERR_NO_MEM;

    ret = esp_netif_init();
    if (ret != ESP_OK) { ESP_LOGE(TAG, "esp_netif_init failed: 0x%x", ret); return ret; }

    ret = esp_event_loop_create_default();
    if (ret != ESP_OK && ret != ESP_ERR_INVALID_STATE) {
        ESP_LOGE(TAG, "event_loop_create failed: 0x%x", ret); return ret;
    }
    esp_netif_create_default_wifi_sta();

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ret = esp_wifi_init(&cfg);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "esp_wifi_init failed: 0x%x", ret);
        return ret;
    }

    ret = esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, wifi_event_handler, NULL);
    if (ret != ESP_OK) { ESP_LOGE(TAG, "event register failed: 0x%x", ret); return ret; }

    ret = esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, wifi_event_handler, NULL);
    if (ret != ESP_OK) { ESP_LOGE(TAG, "event register failed: 0x%x", ret); return ret; }

    wifi_config_t wifi_cfg = {
        .sta = {
            .ssid     = WIFI_SSID,
            .password = WIFI_PASS,
            .threshold.authmode = WIFI_AUTH_WPA2_PSK,
        },
    };
    ret = esp_wifi_set_mode(WIFI_MODE_STA);
    if (ret != ESP_OK) { ESP_LOGE(TAG, "set_mode failed: 0x%x", ret); return ret; }

    ret = esp_wifi_set_config(WIFI_IF_STA, &wifi_cfg);
    if (ret != ESP_OK) { ESP_LOGE(TAG, "set_config failed: 0x%x", ret); return ret; }

    ret = esp_wifi_start();
    if (ret != ESP_OK) { ESP_LOGE(TAG, "wifi_start failed: 0x%x", ret); return ret; }

    ESP_LOGI(TAG, "等待WiFi连接，SSID: %s", WIFI_SSID);
    xSemaphoreTake(s_wifi_sem, portMAX_DELAY);

    return (s_retry_num < WIFI_MAX_RETRY) ? ESP_OK : ESP_FAIL;
}

/**
 * @brief        WiFi推流模块初始化(创建编码器→分配缓冲→连WiFi→启HTTP服务器)
 * @param        无
 * @retval       ESP_OK:成功; 其他:失败(阻塞至WiFi连接成功或失败)
 */
esp_err_t wifi_stream_init(void)
{
    /* 初始化硬件JPEG编码器(创建引擎并分配输出缓冲) */
    esp_err_t ret = jpeg_encoder_create();
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "JPEG编码器创建失败: 0x%x", ret);
        return ret;
    }

    s_frame_mutex = xSemaphoreCreateMutex();
    if (!s_frame_mutex) return ESP_ERR_NO_MEM;

    s_frame_ready = xSemaphoreCreateBinary();
    if (!s_frame_ready) return ESP_ERR_NO_MEM;

    /* 连接WiFi */
    ret = wifi_sta_init();
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "WiFi初始化失败");
        return ret;
    }

    /* 启动HTTP服务器 */
    return start_http_server();
}

/**
 * @brief        推送一帧摄像头数据
 * @param        rgb565_buf:一帧RGB565数据  width:宽度  height:高度
 * @retval       ESP_OK:成功或跳帧; ESP_FAIL/ESP_ERR_INVALID_ARG:失败
 */
esp_err_t wifi_stream_push_frame(const uint8_t *rgb565_buf, uint32_t width, uint32_t height)
{
    if (!s_jpeg_buf || !s_frame_mutex) return ESP_FAIL;               /* 模块未初始化 */
    if (!rgb565_buf) return ESP_ERR_INVALID_ARG;                      /* 入参无效 */

    /* 非阻塞加锁：如果上一帧还在传输则跳过本帧 */
    if (xSemaphoreTake(s_frame_mutex, 0) != pdTRUE) {
        return ESP_OK;                                                /* 跳帧，不阻塞摄像头 */
    }

    esp_err_t ret = encode_frame_to_jpeg(rgb565_buf, width, height);  /* 编码为JPEG */
    if (ret == ESP_OK) {
        s_frame_seq++;
        xSemaphoreGive(s_frame_ready);  /* 通知流处理器有新帧 */
    }

    xSemaphoreGive(s_frame_mutex);
    return ret;
}
