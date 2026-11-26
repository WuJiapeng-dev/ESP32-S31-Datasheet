/**
 ******************************************************************************
 * @file        app_video.c
 * @version     V1.0
 * @brief       摄像头初始化 + V4L2 视频设备封装              
 ******************************************************************************
 * @attention   Waiken-Smart 慧勤智远
 *
 * 实验平台:     慧勤智远 ESP32-S31 开发板
 ******************************************************************************
 */

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include <string.h>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/param.h>
#include <sys/errno.h>
#include "esp_err.h"
#include "esp_log.h"
#include "linux/videodev2.h"
#include "esp_video_init.h"

#include "app_video.h"

static const char *TAG = "app_video";

#define MAX_BUFFER_COUNT                (3)
uint8_t *buffer[MAX_BUFFER_COUNT];
uint32_t buffer_size[MAX_BUFFER_COUNT];

/**
 * @brief       确认设备可用，并把输出格式切到 init_fmt
 * @param       fd:       视频设备文件描述符
 * @param       init_fmt: 目标像素格式；本工程用 UYVY，和传感器原生输出一致
 * @retval      ESP_OK:成功; ESP_FAIL:设置失败; ESP_ERR_INVALID_ARG:设备不支持该格式
 */
esp_err_t app_video_init(int fd, video_fmt_t init_fmt)
{
    esp_err_t ret = ESP_OK;
    int fmt_index = 0;
    struct v4l2_format init_format;
    struct v4l2_capability capability;
    const int type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
#if DVP_CAM_SENSOR_PIC_VFLIP || DVP_CAM_SENSOR_PIC_HFLIP
    struct v4l2_ext_controls controls;
    struct v4l2_ext_control control[1];
#endif
    if (ioctl(fd, VIDIOC_QUERYCAP, &capability)) {  /* 先探测设备节点是否可用, 失败则后续控制都没有意义 */
        ESP_LOGE(TAG, "failed to get capability");
        ret = ESP_FAIL;
        goto exit_0;
    }

    memset(&init_format, 0, sizeof(struct v4l2_format));
    init_format.type = type;
    if (ioctl(fd, VIDIOC_G_FMT, &init_format) != 0) {   /* 取驱动当前分辨率, 后面只替换像素格式, 避免与驱动默认尺寸冲突 */
        ESP_LOGE(TAG, "failed to get format");
        ret = ESP_FAIL;
        goto exit_0;
    }

    while (1) {                                         /* 先确认设备真支持该格式再设置, 免得直接设置时报错 */
        struct v4l2_fmtdesc fmtdesc = {
            .index = fmt_index++,
            .type = type,
        };

        if (ioctl(fd, VIDIOC_ENUM_FMT, &fmtdesc) != 0) {    /* 枚举到头仍未命中, 说明设备不支持该格式 */
            ESP_LOGW(TAG, "enum all fmt");
            ret = ESP_ERR_INVALID_ARG;
            goto exit_0;
        }

        if (fmtdesc.pixelformat != init_fmt) {              /* 非目标格式直接跳过 */
            continue;
        }

        struct v4l2_format format = {
            .type = type,
            .fmt.pix.width = init_format.fmt.pix.width,
            .fmt.pix.height = init_format.fmt.pix.height,
            .fmt.pix.pixelformat = fmtdesc.pixelformat,
        };

        if (ioctl(fd, VIDIOC_S_FMT, &format) != 0) {
            if (errno == ESRCH) {                       /* esp_video 把"格式不支持"映射成 ESRCH，换个格式接着试 */
                continue;
            } else {
                ESP_LOGE(TAG, "failed to set format");
                ret = ESP_FAIL;
                goto exit_0;
            }
        }
#if DVP_CAM_SENSOR_PIC_VFLIP
        controls.ctrl_class = V4L2_CTRL_CLASS_USER;
        controls.count      = 1;
        controls.controls   = control;
        control[0].id       = V4L2_CID_VFLIP;
        control[0].value    = 1;
        if (ioctl(fd, VIDIOC_S_EXT_CTRLS, &controls) != 0) {    /* 翻转由传感器寄存器实现, 驱动不支持时只告警, 不中断初始化 */
            ESP_LOGW(TAG, "failed to mirror the frame vertically and skip this step");
        }
#endif

#if DVP_CAM_SENSOR_PIC_HFLIP
        controls.ctrl_class = V4L2_CTRL_CLASS_USER;
        controls.count      = 1;
        controls.controls   = control;
        control[0].id       = V4L2_CID_HFLIP;
        control[0].value    = 1;
        if (ioctl(fd, VIDIOC_S_EXT_CTRLS, &controls) != 0) {
            ESP_LOGW(TAG, "failed to mirror the frame horizontally and skip this step");
        }
#endif

        break;
    }

    return ret;
exit_0:
    close(fd);
    return ret;
}

