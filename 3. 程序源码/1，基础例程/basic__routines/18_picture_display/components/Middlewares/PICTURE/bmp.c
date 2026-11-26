/**
 ******************************************************************************
 * @file        bmp.c
 * @version     V1.0
 * @brief       图片编解码-bmp格式 代码
 ******************************************************************************
 * @attention   Waiken-Smart 慧勤智远
 * 
 * 实验平台:     慧勤智远 ESP32-S31 开发板
 ******************************************************************************
 */

#include "bmp.h"
#include "ppa_rotate.h"
#include <fcntl.h>
#include <unistd.h>
#include <stdio.h>

#define SHOW_TIME 1     /* 编解码速度显示功能 */

/**
 * @brief       BMP图片解码
 * @param       filename      : 包含路径的文件名(.bmp等)
 * @param       width, height : 区域大小
 * @retval      操作结果
 *   @arg       0   , 成功
 *   @arg       其他, 错误码
 */
uint8_t bmp_decode(const char *filename, int width, int height)
{
    int fd;
    uint8_t res = 1;
    ssize_t n;

#if SHOW_TIME == 1
    TickType_t startTick, endTick, diffTick;
    startTick = xTaskGetTickCount();
#endif

    /* FatFs路径转VFS路径 */
    char vfs_path[256];
    if (strncmp(filename, "0:", 2) == 0)
        snprintf(vfs_path, sizeof(vfs_path), "/sdcard%s", filename + 2);
    else
        strncpy(vfs_path, filename, sizeof(vfs_path) - 1);

    fd = open(vfs_path, O_RDONLY);
    if (fd < 0)
    {
        ESP_LOGW(__FUNCTION__, "Failed to open file [%s] fd=%d", filename, fd);
        return 1;
    }
    ESP_LOGI(__FUNCTION__, "opened [%s] fd=%d", filename, fd);

    /* 读取BMP位图信息头 */
    BITMAPINFO *hbmp = (BITMAPINFO *)piclib_mem_malloc(sizeof(BITMAPINFO));
    if (hbmp == NULL)
    {
        ESP_LOGE(__FUNCTION__, "Failed to allocate memory for BMP file information");
        close(fd);
        return PIC_MEM_ERR;
    }

    n = read(fd, &hbmp->bmfHeader.bfType, 2);   /* 读取标识"BM" */
    if (n != 2 || hbmp->bmfHeader.bfType != 0x4D42)
    {
        ESP_LOGW(__FUNCTION__, "File is not BMP");
        free(hbmp);
        close(fd);
        return 1;
    }

    read(fd, &hbmp->bmfHeader.bfSize,          4);
    read(fd, &hbmp->bmfHeader.bfReserved1,     2);
    read(fd, &hbmp->bmfHeader.bfReserved2,     2);
    read(fd, &hbmp->bmfHeader.bfOffBits,       4);
    read(fd, &hbmp->bmiHeader.biSize,          4);
    read(fd, &hbmp->bmiHeader.biWidth,         4);
    read(fd, &hbmp->bmiHeader.biHeight,        4);
    read(fd, &hbmp->bmiHeader.biPlanes,        2);
    read(fd, &hbmp->bmiHeader.biBitCount,      2);
    read(fd, &hbmp->bmiHeader.biCompression,   4);
    read(fd, &hbmp->bmiHeader.biSizeImage,     4);
    read(fd, &hbmp->bmiHeader.biXPelsPerMeter, 4);
    read(fd, &hbmp->bmiHeader.biYPelsPerMeter, 4);
    read(fd, &hbmp->bmiHeader.biClrUsed,       4);
    read(fd, &hbmp->bmiHeader.biClrImportant, 4);

    /* 判断BMP图像深度 */
    if (hbmp->bmiHeader.biBitCount == 24 && hbmp->bmiHeader.biCompression == 0)
    {
        /* BMP行填充（如果需要）到4字节边界 */
        uint32_t rowSize = (hbmp->bmiHeader.biWidth * 3 + 3) & ~3;
        int w = hbmp->bmiHeader.biWidth;
        int h = hbmp->bmiHeader.biHeight;

        /* 为 RGB565 颜色数组分配内存 */
        uint16_t *colors = calloc(w * h, MALLOC_CAP_DMA);
        if (colors == NULL)
        {
            ESP_LOGE(__FUNCTION__, "Failed to allocate memory for colors");
            free(hbmp);
            close(fd);
            return PIC_MEM_ERR;
        }

        uint8_t *sdbuffer = (uint8_t *)calloc(3 * w, MALLOC_CAP_DMA);
        if (sdbuffer == NULL)
        {
            ESP_LOGE(__FUNCTION__, "Failed to allocate memory for sdbuffer");
            free(colors);
            free(hbmp);
            close(fd);
            return PIC_MEM_ERR;
        }

        /* 读取像素数据 */
        for (int row = 0; row < h; row++)
        {
            int pos = hbmp->bmfHeader.bfOffBits + (h - 1 - row) * rowSize;
            lseek(fd, pos, SEEK_SET);
            read(fd, sdbuffer, 3 * w);

            for (int col = 0; col < w; col++)
            {
                uint8_t b = sdbuffer[col * 3];
                uint8_t g = sdbuffer[col * 3 + 1];
                uint8_t r = sdbuffer[col * 3 + 2];
                colors[row * w + col] = rgb565(r, g, b);
            }
        }

        /* PPA 硬件缩放 (图片超出屏幕时触发) */
        if (w > width || h > height)
        {
            int rot_w, rot_h;
            uint16_t *rotated = ppa_scale_rgb565(colors, w, h, &rot_w, &rot_h, width, height);

            if (rotated != NULL)
            {
                if (rotated != colors)
                {
                    free(colors);
                }

                colors = rotated;
                w = rot_w;
                h = rot_h;
            }
        }

        /* 计算居中绘制的起始坐标 */
        int x_offset = (width - w) / 2;
        int y_offset = (height - h) / 2;
        x_offset = x_offset < 0 ? 0 : x_offset;
        y_offset = y_offset < 0 ? 0 : y_offset;

        pic_phy.multicolor(x_offset, y_offset, w + x_offset, h + y_offset, colors);
        free(colors);
        free(sdbuffer);
    }

    free(hbmp);
    close(fd);

#if SHOW_TIME == 1
    endTick = xTaskGetTickCount();
    diffTick = endTick - startTick;
    ESP_LOGI(__FUNCTION__, "elapsed time[ms]:%"PRIu32, diffTick * portTICK_PERIOD_MS);
#endif

    return 0;
}

