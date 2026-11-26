/**
 ******************************************************************************
 * @file        ppa.h
 * @version     V1.0
 * @brief       PPA 驱动
 ******************************************************************************
 * @attention   Waiken-Smart 慧勤智远
 *
 * 实验平台:     慧勤智远 ESP32-S31 开发板
 ******************************************************************************
 */

#ifndef __PPA_H
#define __PPA_H

#include <stdint.h>
#include "esp_err.h"


esp_err_t ppa_init(void);           /* 注册PPA SRM客户端 */
esp_err_t ppa_deinit(void);         /* 注销PPA SRM客户端并释放内部缓存 */

/* 计算保持宽高比、且能放进 max_w×max_h 的 PPA 缩放参数 */
esp_err_t ppa_calc_scaled_size(uint32_t src_w, uint32_t src_h,
                               uint32_t max_w, uint32_t max_h,
                               uint32_t *out_w, uint32_t *out_h,
                               uint32_t *scale_q);


/* 用PPA把RGB565图像按指定缩放系数写入目标缓冲区的指定位置 */
esp_err_t ppa_scale_rgb565(const void *src, uint32_t src_w, uint32_t src_h, uint32_t scale_q,
                           void *dst, uint32_t dst_stride, uint32_t dst_h,
                           uint32_t x, uint32_t y,
                           uint32_t *out_w, uint32_t *out_h);

#endif
