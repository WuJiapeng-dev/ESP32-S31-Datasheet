/**
 ******************************************************************************
 * @file        dvp_cam.c
 * @version     V1.0
 * @brief       DVP摄像头驱动代码(WiFi推流: 采集RGB565帧 → 编码JPEG → HTTP推送)
 ******************************************************************************
 * @attention   Waiken-Smart 慧勤智远
 *
 * 实验平台:     慧勤智远 ESP32-S31 开发板
 ******************************************************************************
 */

#include "dvp_cam.h"
#include "wifi_stream.h"

static const char *dvp_cam_tag = "dvp_cam";

#define FPS_FUNC_ON   0                                                     /* 帧率显示开关 */

/* OV5640 SCCB与输出格式控制(0x4300: 0x61=默认, 输出大端序; 0x6F=输出小端序) */
#define OV5640_SCCB_ADDR        0x3C                   /* 7位SCCB地址 */
#define OV5640_REG_FORMAT_CTRL0 0x4300                 /* 输出格式控制寄存器 */
#define OV5640_FMT_RGB565_BE    0x61                   /* 默认配置, 输出大端序 */
#define OV5640_FMT_RGB565_LE    0x6F                   /* 输出小端序(与编码器匹配) */

static void dvp_cam_task(void *arg);

/**
 * @brief       通过SCCB(I2C)写OV5640寄存器(16位寄存器地址+8位数据)
 * @param       reg:寄存器地址  val:写入值
 * @retval      ESP_OK:成功; 其他:失败
 */
static esp_err_t dvp_cam_ov5640_write_reg16(uint16_t reg, uint8_t val)
{
    static i2c_master_dev_handle_t dev = NULL;

    if (myiic_bus_handle == NULL)
    {
        return ESP_ERR_INVALID_STATE;
    }
    if (dev == NULL)
    {
        i2c_device_config_t dev_cfg = {
            .dev_addr_length = I2C_ADDR_BIT_LEN_7,
            .device_address  = OV5640_SCCB_ADDR,
            .scl_speed_hz    = 100000,
        };
        esp_err_t ret = i2c_master_bus_add_device(myiic_bus_handle, &dev_cfg, &dev);
        if (ret != ESP_OK)
        {
            return ret;
        }
    }

    uint8_t buf[3] = { (uint8_t)(reg >> 8), (uint8_t)(reg & 0xFF), val };
    return i2c_master_transmit(dev, buf, sizeof(buf), 100);
}

/**
 * @brief       dvp_cam初始化
 * @param       无
 * @retval      ESP_OK:开启成功; ESP_FAIL:开启失败
 */
esp_err_t dvp_cam_init(void)
{
    esp_err_t ret = ESP_OK;
    ret = app_video_main(myiic_bus_handle);                                  /* 初始化摄像头(DVP)硬件和软件接口, 复用myiic的I2C总线 */
    if (ret != ESP_OK)
    {
        ESP_LOGE(dvp_cam_tag, "video main init failed with error 0x%x", ret);
        return ESP_FAIL;
    }

    int video_cam_fd0 = app_video_open(2);                                   /* DVP设备节点 /dev/video2 */
    if (video_cam_fd0 < 0)
    {
        ESP_LOGE(dvp_cam_tag, "video cam open failed");
        return ESP_FAIL;
    }

    ret = app_video_init(video_cam_fd0, APP_VIDEO_FMT_RGB565);               /* 初始化设备并设置捕获视频格式 */
    if (ret != ESP_OK)
    {
        ESP_LOGE(dvp_cam_tag, "Video cam init failed with error 0x%x", ret);
        return ESP_FAIL;
    }

    /* OV5640默认输出大端序RGB565, 而JPEG编码器要求小端序, 不转换会偏色 */
    ret = dvp_cam_ov5640_write_reg16(OV5640_REG_FORMAT_CTRL0, OV5640_FMT_RGB565_LE);
    if (ret == ESP_OK)
    {
        ESP_LOGI(dvp_cam_tag, "传感器输出切换为小端序(0x4300=0x6F)");
    }
    else
    {
        ESP_LOGW(dvp_cam_tag, "传感器字节序设置失败: 0x%x", ret);
    }

    /* 文件描述符按值传入任务(避免传入局部变量地址) */
    xTaskCreatePinnedToCore(dvp_cam_task, "cam stream", 4096, (void *)(intptr_t)video_cam_fd0, 4, NULL, 0);   /* 新建摄像头推流任务 */

    return ESP_OK;
}

/**
 * @brief       摄像头推流任务
 * @param       arg: 传入参数(视频文件描述符)
 * @retval      无
 */
static void dvp_cam_task(void *arg)
{
    int video_fd = (int)(intptr_t)arg;                     /* 视频设备文件描述符 */

    int res = 0;
    struct v4l2_buffer buf;                                /* 视频缓冲信息 */

    int type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    struct v4l2_format format = {0};                       /* 数据流格式 */
    format.type = type;

    /*  CAM BUF设置两个,使用MMAP */
    void *camera_outbuf[2];
    ESP_ERROR_CHECK(camera_set_bufs(video_fd, 2, NULL));    /* 设置CAMERA的帧缓存数量 */
    ESP_ERROR_CHECK(camera_get_bufs(2, &camera_outbuf[0])); /* 获取CAMERA的帧缓冲 */

    ESP_ERROR_CHECK(camera_stream_start(video_fd));         /* 开启视频流 */

#if FPS_FUNC_ON == 1                                        /* FPS_FUNC_ON该宏 打开帧率显示功能 */
    int fps_count = 0;
    int64_t start_time = esp_timer_get_time();
#endif

    if (ioctl(video_fd, VIDIOC_G_FMT, &format) != 0)        /* 获取设置支持的视频格式 */
    {
        ESP_LOGE(dvp_cam_tag, "get fmt failed");
    }

    while (1)
    {
#if FPS_FUNC_ON == 1                                        /* 每50帧统计一次帧率 */
        fps_count++;
        if (fps_count == 50) {
            int64_t end_time = esp_timer_get_time();
            ESP_LOGI(dvp_cam_tag, "fps: %f", 1000000.0 / ((end_time - start_time) / 50.0));
            start_time = end_time;
            fps_count = 0;
        }
#endif
        memset(&buf, 0, sizeof(buf));
        buf.type   = V4L2_BUF_TYPE_VIDEO_CAPTURE;           /* 与前面format.type要一致 */
        buf.memory = V4L2_MEMORY_MMAP;                      /* 内存使用mmap方式 */

        res = ioctl(video_fd, VIDIOC_DQBUF, &buf);          /* 将已经捕获好视频的内存拉出已捕获视频的队列 */
        if (res != 0)
        {
            ESP_LOGE(dvp_cam_tag, "failed to receive video frame");
            continue;                                       /* buf无效, 丢弃本次循环 */
        }

        /* WiFi推流：将原始RGB565帧编码为JPEG并推给HTTP客户端 */
        wifi_stream_push_frame((const uint8_t *)camera_outbuf[buf.index],
                               format.fmt.pix.width,
                               format.fmt.pix.height);

        if (ioctl(video_fd, VIDIOC_QBUF, &buf) != 0)        /* 将空闲的内存加入可捕获视频的队列 */
        {
            ESP_LOGE(dvp_cam_tag, "failed to free video frame");
        }

    }

}