/**
 * @brief       初始化DVP摄像头(注册设备节点)
 * @param       i2c_bus_handle: 外部已创建的I2C总线句柄; NULL表示由esp_video内部自建SCCB总线
 * @retval      ESP_OK:成功; 其它:失败
 */
esp_err_t app_video_main(i2c_master_bus_handle_t i2c_bus_handle)
{
    esp_err_t ret = ESP_OK;

    esp_video_init_dvp_config_t dvp_config[] = {
        {
            .sccb_config = {
                .init_sccb = true,                          /* 默认由驱动建总线, 只有传入了外部句柄时才改为复用 */
                .i2c_config = {
                    .port    = DVP_SCCB_I2C_PORT,
                    .scl_pin = DVP_SCCB_I2C_SCL_PIN,
                    .sda_pin = DVP_SCCB_I2C_SDA_PIN,
                },
                .freq = DVP_SCCB_I2C_FREQ,
            },
            .reset_pin = DVP_CAM_SENSOR_RESET_PIN,
            .pwdn_pin  = DVP_CAM_SENSOR_PWDN_PIN,
            .dvp_pin   = {
                .data_width = CAM_CTLR_DATA_WIDTH_8,
                .data_io = {
                    DVP_D0_PIN,                      /* D0  -> GPIO46 */
                    DVP_D1_PIN,                      /* D1  -> GPIO47 */
                    DVP_D2_PIN,                      /* D2  -> GPIO48 */
                    DVP_D3_PIN,                      /* D3  -> GPIO49 */
                    DVP_D4_PIN,                      /* D4  -> GPIO50 */
                    DVP_D5_PIN,                      /* D5  -> GPIO51 */
                    DVP_D6_PIN,                      /* D6  -> GPIO52 */
                    DVP_D7_PIN,                      /* D7  -> GPIO53 */
                },
                .vsync_io  = DVP_VSYNC_PIN,          /* VSYNC -> GPIO56 */
                .de_io     = DVP_DE_PIN,             /* DE/HREF -> GPIO57 */
                .pclk_io   = DVP_PCLK_PIN,           /* PCLK  -> GPIO54 */
                .xclk_io   = DVP_XCLK_PIN,           /* -1 表示不用该引脚, 模组自带晶振不输出 */
            },
            .xclk_freq = DVP_XCLK_FREQ,
        },
    };

    if (i2c_bus_handle != NULL)
    {
        /* 复用外部总线时必须把init_sccb置false, 否则驱动会重复创建同端口总线而失败 */
        dvp_config[0].sccb_config.init_sccb = false;
        dvp_config[0].sccb_config.i2c_handle = i2c_bus_handle;
    }

    esp_video_init_config_t cam_config = {
        .dvp      = dvp_config,
    };

    ret = esp_video_init(&cam_config);                      /* 传感器探测和设备节点注册都在里面, 外面不用再管 */
    return ret;
}

/**
 * @brief       按端口号拼出设备节点路径并打开
 * @param       port: 视频设备端口号
 * @retval      >=0:文件描述符; -1:失败
 */
static int video_open(int port)
{
    int ret;
    char name[16];
    int fd = -1;

    ret = snprintf(name, sizeof(name), "/dev/video%d", port);   /* "/dev/video" 只占10字节, 16字节留足余量 */
    if (ret <= 0) {
        return ESP_FAIL;
    }

    fd = open(name, O_RDONLY);                              /* 图像数据走mmap, 设备节点本身只读打开即可 */
    if (fd < 0) {
        ESP_LOGE(TAG, "Open video %s fail", name);
        return -1;
    }

    return fd;
}

/**
 * @brief       打开视频设备
 * @param       port: 视频设备端口号
 * @retval      >=0:文件描述符; -1:失败
 */
int app_video_open(int port)
{
    int fd = video_open(port);
    if (fd < 0) {                                           /* video_open已打印具体节点名, 这里补一句便于上层定位 */
        ESP_LOGE(TAG, "Open video fail");
    }
    return fd;
}

/**
 * @brief       启动视频流
 * @param       video_fd: 视频设备文件描述符
 * @retval      ESP_OK:成功; ESP_FAIL:失败
 */
esp_err_t camera_stream_start(int video_fd)
{
    int type = V4L2_BUF_TYPE_VIDEO_CAPTURE;                 /* 缓冲类型必须和申请缓冲、设置格式时用的一致 */
    if (ioctl(video_fd, VIDIOC_STREAMON, &type)) {
        ESP_LOGE(TAG, "failed to start stream");
        return ESP_FAIL;
    }

    return ESP_OK;
}

/**
 * @brief       停止视频流
 * @param       video_fd: 视频设备文件描述符
 * @retval      ESP_OK:成功; ESP_FAIL:失败
 */
