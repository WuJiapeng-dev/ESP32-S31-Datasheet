/**
 ******************************************************************************
 * @file        app_video.c
 * @version     V1.0
 * @brief       基于V4L2接口的摄像头视频采集应用代码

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
#include "esp_timer.h"
#include "linux/videodev2.h"
#include "esp_video_init.h"

#include "app_video.h"

static const char *TAG = "app_video";

#define MAX_BUFFER_COUNT                (3)                    /* 最大帧缓冲数量 */
uint8_t *buffer[MAX_BUFFER_COUNT];                             /* 帧缓冲区指针数组 */
uint32_t buffer_size[MAX_BUFFER_COUNT];                        /* 各帧缓冲区大小(字节) */

/**
 * @brief       初始化视频设备并设置捕获的视频格式
 * @param       fd: 摄像头设备文件描述符
 * @param       init_fmt: 要设置的视频像素格式
 * @retval      ESP_OK:成功; ESP_FAIL/ESP_ERR_INVALID_ARG:失败
 */
esp_err_t app_video_init(int fd, video_fmt_t init_fmt)
{
    esp_err_t ret = ESP_OK;
    int fmt_index = 0;                                          /* 格式枚举索引 */
    struct v4l2_format init_format;                             /* 设备当前的数据流格式 */
    struct v4l2_capability capability;                          /* 设备能力信息 */
    const int type = V4L2_BUF_TYPE_VIDEO_CAPTURE;               /* 缓冲类型:视频捕获 */
#if DVP_CAM_SENSOR_PIC_VFLIP || DVP_CAM_SENSOR_PIC_HFLIP
    struct v4l2_ext_controls controls;                          /* 扩展控制项集合(用于翻转) */
    struct v4l2_ext_control control[1];                         /* 单个扩展控制项 */
#endif
    if (ioctl(fd, VIDIOC_QUERYCAP, &capability)) {              /* 查询设备能力 */
        ESP_LOGE(TAG, "failed to get capability");
        ret = ESP_FAIL;
        goto exit_0;
    }

    memset(&init_format, 0, sizeof(struct v4l2_format));
    init_format.type = type;
    if (ioctl(fd, VIDIOC_G_FMT, &init_format) != 0) {          /* 获取设备默认的格式(含分辨率) */
        ESP_LOGE(TAG, "failed to get format");
        ret = ESP_FAIL;
        goto exit_0;
    }

    while (1) {                                                /* 遍历设备支持的所有像素格式 */
        struct v4l2_fmtdesc fmtdesc = {
            .index = fmt_index++,                              /* 依次递增枚举 */
            .type = type,
        };

        if (ioctl(fd, VIDIOC_ENUM_FMT, &fmtdesc) != 0) {       /* 枚举格式,失败说明已遍历完 */
            ESP_LOGW(TAG, "enum all fmt");
            ret = ESP_ERR_INVALID_ARG;
            goto exit_0;
        }

        if (fmtdesc.pixelformat != init_fmt) {                 /* 非目标格式则跳过 */
            continue;
        }

        struct v4l2_format format = {                          /* 沿用默认分辨率,仅指定目标像素格式 */
            .type = type,
            .fmt.pix.width = init_format.fmt.pix.width,
            .fmt.pix.height = init_format.fmt.pix.height,
            .fmt.pix.pixelformat = fmtdesc.pixelformat,
        };

        if (ioctl(fd, VIDIOC_S_FMT, &format) != 0) {           /* 下发格式设置 */
            if (errno == ESRCH) {
                continue;                                      /* 该格式暂不可用,继续枚举 */
            } else {
                ESP_LOGE(TAG, "failed to set format");
                ret = ESP_FAIL;
                goto exit_0;
            }
        }
#if DVP_CAM_SENSOR_PIC_VFLIP
        controls.ctrl_class = V4L2_CTRL_CLASS_USER;                           /* 控制类:垂直翻转 */
        controls.count      = 1;
        controls.controls   = control;
        control[0].id       = V4L2_CID_VFLIP;                                 /* 垂直翻转控制项 */
        control[0].value    = 1;                                              /* 使能垂直翻转 */
        if (ioctl(fd, VIDIOC_S_EXT_CTRLS, &controls) != 0) {                  /* 下发翻转设置,失败则跳过 */
            ESP_LOGW(TAG, "failed to mirror the frame vertically and skip this step");
        }
#endif

#if DVP_CAM_SENSOR_PIC_HFLIP
        controls.ctrl_class = V4L2_CTRL_CLASS_USER;                             /* 控制类:水平翻转 */
        controls.count      = 1;
        controls.controls   = control;
        control[0].id       = V4L2_CID_HFLIP;                                   /* 水平翻转控制项 */
        control[0].value    = 1;                                                /* 使能水平翻转 */
        if (ioctl(fd, VIDIOC_S_EXT_CTRLS, &controls) != 0) {                    /* 下发翻转设置,失败则跳过 */
            ESP_LOGW(TAG, "failed to mirror the frame horizontally and skip this step");
        }
#endif

        ESP_LOGI(TAG, "Capture %s format", (char *)fmtdesc.description);
        break;                                                              /* 目标格式设置完成,退出枚举循环 */
    }

    return ret;
exit_0:
    close(fd);                                                               /* 出错时关闭设备 */
    return ret;
}

