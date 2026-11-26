/**
 ******************************************************************************
 * @file        videoplay.c
 * @version     V1.0
 * @brief       视频播放器 应用代码
 ******************************************************************************
 * @attention   Waiken-Smart 慧勤智远
 *
 * 实验平台:     慧勤智远 ESP32-S31 开发板
 ******************************************************************************
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "videoplay.h"
#include "lcd.h"
#include "ff.h"
#include "esp_log.h"
#include "exfuns.h"
#include "myes8389.h"
#include "myi2s.h"
#include "text.h"
#include "key.h"
#include "avi.h"
#include "mjpeg.h"
#include "mytimer.h"


static const char *videoplay_tag = "video_play";
extern uint16_t g_frame;                       /* 播放帧率 */
extern volatile uint8_t g_frameup;             /* 视频播放时隙控制变量,当等于1的时候,可以更新下一帧视频 */

#define VIDEO_DIR_PATH      "0:/VIDEO"         /* SD卡视频目录 */

static uint32_t s_oldsec = 0xFFFFFFFF;         /* 上一次显示的播放时间(秒) */

static uint8_t *jpeg_rx_buf = NULL;            /* JPEG解码输出缓冲区 */
static uint32_t jpeg_alloc_size = 0;           /* JPEG解码输出缓冲区大小 */

/**
 * @brief       读取指定路径下有效视频文件的数量
 * @param       path: 指定路径
 * @retval      有效视频文件的数量
 */
static uint16_t video_get_tnum(char *path)
{
    FRESULT res;
    uint16_t rval = 0;
    FF_DIR tdir;                                                /* 临时目录 */
    FILINFO *tfileinfo;                                         /* 临时文件信息 */

    tfileinfo = (FILINFO *)malloc(sizeof(FILINFO));             /* 申请内存 */

    if (tfileinfo == NULL)
    {
        return 0;
    }

    res = f_opendir(&tdir, (const TCHAR *)path);                /* 打开目录 */

    if (res == FR_OK)
    {
        while (1)                                               /* 查询总的有效文件数 */
        {
            res = f_readdir(&tdir, tfileinfo);                  /* 读取目录下的一个文件 */

            if ((res != FR_OK) || (tfileinfo->fname[0] == 0))   /* 错误或到末尾,退出 */
            {
                break;
            }

            if ((exfuns_file_type(tfileinfo->fname) & 0xF0) == T_AVI)    /* 是视频文件 */
            {
                rval++;
            }
        }

        f_closedir(&tdir);
    }

    free(tfileinfo);        /* 释放内存 */

    return rval;
}

/**
 * @brief       显示视频文件名和索引
 * @param       name : 视频文件名
 * @param       index: 当前索引
 * @param       total: 总文件数
 * @retval      无
 */
static void video_bmsg_show(uint8_t *name, uint16_t index, uint16_t total)
{
    char buf[300];                                                                  /* 文件名最长255字节 */

    snprintf(buf, sizeof(buf), "文件名:%s", name);
    text_show_string(10, 10, lcddev.width - 10, 16, buf, 16, 0, RED);               /* 显示文件名 */
    snprintf(buf, sizeof(buf), "索引:%u/%u", (unsigned)index, (unsigned)total);
    text_show_string(10, 30, lcddev.width - 10, 16, buf, 16, 0, RED);               /* 显示索引 */
}

/**
 * @brief       显示当前视频文件的参数信息
 * @param       aviinfo: avi解析结构体
 * @retval      无
 */
static void video_info_show(AVI_INFO *aviinfo)
{
    char buf[100];      /* 申请100字节内存 */

    snprintf(buf, sizeof(buf), "声道数:%u,采样率:%uHz", (unsigned)aviinfo->Channels, (unsigned)aviinfo->SampleRate);
    text_show_string(10, 50, lcddev.width - 10, 16, buf, 16, 0, RED);

    if (aviinfo->SecPerFrame != 0)
    {
        snprintf(buf, sizeof(buf), "帧率:%u帧/秒", (unsigned)(1000000 / aviinfo->SecPerFrame));
        text_show_string(10, 70, lcddev.width - 10, 16, buf, 16, 0, RED);
    }
}

