/**
 ******************************************************************************
 * @file        png.c
 * @version     V1.0
 * @brief       图片解码-png解码 代码
 ******************************************************************************
 * @attention   Waiken-Smart 慧勤智远
 * 
 * 实验平台:     慧勤智远 ESP32-S31 开发板
 ******************************************************************************
 */

#include "png.h"
#include "ppa_rotate.h"
#include <fcntl.h>
#include <unistd.h>
#include <stdio.h>

/**
 * @brief       PNG库初始化函数
 * @param       pngle   : PNG句柄
 * @param       w       : 宽度
 * @param       h       : 高度
 * @retval      无
 */
void png_init(pngle_t *pngle, uint32_t w, uint32_t h)
{
    pngle->imageWidth = w;
    pngle->imageHeight = h;
    pngle->reduction = false;
    pngle->scale_factor = 1.0;

    /* 计算折减 */
    if (pngle->screenWidth < pngle->imageWidth || pngle->screenHeight < pngle->imageHeight)
    {
        pngle->reduction = true;
        double factorWidth = (double)pngle->screenWidth / (double)pngle->imageWidth;
        double factorHeight = (double)pngle->screenHeight / (double)pngle->imageHeight;
        pngle->scale_factor = factorWidth;
        if (factorHeight < factorWidth) pngle->scale_factor = factorHeight;
        pngle->imageWidth = pngle->imageWidth * pngle->scale_factor;
        pngle->imageHeight = pngle->imageHeight * pngle->scale_factor;
    }
}

/**
 * @brief       PNG绘画函数
 * @param       pngle   : PNG句柄
 * @param       x       : x坐标
 * @param       y       : y坐标
 * @param       w       : 宽度
 * @param       h       : 高度
 * @param       rgb     : RGB颜色值
 * @retval      无
 */
void png_draw(pngle_t *pngle, uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint8_t rgba[4])
{
    uint32_t _x = x;
    uint32_t _y = y;

    if (pngle->reduction)
    {
        _x = x * pngle->scale_factor;
        _y = y * pngle->scale_factor;
    }

    if (_y < pngle->screenHeight && _x < pngle->screenWidth)
    {
        pngle->pixels[_y][_x] = rgb565(rgba[0], rgba[1], rgba[2]);
    }
}

/**
 * @brief       PNG解码完成回调函数
 * @param       pngle   : PNG句柄
 * @retval      无
 */
void png_finish(pngle_t *pngle)
{
    ESP_LOGI(__FUNCTION__, "png_finish");
}

/**
 * @brief       PNG图片解码
 * @param       filename      : 包含路径的文件名(.png等)
 * @param       width, height : 显示区域
 * @retval      解码耗时(tick)
 */
TickType_t png_decode(const char *filename, int width, int height)
{
    TickType_t startTick, endTick, diffTick;
    startTick = xTaskGetTickCount();

    uint16_t _width = width;
    char buf[1024];
    size_t remain = 0;
    uint16_t _height = height;
    double display_gamma = 2.2;

    /* FatFs路径转VFS路径 */
    char vfs_path[256];
    if (strncmp(filename, "0:", 2) == 0)
        snprintf(vfs_path, sizeof(vfs_path), "/sdcard%s", filename + 2);
    else
        strncpy(vfs_path, filename, sizeof(vfs_path) - 1);

    int fd = open(vfs_path, O_RDONLY);
    if (fd < 0)
    {
        ESP_LOGW(__FUNCTION__, "File not found [%s] fd=%d", filename, fd);
        return 0;
    }
    ESP_LOGI(__FUNCTION__, "opened [%s] fd=%d", filename, fd);

    /* 初始化解码库并设置回调函数 */
    pngle_t *pngle = pngle_new(width, height);
    pngle_set_init_callback(pngle, png_init);
    pngle_set_draw_callback(pngle, png_draw);
    pngle_set_done_callback(pngle, png_finish);
    pngle_set_display_gamma(pngle, display_gamma);

    /* 读取并喂入解码器,直到EOF */
    while (1)
    {
        if (remain >= sizeof(buf))
        {
            ESP_LOGE(__FUNCTION__, "Buffer exceeded");
            break;
        }

        ssize_t n = read(fd, buf + remain, sizeof(buf) - remain);
        if (n <= 0) break;  /* EOF或错误 */

        int fed = pngle_feed(pngle, buf, remain + n);

        if (fed < 0)
        {
            ESP_LOGE(__FUNCTION__, "ERROR; %s", pngle_error(pngle));
            break;
        }

        remain = remain + n - fed;

        if (remain > 0)
        {
            memmove(buf, buf + fed, remain);
        }
    }

    close(fd);

    if (width > pngle->imageWidth)
    {
        _width = pngle->imageWidth;
    }

    if (height > pngle->imageHeight)
    {
        _height = pngle->imageHeight;
    }

    /* 为 RGB565 颜色数组分配内存 */
    uint16_t *colors = calloc(_width * _height, MALLOC_CAP_DMA);

    if (colors == NULL)
    {
        ESP_LOGE(__FUNCTION__, "Failed to allocate memory for colors");
        return ESP_FAIL;
    }

    for(int y = 0; y < _height; y++)
    {
        for(int x = 0;x < _width; x++)
        {
            colors[y * _width + x] = pngle->pixels[y][x];
        }
    }

    /* PPA 硬件缩放 (图片超出屏幕时触发) */
    if (_width > width || _height > height)
    {
        int rot_w, rot_h;
        uint16_t *rotated = ppa_scale_rgb565(colors, _width, _height, &rot_w, &rot_h, width, height);

        if (rotated != NULL)
        {
            if (rotated != colors)
            {
                free(colors);
            }

            colors = rotated;
            _width = rot_w;
            _height = rot_h;
        }
    }

    /* 计算居中绘制的起始坐标 */
    int x_offset = (width - _width) / 2;
    int y_offset = (height  - _height) / 2;
    x_offset = x_offset < 0 ? 0 : x_offset;
    y_offset = y_offset < 0 ? 0 : y_offset;

    pic_phy.multicolor(x_offset, y_offset, _width + x_offset, _height + y_offset,colors);
    
    free(colors);
    pngle_destroy(pngle, width, height);

    endTick = xTaskGetTickCount();
    diffTick = endTick - startTick;
    ESP_LOGI(__FUNCTION__, "elapsed time[ms]:%"PRIu32,diffTick*portTICK_PERIOD_MS);
    return diffTick;
}