/**
 * @brief       摄像头硬件初始化(DVP接口)
 * @note        通过I2C(SCCB)控制摄像头传感器,通过DVP并行总线接收图像数据
 * @param       i2c_bus_handle: 已初始化的I2C总线句柄;传NULL则由本函数内部新建SCCB总线
 * @retval      ESP_OK:成功; 其他:失败
 */
esp_err_t app_video_main(i2c_master_bus_handle_t i2c_bus_handle)
{
    esp_err_t ret = ESP_OK;

    esp_video_init_dvp_config_t dvp_config[] = {                             /* DVP摄像头配置 */
        {
            .sccb_config = {                                                 /* SCCB(I2C)总线配置,用于控制传感器寄存器 */
                .init_sccb = true,                                           /* 由组件内部初始化SCCB总线 */
                .i2c_config = {
                    .port      = DVP_SCCB_I2C_PORT,                          /* I2C端口号 */
                    .scl_pin   = DVP_SCCB_I2C_SCL_PIN,                       /* SCL引脚 */
                    .sda_pin   = DVP_SCCB_I2C_SDA_PIN,                       /* SDA引脚 */
                },
                .freq      = DVP_SCCB_I2C_FREQ,                              /* I2C时钟频率 */
            },
            .reset_pin = DVP_CAM_SENSOR_RESET_PIN,                           /* 传感器复位引脚 */
            .pwdn_pin  = DVP_CAM_SENSOR_PWDN_PIN,                            /* 传感器掉电(power-down)引脚 */
            .dvp_pin   = {                                                   /* DVP并行总线引脚 */
                .data_width = CAM_CTLR_DATA_WIDTH_8,                         /* 8位数据宽度 */
                .data_io = {
                    DVP_D0_PIN,                                              /* D0  -> GPIO46 */
                    DVP_D1_PIN,                                              /* D1  -> GPIO47 */
                    DVP_D2_PIN,                                              /* D2  -> GPIO48 */
                    DVP_D3_PIN,                                              /* D3  -> GPIO49 */
                    DVP_D4_PIN,                                              /* D4  -> GPIO50 */
                    DVP_D5_PIN,                                              /* D5  -> GPIO51 */
                    DVP_D6_PIN,                                              /* D6  -> GPIO52 */
                    DVP_D7_PIN,                                              /* D7  -> GPIO53 */
                },
                .vsync_io  = DVP_VSYNC_PIN,                                  /* VSYNC -> GPIO56 */
                .de_io     = DVP_DE_PIN,                                     /* HSYNC -> GPIO57 */
                .pclk_io   = DVP_PCLK_PIN,                                   /* PCLK  -> GPIO54 */
                .xclk_io   = DVP_XCLK_PIN,                                   /* -1 = GPIO_NUM_NC, 模组自带晶振不输出 */
            },
            .xclk_freq = DVP_XCLK_FREQ,
        },
    };

    if(i2c_bus_handle != NULL)                                               /* 若外部已提供I2C总线,则复用 */
    {
        dvp_config[0].sccb_config.init_sccb = false;                         /* 不再内部初始化,改用外部句柄 */
        dvp_config[0].sccb_config.i2c_handle = i2c_bus_handle;               /* 传入外部I2C总线句柄 */
    }

    esp_video_init_config_t cam_config = {                                   /* 视频框架初始化配置 */
        .dvp      = dvp_config,                                              /* 挂载DVP摄像头配置 */
    };

    ret = esp_video_init(&cam_config);                                       /* 初始化视频框架并自动探测/配置传感器 */
    return ret;
}