esp_err_t camera_stream_stop(int video_fd)
{
    int type = V4L2_BUF_TYPE_VIDEO_CAPTURE;                 /* 和启动视频流时保持同一缓冲类型 */
    if (ioctl(video_fd, VIDIOC_STREAMOFF, &type)) {
        ESP_LOGE(TAG, "failed to stop stream");
        return ESP_FAIL;
    }

    return ESP_OK;
}

/**
 * @brief       申请帧缓冲并全部入队
 * @param       video_fd: 视频设备文件描述符
 * @param       fb_num:   缓冲数量，不能超过 MAX_BUFFER_COUNT
 * @param       fb:       外部缓冲数组; 传NULL让驱动分配，否则用调用者的内存
 * @retval      ESP_OK:成功; ESP_FAIL:失败
 * @note        失败时会顺带 close(video_fd)，调用者别再重复关闭
 */
esp_err_t camera_set_bufs(int video_fd, int fb_num, void **fb)
{
    if (fb_num > MAX_BUFFER_COUNT) {                        /* buffer/buffer_size是静态数组, 超出会越界 */
        ESP_LOGE(TAG, "buffer num is too large");
        return ESP_FAIL;
    }

    struct v4l2_requestbuffers req;
    int type = V4L2_BUF_TYPE_VIDEO_CAPTURE;

    memset(&req, 0, sizeof(req));
    req.count = fb_num;
    req.type = type;

    req.memory = fb ? V4L2_MEMORY_USERPTR : V4L2_MEMORY_MMAP;   /* 传了外部缓冲就用用户指针模式, 否则由驱动分配 */

    if (ioctl(video_fd, VIDIOC_REQBUFS, &req) != 0) {
        ESP_LOGE(TAG, "req bufs failed");
        goto errout_req_bufs;
    }

    for (int i = 0; i < fb_num; i++) {
        struct v4l2_buffer buf;
        memset(&buf, 0, sizeof(buf));
        buf.type = type;
        buf.memory = req.memory;
        buf.index = i;

        if (ioctl(video_fd, VIDIOC_QUERYBUF, &buf) != 0) {  /* 取驱动算好的长度; 内存映射还要靠偏移量 */
            ESP_LOGE(TAG, "query buf failed");
            goto errout_req_bufs;
        }

        if (req.memory == V4L2_MEMORY_MMAP) {
            buffer[i] = mmap(NULL, buf.length, PROT_READ | PROT_WRITE, MAP_SHARED, video_fd, buf.m.offset);
            if (buffer[i] == MAP_FAILED) {      /* mmap失败返回MAP_FAILED((void*)-1), 不是NULL */
                ESP_LOGE(TAG, "mmap failed");
                goto errout_req_bufs;
            }
            buffer_size[i] = buf.length;
        } else {
            if (!fb[i]) {
                ESP_LOGE(TAG, "frame buffer is NULL");
                goto errout_req_bufs;
            }
            buf.m.userptr = (unsigned long)fb[i];
            buffer[i] = fb[i];
            buffer_size[i] = buf.length;
        }

        if (ioctl(video_fd, VIDIOC_QBUF, &buf) != 0) {      /* 全部入队, 否则启动视频流后驱动没有空缓冲可填 */
            ESP_LOGE(TAG, "queue frame buffer failed");
            goto errout_req_bufs;
        }
    }

    return ESP_OK;

errout_req_bufs:
    close(video_fd);
    return ESP_FAIL;
}

/**
 * @brief       获取帧缓冲地址
 * @param       fb_num: 缓冲数量
 * @param       fb:     输出缓冲地址数组
 * @retval      ESP_OK:成功; ESP_FAIL:失败
 */
esp_err_t camera_get_bufs(int fb_num, void **fb)
{
    if(fb_num > MAX_BUFFER_COUNT) {
        ESP_LOGE(TAG, "buffer num is too large");
        return ESP_FAIL;
    }

    for(int i = 0; i < fb_num; i++) {
        if(buffer[i] != NULL) {                             /* MMAP是驱动映射的地址, USERPTR是调用者自己的缓冲, 统一从这取 */
            fb[i] = buffer[i];
        } else {
            ESP_LOGE(TAG, "frame buffer is NULL");
            return ESP_FAIL;
        }
    }

    return ESP_OK;
}

/**
 * @brief       获取指定缓冲的字节大小
 * @param       fb_count: 缓冲序号(从1开始，对应数组下标 fb_count-1)
 * @retval      缓冲大小; 0:参数非法
 */
uint32_t camera_get_buf_size(int fb_count)
{
    if(fb_count <= 0 || fb_count > MAX_BUFFER_COUNT) {
        ESP_LOGE(TAG, "buffer num is invalid");
        return 0;
    }

    /* 传进来的是序号不是数量, 减1才是数组下标 */
    return buffer_size[fb_count - 1];
}