/**
 * @brief       显示当前播放时间
 * @param       favi   : 当前播放的视频文件
 * @param       aviinfo: avi解析结构体
 * @retval      无
 */
static void video_time_show(FIL *favi, AVI_INFO *aviinfo)
{
    char buf[100];
    uint32_t totsec = 0;        /* video文件总时间(秒) */
    uint32_t cursec;            /* 当前播放时间(秒) */

    totsec = (aviinfo->SecPerFrame / 1000) * aviinfo->TotalFrame;   /* 视频总长度(单位:ms) */
    totsec /= 1000;                                                 /* 换算为秒 */

    if ((favi->obj.objsize == 0) || (totsec == 0))
    {
        return;
    }

    cursec = (uint32_t)(((uint64_t)favi->fptr * totsec) / favi->obj.objsize);    /* 按文件读取进度估算当前时间 */

    if (s_oldsec != cursec)     /* 需要更新显示时间 */
    {
        s_oldsec = cursec;

        snprintf(buf, sizeof(buf), "  Play time:%02u:%02u:%02u/%02u:%02u:%02u",
                 (unsigned)(cursec / 3600), (unsigned)((cursec % 3600) / 60), (unsigned)(cursec % 60),
                 (unsigned)(totsec / 3600), (unsigned)((totsec % 3600) / 60), (unsigned)(totsec % 60));
        text_show_string(10, 90, lcddev.width - 10, 16, buf, 16, 0, RED);       /* 显示播放时间 */
    }
}

/**
 * @brief       簇号转换为扇区号
 */
static LBA_t video_clst2sect(FATFS *fs, DWORD clst)
{
    clst -= 2;

    if (clst >= fs->n_fatent - 2)
    {
        return 0;
    }

    return fs->database + (LBA_t)fs->csize * clst;
}

/**
 * @brief       改变目录当前的读取位置(用于按记录的偏移快速定位文件项)
 * @param       dp : 目录对象
 * @param       ofs: 目录项偏移(单位:字节)
 * @retval      FRESULT
 */
static FRESULT video_dir_seek(FF_DIR *dp, DWORD ofs)
{
    DWORD clst;
    FATFS *fs = dp->obj.fs;

    if (ofs >= (DWORD)((FF_FS_EXFAT && fs->fs_type == FS_EXFAT) ? 0x10000000 : 0x200000) || ofs % 32)
    {
        return FR_INT_ERR;
    }

    dp->dptr = ofs;
    clst = dp->obj.sclust;

    if (clst == 0 && fs->fs_type >= FS_FAT32)
    {
        clst = (DWORD)fs->dirbase;

        if (FF_FS_EXFAT)
        {
            dp->obj.stat = 0;
        }
    }

    if (clst == 0)
    {
        if (ofs / 32 >= fs->n_rootdir)
        {
            return FR_INT_ERR;
        }

        dp->sect = fs->dirbase;
    }
    else
    {
        dp->sect = video_clst2sect(fs, clst);
    }

    dp->clust = clst;

    if (dp->sect == 0)
    {
        return FR_INT_ERR;
    }

    dp->sect += ofs / fs->ssize;
    dp->dir = fs->win + (ofs % fs->ssize);

    return FR_OK;
}

/**
 * @brief       计算AVI音频的I2S输出采样率和整数倍重采样因子
 * @param       rate    : AVI文件中的音频采样率
 * @param       out_rate: 输出(I2S/ES8389)采样率
 * @retval      0 : 不支持
 *              正数: 上采样倍数(每个采样重复n次)
 *              负数: 下采样倍数(每n个采样取平均)
 * @note        ES8389在本工程配置下(dac_ref_enable=true, 16bit)只支持
 *              8000/16000/44100/48000Hz, 其他采样率需要整数倍转换.
 */