/**
 * @brief       打开指定端口的视频设备节点
 * @param       port: 设备端口号(对应 /dev/videoN)
 * @retval      成功:文件描述符; 失败:-1
 */
static int video_open(int port)
{
    int ret;
    char name[16];                                                           /* 设备节点路径缓存 */
    int fd = -1;

    ret = snprintf(name, sizeof(name), "/dev/video%d", port);                /* 拼接设备节点名,如 /dev/video2 */
    if (ret <= 0) {
        return ESP_FAIL;
    }

    fd = open(name, O_RDONLY);                                               /* 以只读方式打开设备 */
    if (fd < 0) {
        ESP_LOGE(TAG, "Open video %s fail", name);
        return -1;
    }

    return fd;
}

/**
 * @brief       打开摄像头视频设备
 * @param       port: 设备端口号
 * @retval      成功:文件描述符; 失败:-1
 */
int app_video_open(int port)
{
    int fd = video_open(port);
    if (fd < 0) {
        ESP_LOGE(TAG, "Open video fail");
    }
    return fd;
}

/**
 * @brief       开启视频流
 * @param       video_fd: 摄像头设备文件描述符
 * @retval      ESP_OK:成功; ESP_FAIL:失败
 */
esp_err_t camera_stream_start(int video_fd)
{
    ESP_LOGI(TAG, "Camera Start");

    int type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    if (ioctl(video_fd, VIDIOC_STREAMON, &type)) {             /* 通知设备开始采集 */
        ESP_LOGE(TAG, "failed to start stream");
        return ESP_FAIL;
    }

    return ESP_OK;
}

/**
 * @brief       停止视频流
 * @param       video_fd: 摄像头设备文件描述符
 * @retval      ESP_OK:成功; ESP_FAIL:失败
 */
esp_err_t camera_stream_stop(int video_fd)
{
    ESP_LOGI(TAG, "Camera Stop");

    int type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    if (ioctl(video_fd, VIDIOC_STREAMOFF, &type)) {            /* 通知设备停止采集 */
        ESP_LOGE(TAG, "failed to stop stream");
        return ESP_FAIL;
    }

    return ESP_OK;
}

/**
 * @brief       申请并初始化摄像头帧缓冲
 * @param       video_fd: 摄像头设备文件描述符
 * @param       fb_num: 要申请的帧缓冲数量(不超过MAX_BUFFER_COUNT)
 * @param       fb: 用户提供的缓冲区指针数组;传NULL则使用MMAP由驱动分配
 * @retval      ESP_OK:成功; ESP_FAIL:失败
 */
