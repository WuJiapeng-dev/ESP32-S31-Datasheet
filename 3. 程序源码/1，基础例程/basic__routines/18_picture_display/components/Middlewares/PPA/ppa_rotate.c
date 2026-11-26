/**
 ******************************************************************************
 * @file        ppa_rotate.c
 * @version     V1.0
 * @brief       PPA 硬件缩放 实现
 ******************************************************************************
 * @attention   Waiken-Smart 慧勤智远
 *
 * 实验平台:     慧勤智远 ESP32-S31 开发板
 ******************************************************************************
 */

#include "ppa_rotate.h"
#include "driver/ppa.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include <string.h>

static const char *TAG = "ppa_scale";

/* PPA 要求 DMA 缓冲区 64 字节缓存行对齐 */
#define PPA_BUFFER_ALIGNMENT    64

/**
 * @brief       使用 PPA 硬件缩放 RGB565 图片
 * @param       src_buf   : 源 RGB565 缓冲区指针
 * @param       src_w     : 源图片宽度
 * @param       src_h     : 源图片高度
 * @param       out_w     : 输出缩放后宽度
 * @param       out_h     : 输出缩放后高度
 * @param       max_w     : 最大允许宽度 (0=不限制)
 * @param       max_h     : 最大允许高度 (0=不限制)
 * @retval      缩放后的 RGB565 缓冲区指针, NULL 表示失败
 *              当图片未超界时直接返回 src_buf（无拷贝开销）
 */
uint16_t *ppa_scale_rgb565(uint16_t *src_buf, int src_w, int src_h,
                           int *out_w, int *out_h,
                           int max_w, int max_h)
{
    /* 参数检查 */
    if (src_buf == NULL || out_w == NULL || out_h == NULL)
    {
        ESP_LOGE(TAG, "Invalid parameters");
        return NULL;
    }

    /* 图片未超界, 直接返回原 buffer (无开销) */
    if ((max_w <= 0 || src_w <= max_w) && (max_h <= 0 || src_h <= max_h))
    {
        *out_w = src_w;
        *out_h = src_h;
        return src_buf;
    }

    /* 1. 计算缩放比例 (等比缩小以适应屏幕) */
    float scale = 1.0f;
    if ((max_w > 0 && src_w > max_w) || (max_h > 0 && src_h > max_h))
    {
        float sx = (max_w > 0) ? (float)max_w / src_w : 1.0f;
        float sy = (max_h > 0) ? (float)max_h / src_h : 1.0f;
        scale = (sx < sy) ? sx : sy;  /* 取较小值, 保持宽高比 */
    }

    /* 2. 计算最终输出尺寸 */
    *out_w = (int)(src_w * scale);
    *out_h = (int)(src_h * scale);

    /* 3. 分配输出缓冲区 (DMA 可访问, 64 字节缓存行对齐) */
    size_t out_buf_size = (*out_w) * (*out_h) * sizeof(uint16_t);
    size_t aligned_size = (out_buf_size + PPA_BUFFER_ALIGNMENT - 1) & ~(PPA_BUFFER_ALIGNMENT - 1);
    uint16_t *dst_buf = (uint16_t *)heap_caps_aligned_alloc(PPA_BUFFER_ALIGNMENT, aligned_size, MALLOC_CAP_DMA);
    if (dst_buf == NULL)
    {
        ESP_LOGE(TAG, "Failed to allocate output buffer (%d x %d, size=%zu)", *out_w, *out_h, aligned_size);
        return NULL;
    }
    memset(dst_buf, 0, aligned_size);  /* 清零, 防止边缘麻点 */

    /* 4. 注册 PPA 客户端 (SRM 操作类型) */
    ppa_client_handle_t ppa_client = NULL;
    ppa_client_config_t client_cfg = {
        .oper_type = PPA_OPERATION_SRM,
    };
    esp_err_t ret = ppa_register_client(&client_cfg, &ppa_client);
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "Failed to register PPA client: %d", ret);
        heap_caps_free(dst_buf);
        return NULL;
    }

    /* 5. 配置 SRM 缩放操作 (无旋转) */
    ppa_srm_oper_config_t srm_cfg = {
        /* 输入配置 */
        .in.buffer         = src_buf,
        .in.pic_w          = src_w,
        .in.pic_h          = src_h,
        .in.block_w        = src_w,
        .in.block_h        = src_h,
        .in.block_offset_x = 0,
        .in.block_offset_y = 0,
        .in.srm_cm         = PPA_SRM_COLOR_MODE_RGB565,

        /* 输出配置 */
        .out.buffer         = dst_buf,
        .out.buffer_size    = aligned_size,
        .out.pic_w          = *out_w,
        .out.pic_h          = *out_h,
        .out.block_offset_x = 0,
        .out.block_offset_y = 0,
        .out.srm_cm         = PPA_SRM_COLOR_MODE_RGB565,

        /* 缩放参数 (无旋转、无镜像) */
        .rotation_angle = PPA_SRM_ROTATION_ANGLE_0,
        .scale_x        = scale,
        .scale_y        = scale,
        .mirror_x       = false,
        .mirror_y       = false,

        /* 阻塞模式 */
        .mode = PPA_TRANS_MODE_BLOCKING,
    };

    /* 6. 执行硬件缩放 */
    ret = ppa_do_scale_rotate_mirror(ppa_client, &srm_cfg);
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "PPA scale failed: %d", ret);
        heap_caps_free(dst_buf);
        ppa_unregister_client(ppa_client);
        return NULL;
    }

    /* 注销客户端 */
    ppa_unregister_client(ppa_client);

    ESP_LOGI(TAG, "Scale %dx%d -> %dx%d (scale=%.3f)", src_w, src_h, *out_w, *out_h, (double)scale);

    return dst_buf;
}
