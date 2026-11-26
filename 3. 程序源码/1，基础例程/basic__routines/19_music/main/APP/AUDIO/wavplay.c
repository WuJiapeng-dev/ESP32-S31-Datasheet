/**
 ******************************************************************************
 * @file        wavplay.c
 * @version     V1.0
 * @brief       WAV 解码播放
 ******************************************************************************
 * @attention   Waiken-Smart 慧勤智远
 *
 * 实验平台:     慧勤智远 ESP32-S31 开发板
 ******************************************************************************
 */

#include "wavplay.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define MUSIC_PRIO      4                   /* 任务优先级 */
#define MUSIC_STK_SIZE  5*1024              /* 任务堆栈 */
TaskHandle_t MUSICTask_Handler;
void music(void *pvParameters);

static portMUX_TYPE my_spinlock = portMUX_INITIALIZER_UNLOCKED;

__wavctrl wavctrl;
volatile long long int i2s_table_size = 0;  /* 累计已播放字节 */
esp_err_t i2s_play_end = ESP_FAIL;
esp_err_t i2s_play_next_prev = ESP_FAIL;
FSIZE_t file_read_pos = 0;                  /* 暂停时记录的文件位置 */
static int src_factor = 1;                  /* 1=直通, 负数=÷|n| 下采样 */

/**
 * @brief       WAV 文件头解析(RIFF/fmt/fact/data chunk)
 * @param       fname  : WAV 文件路径
 * @param       wavx   : 解析结果输出结构体
 * @retval      0: 成功; 1: 打开失败; 2: 非WAV; 3: 无DATA块
 */
uint8_t wav_decode_init(uint8_t *fname, __wavctrl *wavx)
{
    FIL *ftemp;
    uint8_t *buf;
    uint32_t br = 0;
    uint8_t res = 0;

    ChunkRIFF *riff;
    ChunkFMT *fmt;
    ChunkFACT *fact;
    ChunkDATA *data;

    ftemp = (FIL*)malloc(sizeof(FIL));
    buf = malloc(512);

    if (ftemp && buf)
    {
        memset(ftemp, 0, sizeof(FIL));
        res = f_open(ftemp, (TCHAR*)fname, FA_READ);

        if (res == FR_OK)
        {
            f_read(ftemp, buf, 512, (UINT *)&br);
            riff = (ChunkRIFF *)buf;

            if (riff->Format == 0x45564157)                 /* 是WAV文件 */
            {
                fmt = (ChunkFMT *)(buf + 12);
                fact = (ChunkFACT *)(buf + 12 + 8 + fmt->ChunkSize);

                if (fact->ChunkID == 0x74636166 || fact->ChunkID == 0x5453494C)
                {
                    wavx->datastart = 12 + 8 + fmt->ChunkSize + 8 + fact->ChunkSize;
                }
                else
                {
                    wavx->datastart = 12 + 8 + fmt->ChunkSize;
                }

                data = (ChunkDATA *)(buf + wavx->datastart);

                if (data->ChunkID == 0x61746164)
                {
                    wavx->audioformat = fmt->AudioFormat;
                    wavx->nchannels = fmt->NumOfChannels;
                    wavx->samplerate = fmt->SampleRate;
                    wavx->bitrate = fmt->ByteRate * 8;
                    wavx->blockalign = fmt->BlockAlign;
                    wavx->bps = fmt->BitsPerSample;

                    wavx->datasize = data->ChunkSize;
                    wavx->datastart = wavx->datastart + 8;
                }
                else
                {
                    res = 3;
                }
            }
            else
            {
                res = 2;
            }
        }
        else
        {
            res = 1;
        }
    }

    f_close(ftemp);
    free(ftemp);
    free(buf);

    return res;
}

/**
 * @brief       更新当前播放时间(秒)
 * @param       fx   : 文件指针
 * @param       wavx : wav 播放控制器
 * @retval      无
 */
void wav_get_curtime(FIL *fx, __wavctrl *wavx)
{
    long long fpos = 0;

    wavx->totsec = wavx->datasize / (wavx->bitrate / 8);
    fpos = fx->fptr - wavx->datastart;
    wavx->cursec = fpos * wavx->totsec / wavx->datasize;
}

/**
 * @brief       查询采样率转换因子
 * @param       samplerate : 源采样率
 * @note        ref_enable=true 时 mclk_fre=fs*64, coeff 表 Ratio64 行支持
 *              8000/16000/44100/48000 直通; 32000÷2→16000
 * @retval      1: 直通; -2: ÷2 下采样; 0: 不支持
 */