esp_err_t camera_set_bufs(int video_fd, int fb_num, void **fb)
{
    if (fb_num > MAX_BUFFER_COUNT) {                           /* 数量越界检查 */
        ESP_LOGE(TAG, "buffer num is too large");
        return ESP_FAIL;
    }

    struct v4l2_requestbuffers req;                            /* 缓冲申请请求 */
    int type = V4L2_BUF_TYPE_VIDEO_CAPTURE;

    memset(&req, 0, sizeof(req));
    req.count = fb_num;                                        /* 申请的缓冲数量 */
    req.type = type;

    req.memory = fb ? V4L2_MEMORY_USERPTR : V4L2_MEMORY_MMAP;  /* 有传入指针用USERPTR,否则用MMAP */

    if (ioctl(video_fd, VIDIOC_REQBUFS, &req) != 0) {          /* 向驱动申请缓冲 */
        ESP_LOGE(TAG, "req bufs failed");
        goto errout_req_bufs;
    }

    for (int i = 0; i < fb_num; i++) {                         /* 逐个初始化并入队每块缓冲 */
        struct v4l2_buffer buf;
        memset(&buf, 0, sizeof(buf));
        buf.type = type;
        buf.memory = req.memory;
        buf.index = i;                                         /* 缓冲索引 */

        if (ioctl(video_fd, VIDIOC_QUERYBUF, &buf) != 0) {     /* 查询该缓冲信息(偏移/长度) */
            ESP_LOGE(TAG, "query buf failed");
            goto errout_req_bufs;
        }

        if (req.memory == V4L2_MEMORY_MMAP) {                  /* MMAP方式:映射驱动分配的内存 */
            buffer[i] = mmap(NULL, buf.length, PROT_READ | PROT_WRITE, MAP_SHARED, video_fd, buf.m.offset);
            if (buffer[i] == MAP_FAILED) {                     /* mmap失败返回MAP_FAILED((void*)-1), 不是NULL */
                ESP_LOGE(TAG, "mmap failed");
                goto errout_req_bufs;
            }
            buffer_size[i] = buf.length;                       /* 记录缓冲大小 */
        } else {                                               /* USERPTR方式:使用用户提供的内存 */
            if (!fb[i]) {
                ESP_LOGE(TAG, "frame buffer is NULL");
                goto errout_req_bufs;
            }
            buf.m.userptr = (unsigned long)fb[i];              /* 绑定用户缓冲地址 */
            buffer[i] = fb[i];
            buffer_size[i] = buf.length;                       /* 记录缓冲大小 */
        }

        if (ioctl(video_fd, VIDIOC_QBUF, &buf) != 0) {         /* 将缓冲加入采集队列 */
            ESP_LOGE(TAG, "queue frame buffer failed");
            goto errout_req_bufs;
        }
    }

    return ESP_OK;

errout_req_bufs:
    close(video_fd);                                           /* 出错时关闭设备 */
    return ESP_FAIL;
}

/**
 * @brief       获取已申请的帧缓冲地址
 * @param       fb_num: 要获取的帧缓冲数量
 * @param       fb: 输出参数,用于接收各帧缓冲地址的指针数组
 * @retval      ESP_OK:成功; ESP_FAIL:失败
 */
esp_err_t camera_get_bufs(int fb_num, void **fb)
{
    if(fb_num > MAX_BUFFER_COUNT) {                            /* 数量越界检查 */
        ESP_LOGE(TAG, "buffer num is too large");
        return ESP_FAIL;
    }

    for(int i = 0; i < fb_num; i++) {                          /* 逐个拷贝缓冲地址给调用方 */
        if(buffer[i] != NULL) {
            fb[i] = buffer[i];
        } else {
            ESP_LOGE(TAG, "frame buffer is NULL");
            return ESP_FAIL;
        }
    }

    return ESP_OK;
}

/**
 * @brief       获取指定帧缓冲的大小
 * @param       fb_count: 帧缓冲索引(1~MAX_BUFFER_COUNT)
 * @retval      成功:缓冲大小(字节); 失败(索引越界):0
 */
uint32_t camera_get_buf_size(int fb_count)
{
    if(fb_count <= 0 || fb_count > MAX_BUFFER_COUNT) {         /* 索引越界检查 */
        ESP_LOGE(TAG, "buffer num is invalid");
        return 0;
    }

    return buffer_size[fb_count - 1];                          /* 返回记录的缓冲大小 */
}
