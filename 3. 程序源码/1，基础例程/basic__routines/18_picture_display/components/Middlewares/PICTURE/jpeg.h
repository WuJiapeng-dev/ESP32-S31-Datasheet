/**
 ******************************************************************************
 * @file        jpeg.h
 * @version     V1.0
 * @brief       图片解码-jpeg解码 代码
 ******************************************************************************
 * @attention   Waiken-Smart 慧勤智远
 * 
 * 实验平台:     慧勤智远 ESP32-S31 开发板
 ******************************************************************************
 */

#ifndef __JPEG_H_
#define __JPEG_H_

#include <stdio.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include "piclib.h"
#include "driver/jpeg_decode.h"


/* 函数声明 */
TickType_t jpeg_decode(const char *filename, int width, int height); /* JPEG解码 */

#endif