static int wav_get_src_factor(uint32_t samplerate)
{
    switch (samplerate)
    {
        case 8000:
        case 16000:
        case 44100:
        case 48000:
            return 1;

        case 32000:
            return -2;

        default:
            return 0;
    }
}

/**
 * @brief       ÷n 下采样(每 n 帧取平均, 就地转换)
 * @param       buf      : 输入/输出缓冲(立体声 16bit, 每帧 4 字节)
 * @param       nframes  : 输入帧数
 * @param       n        : 抽取因子(2 或 3)
 * @retval      输出帧数
 */
static uint32_t src_down_n(int16_t *buf, uint32_t nframes, uint32_t n)
{
    uint32_t out_frames = nframes / n;
    uint32_t i, j;
    int32_t l, r;

    for (i = 0; i < out_frames; i++)
    {
        l = 0;
        r = 0;

        for (j = 0; j < n; j++)
        {
            l += buf[(i * n + j) * 2];
            r += buf[(i * n + j) * 2 + 1];
        }

        buf[i * 2] = (int16_t)(l / (int32_t)n);
        buf[i * 2 + 1] = (int16_t)(r / (int32_t)n);
    }

    return out_frames;
}

/**
 * @brief       音频数据格式转换(统一→16bit 立体声)并送入 I2S
 * @param       bytes_read : 文件读取到的原始字节数
 * @retval      实际送入 I2S 的字节数
 */
static size_t wav_data_write(UINT bytes_read)
{
    int16_t *dst = (int16_t *)g_audiodev.tbuf;
    uint32_t nframes = 0;
    size_t out_len = 0;
    uint32_t i;

    if (wavctrl.nchannels == 2 && wavctrl.bps == 16)            /* 16bit 立体声: 直接复制 */
    {
        int16_t *src = (int16_t *)g_audiodev.rbuf;
        nframes = bytes_read / 4;
        memcpy(dst, src, nframes * 4);
    }
    else if (wavctrl.nchannels == 1 && wavctrl.bps == 16)       /* 16bit 单声道: 扩展立体声 */
    {
        int16_t *src = (int16_t *)g_audiodev.rbuf;
        nframes = bytes_read / 2;

        for (i = 0; i < nframes; i++)
        {
            dst[2 * i] = src[i];
            dst[2 * i + 1] = src[i];
        }
    }
    else if (wavctrl.nchannels == 2 && wavctrl.bps == 24)       /* 24bit 立体声: 降为 16bit */
    {
        uint8_t *src = g_audiodev.rbuf;
        nframes = bytes_read / 6;

        for (i = 0; i < nframes * 2; i++)
        {
            dst[i] = (int16_t)(src[3 * i + 1] | (src[3 * i + 2] << 8));
        }
    }
    else if (wavctrl.nchannels == 1 && wavctrl.bps == 24)       /* 24bit 单声道: 降位+扩展 */
    {
        uint8_t *src = g_audiodev.rbuf;
        nframes = bytes_read / 3;

        for (i = 0; i < nframes; i++)
        {
            dst[2 * i] = (int16_t)(src[3 * i + 1] | (src[3 * i + 2] << 8));
            dst[2 * i + 1] = dst[2 * i];
        }
    }

    if (nframes > 0)
    {
        if (src_factor < 0)
        {
            nframes = src_down_n(dst, nframes, (uint32_t)(-src_factor));
        }

        out_len = i2s_tx_write(g_audiodev.tbuf, nframes * 4);
    }

    return out_len;
}

/**
 * @brief       音乐播放任务(读取文件→格式转换→送 I2S, 完成后自删)
 * @param       pvParameters : FreeRTOS 任务参数(未使用)
 * @retval      无
 */
void music(void *pvParameters)
{
    (void)pvParameters;

    memset(g_audiodev.tbuf, 0, WAV_TX_BUFSIZE);
    i2s_tx_write(g_audiodev.tbuf, WAV_TX_BUFSIZE);  /* 先发一段静音填满 DMA */

    while (1)
    {
        if ((g_audiodev.status & 0x0F) == 0x03)
        {
            while (i2s_table_size < wavctrl.datasize)
            {
                if (i2s_play_next_prev == ESP_OK)               /* 切歌请求 */
                {
                    break;
                }

                if ((g_audiodev.status & 0x0F) == 0x00)         /* 暂停 */
                {
                    file_read_pos = f_tell(g_audiodev.file);

                    while ((g_audiodev.status & 0x0F) != 0x03)
                    {
                        vTaskDelay(pdMS_TO_TICKS(5));
                    }

                    f_lseek(g_audiodev.file, file_read_pos);
                }

                UINT bytes_read;
                f_read(g_audiodev.file, g_audiodev.rbuf,
                        WAV_RX_BUFSIZE / ((src_factor < 0) ? -src_factor : 1),
                        (UINT*)&bytes_read);

                if (bytes_read == 0)
                {
                    break;
                }

                wav_data_write(bytes_read);
                i2s_table_size += bytes_read;
            }

            i2s_table_size = 0;
            i2s_play_end = ESP_OK;
            vTaskDelete(NULL);
        }

        vTaskDelay(pdMS_TO_TICKS(1));
    }
}

