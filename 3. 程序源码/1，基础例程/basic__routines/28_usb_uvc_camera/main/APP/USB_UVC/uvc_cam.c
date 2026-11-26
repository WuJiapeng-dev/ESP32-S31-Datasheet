/**
 ******************************************************************************
 * @file        uvc_cam.c
 * @version     V1.0
 * @brief       DVP摄像头UVC(USB OTG)输出
 * @details     1. OV5640 DVP采集YUV422/UYVY(800x600@10fps)
 *              2. 硬件JPEG编码器压缩为MJPEG
 *              3. usb_device_uvc把MJPEG帧通过USB OTG发送到PC
 ******************************************************************************
 * @attention   Waiken-Smart 慧勤智远
 *
 * 实验平台:     慧勤智远 ESP32-S31 开发板
 ******************************************************************************
 */

#include <string.h>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/errno.h>

#include "esp_log.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "esp_video_device.h"
#include "usb_device_uvc.h"

#include "app_video.h"
#include "uvc_cam.h"

static const char *uvc_cam_tag = "uvc_cam";

#define UVC_CAM_VIDEO_PORT          2                   /* DVP设备节点 /dev/video2 */
#define UVC_CAM_BUF_NUM             2                   /* 相机帧缓冲数量 */
#define UVC_CAM_JPEG_QUALITY        80                  /* 质量越高帧越大, 太高USB带宽吃紧 */

typedef struct
{
    int cam_fd;                                         /* DVP摄像头文件描述符 */
    int jpeg_fd;                                        /* 硬件JPEG编码器文件描述符 */
    void *cam_buf[UVC_CAM_BUF_NUM];                     /* 相机帧缓冲(mmap) */
    uint8_t *jpeg_buf;                                  /* JPEG编码输出缓冲(mmap) */
    uint32_t width;                                     /* 图像宽度 */
    uint32_t height;                                    /* 图像高度 */
    bool streaming;                                     /* 视频流是否已启动 */
    bool buffers_queued;                                /* 缓冲是否已入队 */
    uvc_fb_t fb;                                        /* 上报给UVC组件的帧信息 */
} uvc_cam_ctx_t;

static uvc_cam_ctx_t s_uvc_cam;

/**
 * @brief       把相机和JPEG编码器的缓冲重新入队
 * @note        停止回调里关流会把缓冲全部出队, 再次启动前要重新入队
 * @param       ctx: UVC摄像头上下文
 * @retval      ESP_OK:成功; ESP_FAIL:失败
 */
static esp_err_t uvc_cam_queue_buffers(uvc_cam_ctx_t *ctx)
{
    struct v4l2_buffer buf;

    for (int i = 0; i < UVC_CAM_BUF_NUM; i++)
    {
        memset(&buf, 0, sizeof(buf));
        buf.type   = V4L2_BUF_TYPE_VIDEO_CAPTURE;
        buf.memory = V4L2_MEMORY_MMAP;
        buf.index  = i;

        if (ioctl(ctx->cam_fd, VIDIOC_QBUF, &buf) != 0)
        {
            ESP_LOGE(uvc_cam_tag, "queue camera buffer %d failed", i);
            return ESP_FAIL;
        }
    }

    memset(&buf, 0, sizeof(buf));
    buf.type   = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    buf.memory = V4L2_MEMORY_MMAP;
    buf.index  = 0;

    if (ioctl(ctx->jpeg_fd, VIDIOC_QBUF, &buf) != 0)
    {
        ESP_LOGE(uvc_cam_tag, "queue jpeg buffer failed");
        return ESP_FAIL;
    }

    return ESP_OK;
}

/**
 * @brief       打开硬件JPEG编码器并配置M2M通道
 * @param       ctx: UVC摄像头上下文(已填好width/height)
 * @retval      ESP_OK:成功; ESP_FAIL:失败
 */
