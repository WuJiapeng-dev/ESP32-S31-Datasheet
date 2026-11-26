/**
 ******************************************************************************
 * @file        videoplay.h
 * @version     V1.0
 * @brief       视频播放器 应用代码
 ******************************************************************************
 * @attention   Waiken-Smart 慧勤智远
 *
 * 实验平台:     慧勤智远 ESP32-S31 开发板
 ******************************************************************************
 */

#ifndef __VIDEOPLAYER_H
#define __VIDEOPLAYER_H

#include <stdint.h>


/* 缓存空间相关定义 */
#define AVI_VIDEO_BUF_SIZE      (260 * 1024)    /* 视频帧缓存大小(PSRAM), 与AVI_MAX_FRAME_SIZE一致 */
#define AVI_AUDIO_BUF_SIZE      (8 * 1024)      /* AVI音频块缓存大小(PSRAM) */
#define AVI_AUDIO_OUT_SIZE      (AVI_AUDIO_BUF_SIZE * 8)    /* 音频转换为16bit立体声后的输出缓存 */

/* 函数声明 */
void video_play(void);                          /* 播放SD卡VIDEO目录下的视频 */

#endif