/**
 * @brief       播放指定 WAV 文件(解析→重采样配置→创建播放任务→等待播放完成)
 * @param       fname : 文件路径
 * @retval      KEY0_PRES: 播放完成或切歌; 0xFF: 出错自动跳过
 */
uint8_t wav_play_song(uint8_t *fname)
{
    uint8_t key = 0;
    uint8_t res = 0;

    i2s_play_end = ESP_FAIL;
    i2s_play_next_prev = ESP_FAIL;
    g_audiodev.file = (FIL*)malloc(sizeof(FIL));
    g_audiodev.rbuf = (uint8_t*)malloc(WAV_RX_BUFSIZE);
    g_audiodev.tbuf = (uint8_t*)malloc(WAV_TX_BUFSIZE);

    vTaskDelay(pdMS_TO_TICKS(50));

    if (g_audiodev.file && g_audiodev.rbuf && g_audiodev.tbuf)
    {
        memset(g_audiodev.file, 0, sizeof(FIL));
        memset(g_audiodev.rbuf, 0, WAV_RX_BUFSIZE);
        memset(g_audiodev.tbuf, 0, WAV_TX_BUFSIZE);
        memset(&wavctrl, 0, sizeof(__wavctrl));
        res = wav_decode_init(fname, &wavctrl);

        if (res == 0)
        {
            if (wavctrl.audioformat != 0x01 || (wavctrl.bps != 16 && wavctrl.bps != 24)
                    || (wavctrl.nchannels != 1 && wavctrl.nchannels != 2))
            {
                printf("unsupported wav format, skip\r\n");
                res = 0xFF;
            }
        }

        if (res == 0)
        {
            src_factor = wav_get_src_factor(wavctrl.samplerate);

            if (src_factor == 0)
            {
                printf("unsupported sample rate: %ld, skip\r\n", wavctrl.samplerate);
                res = 0xFF;
            }
        }

        if (res == 0)
        {
            uint32_t play_rate = (src_factor < 0) ? (wavctrl.samplerate / (-src_factor))
                                 : wavctrl.samplerate;

            if (myes8389_set_fs(play_rate, I2S_DATA_BIT_WIDTH_16BIT) != 0)
            {
                printf("unsupported sample rate: %ld, skip\r\n", play_rate);
                res = 0xFF;
            }
        }

        if (res == 0)
        {
            res = f_open(g_audiodev.file, (TCHAR*)fname, FA_READ);

            if (res == FR_OK)
            {
                f_lseek(g_audiodev.file, wavctrl.datastart);
                audio_start();

                if (MUSICTask_Handler == NULL)
                {
                    taskENTER_CRITICAL(&my_spinlock);
                    xTaskCreate(music, "music", MUSIC_STK_SIZE, NULL, MUSIC_PRIO, &MUSICTask_Handler);
                    taskEXIT_CRITICAL(&my_spinlock);
                }

                while (1)
                {
                    if (i2s_play_end == ESP_OK)
                    {
                        res = KEY0_PRES;
                        break;
                    }

                    key = key_scan(0);

                    if (key == KEY0_PRES)
                    {
                        i2s_play_next_prev = ESP_OK;
                    }

                    if ((g_audiodev.status & 0x0F) == 0x03)
                    {
                        wav_get_curtime(g_audiodev.file, &wavctrl);
                        audio_msg_show(wavctrl.totsec, wavctrl.cursec, wavctrl.bitrate);
                    }

                    vTaskDelay(pdMS_TO_TICKS(10));
                }
            }
            else
            {
                res = 0xFF;
            }
        }
    }
    else
    {
        res = 0xFF;
    }

    free(g_audiodev.file);
    free(g_audiodev.rbuf);
    free(g_audiodev.tbuf);
    g_audiodev.rbuf = NULL;
    g_audiodev.tbuf = NULL;
    g_audiodev.file = NULL;
    MUSICTask_Handler = NULL;
    return res;
}