static esp_err_t uvc_cam_jpeg_open(uvc_cam_ctx_t *ctx)
{
    struct v4l2_format format;
    struct v4l2_requestbuffers req;
    struct v4l2_buffer buf;
    struct v4l2_ext_controls controls;
    struct v4l2_ext_control control[1];
    int fd;

    fd = open(ESP_VIDEO_JPEG_DEVICE_NAME, O_RDONLY);                        
    if (fd < 0)
    {
        ESP_LOGE(uvc_cam_tag, "open %s failed", ESP_VIDEO_JPEG_DEVICE_NAME);
        return ESP_FAIL;
    }
    ctx->jpeg_fd = fd;

    controls.ctrl_class = V4L2_CID_JPEG_CLASS;                              /* 质量越高帧越大, 太高USB带宽吃紧 */
    controls.count      = 1;
    controls.controls   = control;
    control[0].id       = V4L2_CID_JPEG_COMPRESSION_QUALITY;
    control[0].value    = UVC_CAM_JPEG_QUALITY;
    if (ioctl(fd, VIDIOC_S_EXT_CTRLS, &controls) != 0)
    {
        ESP_LOGW(uvc_cam_tag, "set jpeg quality failed");
    }

    memset(&format, 0, sizeof(format));                                     /* 输入用UYVY, 和传感器原生输出对齐, 不做颜色转换 */
    format.type              = V4L2_BUF_TYPE_VIDEO_OUTPUT;
    format.fmt.pix.width     = ctx->width;
    format.fmt.pix.height    = ctx->height;
    format.fmt.pix.pixelformat = V4L2_PIX_FMT_UYVY;
    if (ioctl(fd, VIDIOC_S_FMT, &format) != 0)
    {
        ESP_LOGE(uvc_cam_tag, "set jpeg output fmt failed");
        goto errout;
    }

    memset(&req, 0, sizeof(req));                                           /* 编码器输入用用户指针模式: 直接引用相机缓冲 */
    req.count  = 1;
    req.type   = V4L2_BUF_TYPE_VIDEO_OUTPUT;
    req.memory = V4L2_MEMORY_USERPTR;
    if (ioctl(fd, VIDIOC_REQBUFS, &req) != 0)
    {
        ESP_LOGE(uvc_cam_tag, "req jpeg output bufs failed");
        goto errout;
    }

    memset(&format, 0, sizeof(format));                                     /* 输出JPEG, UVC侧直接按MJPEG上报给PC */
    format.type              = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    format.fmt.pix.width     = ctx->width;
    format.fmt.pix.height    = ctx->height;
    format.fmt.pix.pixelformat = V4L2_PIX_FMT_JPEG;
    if (ioctl(fd, VIDIOC_S_FMT, &format) != 0)
    {
        ESP_LOGE(uvc_cam_tag, "set jpeg capture fmt failed");
        goto errout;
    }

    memset(&req, 0, sizeof(req));
    req.count  = 1;
    req.type   = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    req.memory = V4L2_MEMORY_MMAP;
    if (ioctl(fd, VIDIOC_REQBUFS, &req) != 0)
    {
        ESP_LOGE(uvc_cam_tag, "req jpeg capture bufs failed");
        goto errout;
    }

    memset(&buf, 0, sizeof(buf));
    buf.type   = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    buf.memory = V4L2_MEMORY_MMAP;
    buf.index  = 0;
    if (ioctl(fd, VIDIOC_QUERYBUF, &buf) != 0)
    {
        ESP_LOGE(uvc_cam_tag, "query jpeg buffer failed");
        goto errout;
    }

    ctx->jpeg_buf = mmap(NULL, buf.length, PROT_READ | PROT_WRITE, MAP_SHARED, fd, buf.m.offset);
    if (ctx->jpeg_buf == MAP_FAILED)
    {
        ctx->jpeg_buf = NULL;
        ESP_LOGE(uvc_cam_tag, "mmap jpeg buffer failed");
        goto errout;
    }

    if (ioctl(fd, VIDIOC_QBUF, &buf) != 0)                                  /* 先入队, 否则开流后编码器没空缓冲可写 */
    {
        ESP_LOGE(uvc_cam_tag, "queue jpeg buffer failed");
        goto errout;
    }

    return ESP_OK;

errout:
    close(fd);
    ctx->jpeg_fd = -1;
    return ESP_FAIL;
}