static int video_audio_rate_map(uint32_t rate, uint32_t *out_rate)
{
    switch (rate)
    {
        case 8000:
            *out_rate = 8000;
            return 1;

        case 16000:
            *out_rate = 16000;
            return 1;

        case 11025:
            *out_rate = 44100;
            return 4;

        case 22050:
            *out_rate = 44100;
            return 2;

        case 24000:
            *out_rate = 48000;
            return 2;

        case 32000:
            *out_rate = 16000;
            return -2;

        case 44100:
            *out_rate = 44100;
            return 1;

        case 48000:
            *out_rate = 48000;
            return 1;

        case 88200:
            *out_rate = 44100;
            return -2;

        case 96000:
            *out_rate = 48000;
            return -2;

        default:
            return 0;
    }
}

/**
 * @brief       把AVI音频块转换为16bit立体声并做整数倍重采样
 * @param       in      : 输入数据(16bit PCM)
 * @param       bytes   : 输入字节数
 * @param       channels: 输入声道数(1或2)
 * @param       factor  : 重采样因子(见video_audio_rate_map)
 * @param       out     : 输出缓冲(16bit立体声)
 * @retval      输出字节数
 */
static uint32_t video_audio_convert(const uint8_t *in, uint32_t bytes, uint16_t channels, int factor, int16_t *out)
{
    const int16_t *src = (const int16_t *)in;
    uint32_t frames;
    uint32_t i, j;

    if (factor == 0)
    {
        return 0;
    }

    if (channels == 1)                          /* 单声道扩展为立体声 */
    {
        frames = bytes / 2;

        for (i = 0; i < frames; i++)
        {
            out[2 * i] = src[i];
            out[2 * i + 1] = src[i];
        }
    }
    else                                        /* 立体声直接复制 */
    {
        frames = bytes / 4;
        memcpy(out, src, frames * 4);
    }

    if (factor > 1)                             /* 上采样: 每个采样重复factor次(从后往前展开) */
    {
        for (i = frames; i-- > 0;)
        {
            int16_t l = out[2 * i];
            int16_t r = out[2 * i + 1];

            for (j = 0; j < (uint32_t)factor; j++)
            {
                out[2 * (i * factor + j)] = l;
                out[2 * (i * factor + j) + 1] = r;
            }
        }

        frames *= factor;
    }
    else if (factor < 0)                        /* 下采样: 每n个采样取平均 */
    {
        uint32_t n = (uint32_t)(-factor);
        uint32_t out_frames = frames / n;

        for (i = 0; i < out_frames; i++)
        {
            int32_t l = 0;
            int32_t r = 0;

            for (j = 0; j < n; j++)
            {
                l += out[2 * (i * n + j)];
                r += out[2 * (i * n + j) + 1];
            }

            out[2 * i] = (int16_t)(l / (int32_t)n);
            out[2 * i + 1] = (int32_t)(r / (int32_t)n);
        }

        frames = out_frames;
    }

    return frames * 4;
}

/**
 * @brief       播放MJPEG视频
 * @param       pname: 视频文件名(完整路径)
 * @retval      执行结果
 *              KEY0_PRES: 播放结束/按键, 需要切换下一个视频
 *              0xFF     : 播放出错, 需要切换下一个视频
 */
