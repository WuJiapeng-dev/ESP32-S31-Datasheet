/**
 ******************************************************************************
 * @file        wavplay.h
 * @version     V1.0
 * @brief       WAV 解码播放
 ******************************************************************************
 * @attention   Waiken-Smart 慧勤智远
 *
 * 实验平台:     慧勤智远 ESP32-S31 开发板
 ******************************************************************************
 */

#ifndef __WAVPLAY_H
#define __WAVPLAY_H

#include "audioplay.h"
#include "ff.h"
#include "myes8389.h"
#include "key.h"
#include "driver/i2s_std.h"
#include "myi2s.h"


#define WAV_TX_BUFSIZE    3072      /* 播放缓冲大小(16bit立体声) */
#define WAV_RX_BUFSIZE    (WAV_TX_BUFSIZE / 2)  /* 文件读取缓冲大小 */

typedef struct
{
    uint32_t ChunkID;           /* "RIFF" */
    uint32_t ChunkSize;         /* 文件总大小-8 */
    uint32_t Format;            /* "WAVE" */
} ChunkRIFF;

typedef struct
{
    uint32_t ChunkID;           /* "fmt " */
    uint32_t ChunkSize;         /* 不包含ID和Size */
    uint16_t AudioFormat;       /* 0x01=线性PCM, 0x11=IMA ADPCM */
    uint16_t NumOfChannels;     /* 1=单声道, 2=双声道 */
    uint32_t SampleRate;        /* 采样率 */
    uint32_t ByteRate;          /* 字节速率 */
    uint16_t BlockAlign;        /* 块对齐(字节) */
    uint16_t BitsPerSample;     /* 单个采样数据大小 */
} ChunkFMT;

typedef struct
{
    uint32_t ChunkID;           /* "fact" */
    uint32_t ChunkSize;
    uint32_t NumOfSamples;
} ChunkFACT;

typedef struct
{
    uint32_t ChunkID;           /* "data" */
    uint32_t ChunkSize;
} ChunkDATA;

typedef struct
{
    uint16_t audioformat;       /* 0x01=线性PCM */
    uint16_t nchannels;         /* 1或2 */
    uint16_t blockalign;
    uint32_t datasize;          /* WAV数据大小 */

    uint32_t totsec;            /* 整首歌时长(秒) */
    uint32_t cursec;            /* 当前播放时长 */

    uint32_t bitrate;           /* 比特率(位速) */
    uint32_t samplerate;        /* 采样率 */
    uint16_t bps;               /* 16/24bit */

    uint32_t datastart;         /* 数据帧在文件内的偏移 */
} __wavctrl;


uint8_t wav_decode_init(uint8_t *fname, __wavctrl *wavx);
uint8_t wav_play_song(uint8_t *fname);

#endif