/**
 * @brief       UVC主机打开/设置视频流时调用
 * @param       format: UVC格式(MJPEG)
 * @param       width:  主机请求宽度
 * @param       height: 主机请求高度
 * @param       rate:   主机请求帧率
 * @param       cb_ctx: 上下文
 * @retval      ESP_OK:成功; ESP_ERR_NOT_SUPPORTED:格式或分辨率不支持
 */
static esp_err_t uvc_cam_start_cb(uvc_format_t format, int width, int height, int rate, void *cb_ctx)
{
    uvc_cam_ctx_t *ctx = (uvc_cam_ctx_t *)cb_ctx;
    int type;

    if (format != UVC_FORMAT_JPEG || width != ctx->width || height != ctx->height)
    {
        ESP_LOGE(uvc_cam_tag, "unsupported uvc format %d %dx%d", format, width, height);
        return ESP_ERR_NOT_SUPPORTED;
    }

    if (!ctx->buffers_queued)
    {
        if (uvc_cam_queue_buffers(ctx) != ESP_OK)
        {
            return ESP_FAIL;
        }
        ctx->buffers_queued = true;
    }
    ctx->streaming = true;                                                  /* 先置位, 后面哪一步失败都能交给停止回调收尾 */

    type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    if (ioctl(ctx->jpeg_fd, VIDIOC_STREAMON, &type) != 0)
    {
        ESP_LOGE(uvc_cam_tag, "start jpeg capture stream failed");
        return ESP_FAIL;
    }

    type = V4L2_BUF_TYPE_VIDEO_OUTPUT;
    if (ioctl(ctx->jpeg_fd, VIDIOC_STREAMON, &type) != 0)
    {
        ESP_LOGE(uvc_cam_tag, "start jpeg output stream failed");
        return ESP_FAIL;
    }

    if (camera_stream_start(ctx->cam_fd) != ESP_OK)                         /* 相机最后开, 编码器和缓冲都就绪, 首帧不丢 */
    {
        ESP_LOGE(uvc_cam_tag, "start camera stream failed");
        return ESP_FAIL;
    }

    ESP_LOGI(uvc_cam_tag, "uvc stream start: %dx%d@%dfps", width, height, rate);
    return ESP_OK;
}

/**
 * @brief       UVC主机停止视频流时调用
 * @param       cb_ctx: 上下文
 * @retval      无
 */
static void uvc_cam_stop_cb(void *cb_ctx)
{
    uvc_cam_ctx_t *ctx = (uvc_cam_ctx_t *)cb_ctx;
    int type;

    if (!ctx->streaming)
    {
        return;                                                             /* 首次提交前组件也会先调一次停止回调 */
    }

    type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    ioctl(ctx->cam_fd, VIDIOC_STREAMOFF, &type);                            /* 先停相机, 免得还有新帧往编码器里灌 */

    type = V4L2_BUF_TYPE_VIDEO_OUTPUT;
    ioctl(ctx->jpeg_fd, VIDIOC_STREAMOFF, &type);
    type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    ioctl(ctx->jpeg_fd, VIDIOC_STREAMOFF, &type);

    ctx->streaming      = false;
    ctx->buffers_queued = false;                                            /* 关流后缓冲已出队 */
}

/**
 * @brief       UVC取一帧MJPEG数据
 * @param       cb_ctx: 上下文
 * @retval      帧信息; NULL:取帧失败
 */
