/**
 ******************************************************************************
 * @file        ppa_rotate.h
 * @version     V1.0
 * @brief       PPA 硬件缩放 接口
 ******************************************************************************
 * @attention   Waiken-Smart 慧勤智远
 *
 * 实验平台:     慧勤智远 ESP32-S31 开发板
 ******************************************************************************
 */

#ifndef __PPA_ROTATE_H_
#define __PPA_ROTATE_H_

#include <stdint.h>

/**
 * @brief       使用 PPA 硬件缩放 RGB565 图片
 *   @note      缩放后原 buffer 不再需要，由调用者释放.
 *              当图片尺寸超过 max_w/max_h 时，自动等比例缩小.
 *              图片未超界时直接返回原 buffer（无拷贝开销）.
 *              max_w 或 max_h 传 0 表示不限制.
 * @param       src_buf   : 源 RGB565 缓冲区指针
 * @param       src_w     : 源图片宽度
 * @param       src_h     : 源图片高度
 * @param       out_w     : 输出(缩放后)宽度
 * @param       out_h     : 输出(缩放后)高度
 * @param       max_w     : 最大允许宽度 (0=不限制)
 * @param       max_h     : 最大允许高度 (0=不限制)
 * @retval      缩放后的 RGB565 缓冲区指针, NULL 表示失败
 */
uint16_t *ppa_scale_rgb565(uint16_t *src_buf, int src_w, int src_h,
                           int *out_w, int *out_h,
                           int max_w, int max_h);

#endif /* __PPA_ROTATE_H_ */
