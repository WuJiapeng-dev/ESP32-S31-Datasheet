/**
 ******************************************************************************
 * @file        mjpeg.h
 * @version     V1.0
 * @brief       MJPEG视频处理 代码
 ******************************************************************************
 * @attention   Waiken-Smart 慧勤智远
 * 
 * 实验平台:     慧勤智远 ESP32-S31 开发板
 ******************************************************************************
 */
 
#ifndef __MJPEG_H
#define __MJPEG_H 

#include <stdint.h>


/* 函数声明 */
uint8_t *mjpegdec_init(uint32_t width, uint32_t height, uint32_t *malloc_size);     /* 初始化JPEG解码器 */
uint8_t mjpegdec_decode(uint8_t *buf, uint32_t bsize,  uint8_t *outbuf, uint32_t outbuf_size, uint32_t width, uint32_t height);     /* 解码一副JPEG图片 */
void mjpegdec_free(uint8_t *buf);                                                           /* 卸载JPEG解码器并释放内存 */

#endif