static uvc_fb_t *uvc_cam_fb_get_cb(void *cb_ctx)
{
    uvc_cam_ctx_t *ctx = (uvc_cam_ctx_t *)cb_ctx;
    struct v4l2_buffer cam_buf;
    struct v4l2_buffer out_buf;
    struct v4l2_buffer jpeg_buf;
    int64_t us;

    memset(&cam_buf, 0, sizeof(cam_buf));
    cam_buf.type   = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    cam_buf.memory = V4L2_MEMORY_MMAP;
    if (ioctl(ctx->cam_fd, VIDIOC_DQBUF, &cam_buf) != 0)
    {
        ESP_LOGE(uvc_cam_tag, "dequeue camera frame failed");
        return NULL;
    }

    memset(&out_buf, 0, sizeof(out_buf));                                   /* 相机缓冲直接喂给编码器, 省一次拷贝 */
    out_buf.index         = 0;
    out_buf.type          = V4L2_BUF_TYPE_VIDEO_OUTPUT;
    out_buf.memory        = V4L2_MEMORY_USERPTR;
    out_buf.m.userptr     = (unsigned long)ctx->cam_buf[cam_buf.index];
    out_buf.length        = cam_buf.bytesused;
    if (ioctl(ctx->jpeg_fd, VIDIOC_QBUF, &out_buf) != 0)
    {
        ESP_LOGE(uvc_cam_tag, "queue jpeg input failed");
        ioctl(ctx->cam_fd, VIDIOC_QBUF, &cam_buf);
        return NULL;
    }

    memset(&jpeg_buf, 0, sizeof(jpeg_buf));
    jpeg_buf.type   = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    jpeg_buf.memory = V4L2_MEMORY_MMAP;
    if (ioctl(ctx->jpeg_fd, VIDIOC_DQBUF, &jpeg_buf) != 0)
    {
        ESP_LOGE(uvc_cam_tag, "dequeue jpeg frame failed");
        ioctl(ctx->cam_fd, VIDIOC_QBUF, &cam_buf);
        return NULL;
    }

    ioctl(ctx->cam_fd, VIDIOC_QBUF, &cam_buf);                              /* 编码完才还, 早还会被下一帧覆盖 */
    ioctl(ctx->jpeg_fd, VIDIOC_DQBUF, &out_buf);                            /* 输入缓冲也要还, 否则下次没空位可提交 */

    ctx->fb.buf      = ctx->jpeg_buf;
    ctx->fb.len      = jpeg_buf.bytesused;
    ctx->fb.width    = ctx->width;
    ctx->fb.height   = ctx->height;
    ctx->fb.format   = UVC_FORMAT_JPEG;

    us = esp_timer_get_time();
    ctx->fb.timestamp.tv_sec  = us / 1000000UL;
    ctx->fb.timestamp.tv_usec = us % 1000000UL;

    return &ctx->fb;
}

/**
 * @brief       UVC帧使用完毕后调用
 * @param       fb:   帧信息
 * @param       cb_ctx: 上下文
 * @retval      无
 */
static void uvc_cam_fb_return_cb(uvc_fb_t *fb, void *cb_ctx)
{
    uvc_cam_ctx_t *ctx = (uvc_cam_ctx_t *)cb_ctx;
    struct v4l2_buffer buf;

    memset(&buf, 0, sizeof(buf));
    buf.index  = 0;
    buf.type   = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    buf.memory = V4L2_MEMORY_MMAP;
    if (ioctl(ctx->jpeg_fd, VIDIOC_QBUF, &buf) != 0)
    {
        ESP_LOGE(uvc_cam_tag, "requeue jpeg buffer failed");
    }
}

/**
 * @brief       UVC摄像头初始化
 * @param       无
 * @retval      ESP_OK:成功; ESP_FAIL:失败
 */