static uint8_t video_play_mjpeg(uint8_t *pname)
{
    uint8_t *framebuf = NULL;       /* 视频数据buf(PSRAM) */
    uint8_t *audin = NULL;          /* AVI音频块buf(PSRAM) */
    int16_t *audout = NULL;         /* 转换后的立体声buf(PSRAM) */
    uint8_t *pbuf;                  /* 当前数据buf指针 */
    uint8_t res = 0;
    uint8_t key;
    uint32_t offset;
    uint32_t nr = 0;
    uint32_t out_rate = 0;
    int src_factor = 0;
    uint8_t audio_ok = 0;
    uint8_t decode_ok = 0;
    uint8_t timer_on = 0;
    uint8_t file_open = 0;
    FIL *favi;

    vTaskDelay(pdMS_TO_TICKS(20));

    framebuf = (uint8_t *)heap_caps_malloc(AVI_VIDEO_BUF_SIZE + 8, MALLOC_CAP_SPIRAM);
    audin = (uint8_t *)heap_caps_malloc(AVI_AUDIO_BUF_SIZE + 8, MALLOC_CAP_SPIRAM);
    audout = (int16_t *)heap_caps_malloc(AVI_AUDIO_OUT_SIZE, MALLOC_CAP_SPIRAM);
    favi = (FIL *)malloc(sizeof(FIL));                  /* 申请favi内存 */

    if ((framebuf == NULL) || (audin == NULL) || (audout == NULL) || (favi == NULL))
    {
        ESP_LOGE(videoplay_tag, "memory error!");
        res = 0xFF;
        goto video_play_exit;
    }

    memset(favi, 0, sizeof(FIL));

    res = (uint8_t)f_open(favi, (const TCHAR *)pname, FA_READ);             /* 打开文件 */

    if (res != FR_OK)
    {
        ESP_LOGE(videoplay_tag, "fopen error:%d", res);
        res = 0xFF;
        goto video_play_exit;
    }

    file_open = 1;
    s_oldsec = 0xFFFFFFFF;      /* 重新计时 */

    res = (uint8_t)f_read(favi, framebuf, AVI_VIDEO_BUF_SIZE, (UINT *)&nr); /* 开始读取 */

    if ((res != FR_OK) || (nr < 12))
    {
        ESP_LOGE(videoplay_tag, "fread error:%d", res);
        res = 0xFF;
        goto video_play_exit;
    }

    res = (uint8_t)avi_init(framebuf, nr);          /* AVI解析 */

    if (res != AVI_OK)
    {
        ESP_LOGE(videoplay_tag, "avi error:%d", res);
        res = 0xFF;
        goto video_play_exit;
    }

    if ((g_avix.Width == 0) || (g_avix.Height == 0) || (g_avix.Width > 4096) || (g_avix.Height > 4096))
    {
        ESP_LOGE(videoplay_tag, "invalid video size:%ux%u", (unsigned)g_avix.Width, (unsigned)g_avix.Height);
        res = 0xFF;
        goto video_play_exit;
    }

    if (g_avix.SecPerFrame == 0)                    /* 帧间隔异常时按30帧/秒处理 */
    {
        g_avix.SecPerFrame = 33333;
    }

    video_info_show(&g_avix);                       /* 显示当前视频文件的相关信息 */

    frame_timer_init(g_avix.SecPerFrame);           /* 初始化ESP_TIMER,用于等待帧间隔 */
    timer_on = 1;

    offset = avi_srarch_id(framebuf, nr, "movi");     /* 寻找movi ID */

    if (offset == 0)
    {
        ESP_LOGE(videoplay_tag, "movi not found");
        res = 0xFF;
        goto video_play_exit;
    }

    if (avi_get_streaminfo(framebuf + offset + 4) != AVI_OK)   /* 获取流信息 */
    {
        ESP_LOGE(videoplay_tag, "first stream info error");
        res = 0xFF;
        goto video_play_exit;
    }

    f_lseek(favi, offset + 12);                                 /* 跳过标志ID,地址偏移到流数据开始处 */

    jpeg_rx_buf = mjpegdec_init(g_avix.Width, g_avix.Height, &jpeg_alloc_size);     /* MJPEG初始化 */

    if (jpeg_rx_buf == NULL)
    {
        ESP_LOGE(videoplay_tag, "jpeg decoder init failed");
        res = 0xFF;
        goto video_play_exit;
    }

    decode_ok = 1;

    /* 音频初始化: AVI音频为PCM(0x0001)时才播放, 采样率按ES8389支持的范围做整数倍转换 */
    if ((g_avix.SampleRate != 0) && (g_avix.AudioType == 0x0001) &&
            ((g_avix.Channels == 1) || (g_avix.Channels == 2)))
    {
        src_factor = video_audio_rate_map(g_avix.SampleRate, &out_rate);

        if ((src_factor != 0) && (myes8389_set_fs(out_rate, 16) == 0))
        {
            i2s_trx_start();            /* I2S TX启动 */
            audio_ok = 1;
            ESP_LOGI(videoplay_tag, "audio:%uHz -> %uHz, factor:%d",
                     (unsigned)g_avix.SampleRate, (unsigned)out_rate, src_factor);
        }
        else
        {
            ESP_LOGW(videoplay_tag, "unsupported audio rate:%u, video muted", (unsigned)g_avix.SampleRate);
        }
    }

    while (1)   /* 循环播放文件内容 */
    {
        if (g_avix.StreamID == AVI_VIDS_FLAG)                       /* 视频流 dc */
        {
            pbuf = framebuf;
            res = (uint8_t)f_read(favi, pbuf, g_avix.StreamSize + 8, (UINT *)&nr);  /* 读取整帧+下一帧流ID信息 */

            if ((res != FR_OK) || (nr < g_avix.StreamSize))
            {
                res = KEY0_PRES;    /* 文件结束, 切换下一个 */
                break;
            }

            if (mjpegdec_decode(pbuf, g_avix.StreamSize, jpeg_rx_buf, jpeg_alloc_size, g_avix.Width, g_avix.Height) != 0)
            {
                ESP_LOGD(videoplay_tag, "illegal frame decode error!");
            }

            while (g_frameup == 0);     /* 等待时间到达(在mytimer.c的中断里面设置为1) */
            g_frameup = 0;              /* 等待播放时间到达 */
            g_frame++;

            video_time_show(favi, &g_avix);     /* 显示当前播放时间 */
        }
        else                                                        /* wb 音频 */
        {
            if (g_avix.StreamSize > AVI_AUDIO_BUF_SIZE)             /* 音频块超过缓存, 跳过该视频 */
            {
                ESP_LOGW(videoplay_tag, "audio chunk too large:%u", (unsigned)g_avix.StreamSize);
                res = KEY0_PRES;
                break;
            }

            pbuf = audin;
            res = (uint8_t)f_read(favi, pbuf, g_avix.StreamSize + 8, (UINT *)&nr);  /* 读取音频块+下一帧流ID信息 */

            if ((res != FR_OK) || (nr < g_avix.StreamSize))
            {
                res = KEY0_PRES;
                break;
            }

            if (audio_ok && (g_avix.StreamSize != 0))
            {
                uint32_t out_bytes = video_audio_convert(pbuf, g_avix.StreamSize, g_avix.Channels, src_factor, audout);
                i2s_tx_write((uint8_t *)audout, out_bytes);         /* 数据发送给I2S */
            }
        }

        key = key_scan(0);

        if (key == KEY0_PRES)           /* KEY0按下,播放下一个视频 */
        {
            res = KEY0_PRES;
            break;
        }

        if (nr < (g_avix.StreamSize + 8))       /* 文件结束(没有下一帧的流ID信息) */
        {
            res = KEY0_PRES;
            break;
        }

        if (avi_get_streaminfo(pbuf + g_avix.StreamSize) != AVI_OK)     /* 读取下一帧流标志 */
        {
            ESP_LOGD(videoplay_tag, "stream end");
            res = KEY0_PRES;
            break;
        }
    }

video_play_exit:

    if (decode_ok)
    {
        mjpegdec_free(jpeg_rx_buf);     /* 卸载硬件JPEG解码器并释放内存 */
        jpeg_rx_buf = NULL;
    }

    if (timer_on)
    {
        frame_timer_stop();             /* 停止帧间隔定时器 */
    }

    i2s_trx_stop();                     /* 停止I2S(未启动时调用也安全) */

    if (file_open)
    {
        f_close(favi);                  /* 关闭文件 */
    }

    free(framebuf);
    free(audin);
    free(audout);
    free(favi);

    return res;
}