/**
 * @brief       BMP编码函数
 *   @note      将图像源保存为16位格式的BMP文件 RGB565格式.
 *              保存为rgb555格式则需要颜色转换,耗时间比较久,所以保存为565是最快速的办法.
 *
 * @param       filename    : 包含存储路径的文件名(.bmp)
 * @param       image_addr  : 图像源
 * @param       width,height: 区域大小
 * @param       mode        : 保存模式
 *   @arg                     0, 仅仅创建新文件的方式编码;
 *   @arg                     1, 如果之前存在文件,则覆盖之前的文件.如果没有,则创建新的文件; 
 * @retval      操作结果
 *   @arg       0   , 成功
 *   @arg       其他, 错误码
 */
uint8_t bmp_encode(uint8_t *filename, uint16_t *image_addr, uint16_t width, uint16_t height, uint8_t mode)
{
#if SHOW_TIME == 1
    TickType_t startTick, endTick, diffTick;
    startTick = xTaskGetTickCount();
#endif

    int fd = -1;
    uint16_t bmpheadsize;       /* bmp头大小 */
    BITMAPINFO hbmp;            /* bmp头 */
    uint8_t res = 0;
    uint16_t *databuf;          /* 数据缓存区地址 */
    uint16_t pixcnt;            /* 像素计数器 */
    uint16_t bi4width;          /* 水平像素字节数 */
    uint16_t row_index = 0;

    uint16_t *img_addr = (uint16_t *)image_addr;

    if (width == 0 || height == 0) return PIC_WINDOW_ERR;

    /* FatFs路径转VFS路径 */
    char vfs_path[256];
    if (strncmp((const char *)filename, "0:", 2) == 0)
        snprintf(vfs_path, sizeof(vfs_path), "/sdcard%s", (const char *)filename + 2);
    else
        strncpy(vfs_path, (const char *)filename, sizeof(vfs_path) - 1);

    databuf = (uint16_t *)piclib_mem_malloc(2160);
    if (databuf == NULL) return PIC_MEM_ERR;

    bmpheadsize = sizeof(hbmp);
    memset((uint8_t *)&hbmp, 0, sizeof(hbmp));

    hbmp.bmiHeader.biSize        = sizeof(BITMAPINFOHEADER);
    hbmp.bmiHeader.biWidth       = width;
    hbmp.bmiHeader.biHeight      = height;
    hbmp.bmiHeader.biPlanes      = 1;
    hbmp.bmiHeader.biBitCount    = 16;
    hbmp.bmiHeader.biCompression = BI_BITFIELDS;
    hbmp.bmiHeader.biSizeImage   = hbmp.bmiHeader.biHeight * hbmp.bmiHeader.biWidth * hbmp.bmiHeader.biBitCount / 8;

    hbmp.bmfHeader.bfType    = ((uint16_t)'M' << 8) + 'B';
    hbmp.bmfHeader.bfSize    = bmpheadsize + hbmp.bmiHeader.biSizeImage;
    hbmp.bmfHeader.bfOffBits = bmpheadsize;

    hbmp.RGB_MASK[0] = 0X00F800;
    hbmp.RGB_MASK[1] = 0X0007E0;
    hbmp.RGB_MASK[2] = 0X00001F;

    if (mode == 1)
    {
        fd = open(vfs_path, O_RDWR);   /* 尝试打开已有文件 */
    }

    if (mode == 0 || fd < 0)
    {
        fd = open(vfs_path, O_WRONLY | O_CREAT | O_EXCL);  /* 创建新文件 */
    }

    if ((hbmp.bmiHeader.biWidth * 2) % 4)
    {
        bi4width = ((hbmp.bmiHeader.biWidth * 2) / 4 + 1) * 4;
    }
    else
    {
        bi4width = hbmp.bmiHeader.biWidth * 2;
    }

    if (fd >= 0)
    {
        write(fd, (uint8_t *)&hbmp, bmpheadsize);

        for (uint16_t ty = height - 1; hbmp.bmiHeader.biHeight; ty--)
        {
            pixcnt = 0;

            for (uint16_t xpix_index = 0; pixcnt != (bi4width / 2);)
            {     
                if (pixcnt < hbmp.bmiHeader.biWidth)
                {
                    databuf[pixcnt] = img_addr[pixcnt + hbmp.bmiHeader.biWidth * row_index];   
                }
                else
                {
                    databuf[pixcnt] = 0Xffff;
                }

                pixcnt++;
                xpix_index++;
            }
            hbmp.bmiHeader.biHeight--;
            row_index++;
            write(fd, (uint8_t *)databuf, bi4width);
        }
        close(fd);
    }
    else
    {
        res = 1;
    }

#if SHOW_TIME == 1
    endTick = xTaskGetTickCount();
    diffTick = endTick - startTick;
    ESP_LOGI(__FUNCTION__, "elapsed time[ms]:%"PRIu32, diffTick * portTICK_PERIOD_MS);
#endif

    piclib_mem_free(databuf);

    return res;
}