esp_err_t uvc_cam_init(void)
{
    esp_err_t ret;
    uvc_cam_ctx_t *ctx = &s_uvc_cam;
    struct v4l2_format format;
    uvc_device_config_t uvc_config;
    uint8_t *uvc_buffer;
    uint32_t uvc_buffer_size;

    memset(ctx, 0, sizeof(*ctx));
    ctx->cam_fd  = -1;
    ctx->jpeg_fd = -1;

    ret = app_video_main(NULL);                                             /* 初始化DVP摄像头, 内部自建SCCB I2C */
    if (ret != ESP_OK)
    {
        ESP_LOGE(uvc_cam_tag, "video main init failed with error 0x%x", ret);
        return ESP_FAIL;
    }

    ctx->cam_fd = app_video_open(UVC_CAM_VIDEO_PORT);                       /* /dev/video2 */
    if (ctx->cam_fd < 0)
    {
        ESP_LOGE(uvc_cam_tag, "open video cam failed");
        return ESP_FAIL;
    }

    ret = app_video_init(ctx->cam_fd, APP_VIDEO_FMT_UYVY);                  /* UYVY和传感器原生输出一致, 链路不做颜色转换 */
    if (ret != ESP_OK)
    {
        ESP_LOGE(uvc_cam_tag, "video cam init failed with error 0x%x", ret);
        return ESP_FAIL;
    }

    memset(&format, 0, sizeof(format));
    format.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    if (ioctl(ctx->cam_fd, VIDIOC_G_FMT, &format) != 0)
    {
        ESP_LOGE(uvc_cam_tag, "get video fmt failed");
        return ESP_FAIL;
    }
    ctx->width  = format.fmt.pix.width;
    ctx->height = format.fmt.pix.height;

    ret = camera_set_bufs(ctx->cam_fd, UVC_CAM_BUF_NUM, NULL);              /* 相机帧缓冲(内存映射) */
    if (ret != ESP_OK)
    {
        ESP_LOGE(uvc_cam_tag, "set camera bufs failed");
        return ESP_FAIL;
    }

    ret = camera_get_bufs(UVC_CAM_BUF_NUM, ctx->cam_buf);
    if (ret != ESP_OK)
    {
        ESP_LOGE(uvc_cam_tag, "get camera bufs failed");
        return ESP_FAIL;
    }

    ret = uvc_cam_jpeg_open(ctx);                                           /* JPEG编码器走M2M: 输入相机帧, 输出JPEG */
    if (ret != ESP_OK)
    {
        return ESP_FAIL;
    }
    ctx->buffers_queued = true;                                             /* 相机和JPEG缓冲都已入队 */

    uvc_buffer_size = ctx->width * ctx->height * 2;                         /* JPEG最坏情况留足余量 */
    uvc_buffer = heap_caps_malloc(uvc_buffer_size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (uvc_buffer == NULL)
    {
        ESP_LOGE(uvc_cam_tag, "malloc uvc buffer failed");
        return ESP_FAIL;
    }

    memset(&uvc_config, 0, sizeof(uvc_config));
    uvc_config.uvc_buffer      = uvc_buffer;
    uvc_config.uvc_buffer_size = uvc_buffer_size;
    uvc_config.start_cb        = uvc_cam_start_cb;
    uvc_config.fb_get_cb       = uvc_cam_fb_get_cb;
    uvc_config.fb_return_cb    = uvc_cam_fb_return_cb;
    uvc_config.stop_cb         = uvc_cam_stop_cb;
    uvc_config.cb_ctx          = ctx;

    ret = uvc_device_config(0, &uvc_config);
    if (ret != ESP_OK)
    {
        ESP_LOGE(uvc_cam_tag, "uvc device config failed with error 0x%x", ret);
        return ESP_FAIL;
    }

    ret = uvc_device_init();                                                /* 交给USB协议栈枚举, PC端才会出现摄像头 */
    if (ret != ESP_OK)
    {
        ESP_LOGE(uvc_cam_tag, "uvc device init failed with error 0x%x", ret);
        return ESP_FAIL;
    }

    ESP_LOGI(uvc_cam_tag, "uvc camera ready: %dx%d MJPEG", (int)ctx->width, (int)ctx->height);
    return ESP_OK;
}