/**
 * @brief       播放SD卡VIDEO目录下的视频
 * @param       无
 * @retval      无
 */
void video_play(void)
{
    FRESULT res;
    FF_DIR vdir;            /* 目录 */
    FILINFO *vfileinfo;     /* 文件信息 */
    uint8_t *pname;         /* 带路径的文件名 */
    uint16_t totavinum;     /* 视频文件总数 */
    uint16_t curindex;      /* 视频文件当前索引 */
    uint32_t *voffsettbl;   /* 视频文件offset表 */
    uint8_t key;            /* 键值 */
    uint32_t temp;
    uint8_t dir_open = 0;

    while (f_opendir(&vdir, VIDEO_DIR_PATH) != FR_OK)       /* 检查VIDEO文件夹是否存在 */
    {
        text_show_string(60, 190, 240, 16, "VIDEO文件夹错误!", 16, 0, RED);
        vTaskDelay(pdMS_TO_TICKS(200));
        lcd_fill(60, 190, 300, 206, WHITE);
        vTaskDelay(pdMS_TO_TICKS(200));
    }

    f_closedir(&vdir);

    totavinum = video_get_tnum(VIDEO_DIR_PATH);             /* 得到总有效文件数 */

    while (totavinum == 0)                                  /* 视频文件总数为0 */
    {
        text_show_string(60, 190, 240, 16, "没有视频文件!", 16, 0, RED);
        vTaskDelay(pdMS_TO_TICKS(200));
        lcd_fill(60, 190, 240, 206, WHITE);
        vTaskDelay(pdMS_TO_TICKS(200));
    }

    vfileinfo = (FILINFO *)malloc(sizeof(FILINFO));         /* 为文件信息申请内存 */
    pname = (uint8_t *)malloc(2 * 255 + 1);                 /* 为带路径的文件名申请内存 */
    voffsettbl = (uint32_t *)malloc(totavinum * 4);         /* 为视频文件offset表申请内存 */

    if ((vfileinfo == NULL) || (pname == NULL) || (voffsettbl == NULL))     /* 内存申请失败 */
    {
        text_show_string(60, 190, 240, 16, "内存申请失败!", 16, 0, RED);
        vTaskDelay(pdMS_TO_TICKS(1000));
        goto video_play_free;
    }

    /* 记录偏移 */
    res = f_opendir(&vdir, VIDEO_DIR_PATH);                 /* 打开目录 */

    if (res == FR_OK)
    {
        curindex = 0;   /* 当前索引为0 */

        while (1)       /* 全部查询一次 */
        {
            temp = vdir.dptr;                               /* 记录当前dptr偏移 */
            res = f_readdir(&vdir, vfileinfo);              /* 读取下一个文件 */

            if ((res != FR_OK) || (vfileinfo->fname[0] == 0))   /* 错误或到末尾,退出 */
            {
                break;
            }

            if ((exfuns_file_type(vfileinfo->fname) & 0xF0) == T_AVI)    /* 是视频文件 */
            {
                voffsettbl[curindex] = temp;                /* 记录偏移 */
                curindex++;
            }
        }

        f_closedir(&vdir);
    }

    curindex = 0;                                           /* 从第0个开始显示 */
    res = f_opendir(&vdir, VIDEO_DIR_PATH);                 /* 打开目录 */

    if (res == FR_OK)
    {
        dir_open = 1;
    }

    while (res == FR_OK)                                    /* 打开成功 */
    {
        if (video_dir_seek(&vdir, voffsettbl[curindex]) != FR_OK)   /* 改变当前目录读取位置 */
        {
            break;
        }

        res = f_readdir(&vdir, vfileinfo);                  /* 读取目录下的一个文件 */

        if ((res != FR_OK) || (vfileinfo->fname[0] == 0))
        {
            break;  /* 出错/到末尾了,退出 */
        }

        strcpy((char *)pname, VIDEO_DIR_PATH "/");          /* 复制路径(目录) */
        strcat((char *)pname, (const char *)vfileinfo->fname);  /* 把文件名接在后面 */

        lcd_clear(WHITE);               /* 清屏 准备视频播放界面 */
        video_bmsg_show((uint8_t *)vfileinfo->fname, curindex + 1, totavinum);  /* 显示索引,文件名等信息 */

        key = video_play_mjpeg(pname);  /* 播放当前视频文件 */

        if ((key == KEY0_PRES) || (key == 0xFF))    /* 播放结束/按键/出错, 都切换到下一个视频 */
        {
            curindex++;

            if (curindex >= totavinum)
            {
                curindex = 0;           /* 到末尾的时候,自动从头开始 */
            }
        }
        else
        {
            break;
        }
    }

    if (dir_open)
    {
        f_closedir(&vdir);
    }

video_play_free:
    free(vfileinfo);        /* 释放内存 */
    free(pname);            /* 释放内存 */
    free(voffsettbl);       /* 释放内存 */
}
