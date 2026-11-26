/**
 ******************************************************************************
 * @file        gif.c
 * @version     V1.0
 * @brief       图片解码-gif解码 代码
 ******************************************************************************
 * @attention   Waiken-Smart 慧勤智远
 *
 * 实验平台:     慧勤智远 ESP32-S31 开发板
 ******************************************************************************
 */

#include "gif.h"
#include "piclib.h"
#include "key.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <fcntl.h>
#include <unistd.h>
#include <stdio.h>


const uint16_t _aMaskTbl[16] =
{
    0x0000, 0x0001, 0x0003, 0x0007,
    0x000f, 0x001f, 0x003f, 0x007f,
    0x00ff, 0x01ff, 0x03ff, 0x07ff,
    0x0fff, 0x1fff, 0x3fff, 0x7fff,
};

const uint8_t _aInterlaceOffset[] = {8, 8, 4, 2};
const uint8_t _aInterlaceYPos  [] = {0, 4, 2, 1};

uint8_t g_gif_decoding = 0; /* 标记GIF正在解码 */


/**
 * @brief       检测GIF头
 * @param       fd : 文件描述符
 * @retval      判断结果
 *   @arg       0   , 是GIF89a/87a
 *   @arg       其他, 非GIF89a/87a
 */
static uint8_t gif_check_head(int fd)
{
    uint8_t gifversion[6];

    if (read(fd, gifversion, 6) != 6) return 1;

    if ((gifversion[0] != 'G') || (gifversion[1] != 'I') || (gifversion[2] != 'F') ||
        (gifversion[3] != '8') || ((gifversion[4] != '7') && (gifversion[4] != '9')) ||
        (gifversion[5] != 'a'))
    {
        return 2;
    }
    else
    {
        return 0;
    }
}

/**
 * @brief       将RGB888转为RGB565
 * @param       ctb : RGB888颜色数组首地址
 * @retval      RGB565颜色值
 */
static uint16_t gif_getrgb565(uint8_t *ctb)
{
    uint16_t r, g, b;
    r = (ctb[0] >> 3) & 0X1F;
    g = (ctb[1] >> 2) & 0X3F;
    b = (ctb[2] >> 3) & 0X1F;
    return b + (g << 5) + (r << 11);
}

/**
 * @brief       读取颜色表
 * @param       fd        : 文件描述符
 * @param       gif       : GIF信息
 * @param       numcolors: 颜色表大小
 * @retval      操作结果
 *   @arg       0   , 成功
 *   @arg       其他, 错误码
 */
static uint8_t gif_readcolortbl(int fd, gif89a *gif, uint16_t numcolors)
{
    uint8_t rgb[3];
    uint16_t t;

    for (t = 0; t < numcolors; t++)
    {
        if (read(fd, rgb, 3) != 3) return 1;

        gif->colortbl[t] = gif_getrgb565(rgb);
    }

    return 0;
}

/**
 * @brief       得到逻辑屏幕描述,图像尺寸等
 * @param       fd  : 文件描述符
 * @param       gif : GIF信息
 * @retval      操作结果
 *   @arg       0   , 成功
 *   @arg       其他, 错误码
 */
uint8_t gif_getinfo(int fd, gif89a *gif)
{
    if (read(fd, (uint8_t *)&gif->gifLSD, 7) != 7) return 1;

    if (gif->gifLSD.flag & 0x80)    /* 存在全局颜色表 */
    {
        gif->numcolors = 2 << (gif->gifLSD.flag & 0x07);

        if (gif_readcolortbl(fd, gif, gif->numcolors))
        {
            return 1;
        }
    }

    return 0;
}

/**
 * @brief       保存全局颜色表
 * @param       gif      : GIF信息
 * @retval      无
 */
static void gif_savegctbl(gif89a *gif)
{
    uint16_t i = 0;

    for (i = 0; i < 256; i++)
    {
        gif->bkpcolortbl[i] = gif->colortbl[i];
    }
}

/**
 * @brief       恢复全局颜色表
 * @param       gif      : GIF信息
 * @retval      无
 */
static void gif_recovergctbl(gif89a *gif)
{
    uint16_t i = 0;

    for (i = 0; i < 256; i++)
    {
        gif->colortbl[i] = gif->bkpcolortbl[i];
    }
}

/**
 * @brief       初始化LZW相关参数
 * @param       gif      : GIF信息
 * @param       codesize : lzw码长度
 * @retval      无
 */
static void gif_initlzw(gif89a *gif, uint8_t codesize)
{
    memset((uint8_t *)gif->lzw, 0, sizeof(LZW_INFO));
    gif->lzw->SetCodeSize  = codesize;
    gif->lzw->CodeSize     = codesize + 1;
    gif->lzw->ClearCode    = (1 << codesize);
    gif->lzw->EndCode      = (1 << codesize) + 1;
    gif->lzw->MaxCode      = (1 << codesize) + 2;
    gif->lzw->MaxCodeSize  = (1 << codesize) << 1;
    gif->lzw->ReturnClear  = 1;
    gif->lzw->LastByte     = 2;
    gif->lzw->sp           = gif->lzw->aDecompBuffer;
}

/**
 * @brief       读取一个数据块
 * @param       fd      : 文件描述符
 * @param       buf     : 数据缓存区
 * @param       maxnum  : 最大读写数据限制
 * @retval      数据块长度
 */
static uint16_t gif_getdatablock(int fd, uint8_t *buf, uint16_t maxnum)
{
    uint8_t cnt;
    off_t fpos;

    if (read(fd, &cnt, 1) != 1) return 0;

    if (cnt)
    {
        if (buf)
        {
            if (cnt > maxnum)
            {
                fpos = lseek(fd, 0, SEEK_CUR);
                lseek(fd, fpos + cnt, SEEK_SET);
                return cnt;
            }

            if (read(fd, buf, cnt) != cnt) return 0;
        }
        else
        {
            fpos = lseek(fd, 0, SEEK_CUR);
            lseek(fd, fpos + cnt, SEEK_SET);
        }
    }

    return cnt;
}

/**
 * @brief       读取一个扩展块
 *   @note      一个扩展块可以由多个数据块组成
 * @param       fd          : 文件描述符
 * @param       gif         : GIF信息
 * @param       pTransIndex : 透明色表
 * @param       pDisposal   : 处理方法
 * @retval      操作结果
 *   @arg       0   , 成功
 *   @arg       其他, 错误码
 */
static uint8_t gif_readextension(int fd, gif89a *gif, int *pTransIndex, uint8_t *pDisposal)
{
    uint8_t temp;
    uint8_t buf[4];

    if (read(fd, &temp, 1) != 1) return 1;

    switch (temp)
    {
        case GIF_PLAINTEXT:
        case GIF_APPLICATION:
        case GIF_COMMENT:
            while (gif_getdatablock(fd, 0, 256) > 0);
            return 0;

        case GIF_GRAPHICCTL:
            if (gif_getdatablock(fd, buf, 4) != 4) return 1;

            gif->delay = (buf[2] << 8) | buf[1];
            *pDisposal = (buf[0] >> 2) & 0x7;

            if ((buf[0] & 0x1) != 0)*pTransIndex = buf[3];

            if (read(fd, &temp, 1) != 1) return 1;
            if (temp != 0) return 1;

            return 0;
    }

    return 1;
}

/**
 * @brief       从LZW缓存中得到下一个LZW码
 * @param       fd  : 文件描述符
 * @param       gif : GIF信息
 * @retval      操作结果
 */
static int gif_getnextcode(int fd, gif89a *gif)
{
    int i, j, End;
    long Result;

    if (gif->lzw->ReturnClear)
    {
        gif->lzw->ReturnClear = 0;
        return gif->lzw->ClearCode;
    }

    End = gif->lzw->CurBit + gif->lzw->CodeSize;

    if (End >= gif->lzw->LastBit)
    {
        int Count;

        if (gif->lzw->GetDone)return -1;

        gif->lzw->aBuffer[0] = gif->lzw->aBuffer[gif->lzw->LastByte - 2];
        gif->lzw->aBuffer[1] = gif->lzw->aBuffer[gif->lzw->LastByte - 1];

        if ((Count = gif_getdatablock(fd, &gif->lzw->aBuffer[2], 300)) == 0)gif->lzw->GetDone = 1;

        if (Count < 0)return -1;

        gif->lzw->LastByte = 2 + Count;
        gif->lzw->CurBit = (gif->lzw->CurBit - gif->lzw->LastBit) + 16;
        gif->lzw->LastBit = (2 + Count) * 8;
        End = gif->lzw->CurBit + gif->lzw->CodeSize;
    }

    j = End >> 3;
    i = gif->lzw->CurBit >> 3;

    if (i == j)Result = (long)gif->lzw->aBuffer[i];
    else if (i + 1 == j)Result = (long)gif->lzw->aBuffer[i] | ((long)gif->lzw->aBuffer[i + 1] << 8);
    else Result = (long)gif->lzw->aBuffer[i] | ((long)gif->lzw->aBuffer[i + 1] << 8) | ((long)gif->lzw->aBuffer[i + 2] << 16);

    Result = (Result >> (gif->lzw->CurBit & 0x7))&_aMaskTbl[gif->lzw->CodeSize];
    gif->lzw->CurBit += gif->lzw->CodeSize;
    return (int)Result;
}

/**
 * @brief       得到LZW的下一个码
 * @param       fd  : 文件描述符
 * @param       gif : GIF信息
 * @retval      操作结果
 *   @arg       >=0 , 成功
 *   @arg       -1  , 不成功
 *   @arg       -2  , 读到结束符了
 */
static int gif_getnextbyte(int fd, gif89a *gif)
{
    int i, Code, Incode;

    while ((Code = gif_getnextcode(fd, gif)) >= 0)
    {
        if (Code == gif->lzw->ClearCode)
        {
            if (gif->lzw->ClearCode >= (1 << MAX_NUM_LWZ_BITS))return -1;

            memset((uint8_t *)gif->lzw->aCode, 0, sizeof(gif->lzw->aCode));

            for (i = 0; i < gif->lzw->ClearCode; ++i)gif->lzw->aPrefix[i] = i;

            gif->lzw->CodeSize = gif->lzw->SetCodeSize + 1;
            gif->lzw->MaxCodeSize = gif->lzw->ClearCode << 1;
            gif->lzw->MaxCode = gif->lzw->ClearCode + 2;
            gif->lzw->sp = gif->lzw->aDecompBuffer;

            do
            {
                gif->lzw->FirstCode = gif_getnextcode(fd, gif);
            } while (gif->lzw->FirstCode == gif->lzw->ClearCode);

            gif->lzw->OldCode = gif->lzw->FirstCode;
            return gif->lzw->FirstCode;
        }

        if (Code == gif->lzw->EndCode)return -2;

        Incode = Code;

        if (Code >= gif->lzw->MaxCode)
        {
            *(gif->lzw->sp)++ = gif->lzw->FirstCode;
            Code = gif->lzw->OldCode;
        }

        while (Code >= gif->lzw->ClearCode)
        {
            *(gif->lzw->sp)++ = gif->lzw->aPrefix[Code];

            if (Code == gif->lzw->aCode[Code])return Code;

            if ((gif->lzw->sp - gif->lzw->aDecompBuffer) >= sizeof(gif->lzw->aDecompBuffer))return Code;

            Code = gif->lzw->aCode[Code];
        }

        *(gif->lzw->sp)++ = gif->lzw->FirstCode = gif->lzw->aPrefix[Code];

        if ((Code = gif->lzw->MaxCode) < (1 << MAX_NUM_LWZ_BITS))
        {
            gif->lzw->aCode[Code] = gif->lzw->OldCode;
            gif->lzw->aPrefix[Code] = gif->lzw->FirstCode;
            ++gif->lzw->MaxCode;

            if ((gif->lzw->MaxCode >= gif->lzw->MaxCodeSize) && (gif->lzw->MaxCodeSize < (1 << MAX_NUM_LWZ_BITS)))
            {
                gif->lzw->MaxCodeSize <<= 1;
                ++gif->lzw->CodeSize;
            }
        }

        gif->lzw->OldCode = Incode;

        if (gif->lzw->sp > gif->lzw->aDecompBuffer)return *--(gif->lzw->sp);
    }

    return Code;
}

/**
 * @brief       显示GIF图像
 * @param       fd          : 文件描述符
 * @param       gif         : GIF信息
 * @param       x0, y0      : 显示位置
 * @param       Transparency: 透明度索引
 * @param       Disposal    : 处理方式
 * @retval      操作结果
 *   @arg       0 , 成功
 *   @arg       1 , 失败
 */
static uint8_t gif_dispimage(int fd, gif89a *gif, uint16_t x0, uint16_t y0, int Transparency, uint8_t Disposal)
{
    uint8_t lzwlen;
    int Index, OldIndex, XPos, YPos, YCnt, Pass, Interlace, XEnd;
    int Width, Height, Cnt, ColorIndex;
    uint16_t bkcolor;
    uint16_t *pTrans;

    Width = gif->gifISD.width;
    Height = gif->gifISD.height;
    XEnd = Width + x0 - 1;
    bkcolor = gif->colortbl[gif->gifLSD.bkcindex];
    pTrans = (uint16_t *)gif->colortbl;
    if (read(fd, &lzwlen, 1) != 1) return 1;
    gif_initlzw(gif, lzwlen);
    Interlace = gif->gifISD.flag & 0x40;

    for (YCnt = 0, YPos = y0, Pass = 0; YCnt < Height; YCnt++)
    {
        Cnt = 0;
        OldIndex = -1;

        for (XPos = x0; XPos <= XEnd; XPos++)
        {
            if (gif->lzw->sp > gif->lzw->aDecompBuffer)
            {
                Index = *--(gif->lzw->sp);
            }
            else
            {
                Index = gif_getnextbyte(fd, gif);
            }

            if (Index == -2)return 0;

            if ((Index < 0) || (Index >= gif->numcolors))
            {
                return 1;
            }

            if ((Index == OldIndex) && (XPos <= XEnd))
            {
                Cnt++;
            }
            else
            {
                if (Cnt)
                {
                    if (OldIndex != Transparency)
                    {
                        pic_phy.draw_hline(XPos - Cnt - 1, YPos, Cnt + 1, *(pTrans + OldIndex));
                    }
                    else if (Disposal == 2)
                    {
                        pic_phy.draw_hline(XPos - Cnt - 1, YPos, Cnt + 1, bkcolor);
                    }

                    Cnt = 0;
                }
                else
                {
                    if (OldIndex >= 0)
                    {
                        if (OldIndex != Transparency)
                        {
                            pic_phy.draw_point(XPos - 1, YPos, *(pTrans + OldIndex));
                        }
                        else if (Disposal == 2)
                        {
                            pic_phy.draw_point(XPos - 1, YPos, bkcolor);
                        }
                    }
                }
            }

            OldIndex = Index;
        }

        if ((OldIndex != Transparency) || (Disposal == 2))
        {
            if (OldIndex != Transparency)ColorIndex = *(pTrans + OldIndex);
            else ColorIndex = bkcolor;

            if (Cnt)
            {
                pic_phy.draw_hline(XPos - Cnt - 1, YPos, Cnt + 1, ColorIndex);
            }
            else
            {
                pic_phy.draw_point(XEnd, YPos, ColorIndex);
            }
        }

        if (Interlace)
        {
            YPos += _aInterlaceOffset[Pass];

            if ((YPos - y0) >= Height)
            {
                ++Pass;
                YPos = _aInterlaceYPos[Pass] + y0;
            }
        }
        else
        {
            YPos++;
        }
    }

    return 0;
}

/**
 * @brief       恢复成背景色
 * @param       x, y     : 坐标
 * @param       gif      : GIF信息
 * @param       pimge    : 图像描述块信息
 * @retval      无
 */
static void gif_clear2bkcolor(uint16_t x, uint16_t y, gif89a *gif, ImageScreenDescriptor pimge)
{
    uint16_t x0, y0, x1, y1;
    uint16_t color = gif->colortbl[gif->gifLSD.bkcindex];

    if (pimge.width == 0 || pimge.height == 0)return;

    if (gif->gifISD.yoff > pimge.yoff)
    {
        x0 = x + pimge.xoff;
        y0 = y + pimge.yoff;
        x1 = x + pimge.xoff + pimge.width - 1;;
        y1 = y + gif->gifISD.yoff - 1;

        if (x0 < x1 && y0 < y1 && x1 < 320 && y1 < 320)
        {
            pic_phy.fill(x0, y0, x1, y1, color);
        }
    }

    if (gif->gifISD.xoff > pimge.xoff)
    {
        x0 = x + pimge.xoff;
        y0 = y + pimge.yoff;
        x1 = x + gif->gifISD.xoff - 1;;
        y1 = y + pimge.yoff + pimge.height - 1;

        if (x0 < x1 && y0 < y1 && x1 < 320 && y1 < 320)
        {
            pic_phy.fill(x0, y0, x1, y1, color);
        }
    }

    if ((gif->gifISD.yoff + gif->gifISD.height) < (pimge.yoff + pimge.height))
    {
        x0 = x + pimge.xoff;
        y0 = y + gif->gifISD.yoff + gif->gifISD.height - 1;
        x1 = x + pimge.xoff + pimge.width - 1;;
        y1 = y + pimge.yoff + pimge.height - 1;

        if (x0 < x1 && y0 < y1 && x1 < 320 && y1 < 320)
        {
            pic_phy.fill(x0, y0, x1, y1, color);
        }
    }

    if ((gif->gifISD.xoff + gif->gifISD.width) < (pimge.xoff + pimge.width))
    {
        x0 = x + gif->gifISD.xoff + gif->gifISD.width - 1;
        y0 = y + pimge.yoff;
        x1 = x + pimge.xoff + pimge.width - 1;;
        y1 = y + pimge.yoff + pimge.height - 1;

        if (x0 < x1 && y0 < y1 && x1 < 320 && y1 < 320)
        {
            pic_phy.fill(x0, y0, x1, y1, color);
        }
    }
}

/**
 * @brief       画GIF图像的一帧
 * @param       fd      : 文件描述符
 * @param       gif     : GIF信息
 * @param       x0, y0  : 开始显示的坐标
 * @retval      操作结果
 *   @arg       0   , 成功
 *   @arg       2   , GIF播放完毕
 *   @arg       其他, 错误码
 */
static uint8_t gif_drawimage(int fd, gif89a *gif, uint16_t x0, uint16_t y0)
{
    uint8_t res, temp;
    uint16_t numcolors;
    ImageScreenDescriptor previmg;

    uint8_t Disposal = 0;
    int TransIndex;
    uint8_t Introducer;
    off_t fpos;
    TransIndex = -1;

    do
    {
        if (read(fd, &Introducer, 1) != 1) return 1;

        switch (Introducer)
        {
            case GIF_INTRO_IMAGE:
                previmg.xoff = gif->gifISD.xoff;
                previmg.yoff = gif->gifISD.yoff;
                previmg.width = gif->gifISD.width;
                previmg.height = gif->gifISD.height;

                if (read(fd, (uint8_t *)&gif->gifISD, 9) != 9) return 1;

                if (gif->gifISD.flag & 0x80)
                {
                    gif_savegctbl(gif);
                    numcolors = 2 << (gif->gifISD.flag & 0X07);

                    if (gif_readcolortbl(fd, gif, numcolors))return 1;
                }

                if (Disposal == 2)gif_clear2bkcolor(x0, y0, gif, previmg);

                gif_dispimage(fd, gif, x0 + gif->gifISD.xoff, y0 + gif->gifISD.yoff, TransIndex, Disposal);

                while (1)
                {
                    if (read(fd, &temp, 1) != 1) break;
                    if (temp == 0)break;

                    fpos = lseek(fd, 0, SEEK_CUR);

                    if (lseek(fd, fpos + temp, SEEK_SET) < 0)break;
                }

                if (temp != 0)return 1;

                return 0;

            case GIF_INTRO_TERMINATOR:
                return 2;

            case GIF_INTRO_EXTENSION:
                res = gif_readextension(fd, gif, &TransIndex, &Disposal);

                if (res)return 1;

                break;

            default:
                return 1;
        }
    } while (Introducer != GIF_INTRO_TERMINATOR);

    return 0;
}

/**
 * @brief       退出当前解码
 */
void gif_quit(void)
{
    g_gif_decoding = 0;
}

/**
 * @brief       解码一个gif文件
 *   @note      本函数不能显示尺寸大与给定尺寸的gif图片!!!
 * @param       filename : 包含路径的文件名(.gif)
 * @param       x, y     : 开始显示的坐标
 * @param       width    : 显示宽度
 * @param       height   : 显示高度
 * @retval      操作结果
 *   @arg       0   , 成功
 *   @arg       其他, 错误码
 */
uint8_t gif_decode(const char *filename, uint16_t x, uint16_t y, uint16_t width, uint16_t height)
{
    uint8_t res = 0;
    uint16_t dtime = 0;
    int fd;
    gif89a *mygif89a;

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

    mygif89a = (gif89a *)piclib_mem_malloc(sizeof(gif89a));
    if (mygif89a == NULL)
    {
        close(fd);
        return PIC_MEM_ERR;
    }

    mygif89a->lzw = (LZW_INFO *)piclib_mem_malloc(sizeof(LZW_INFO));
    if (mygif89a->lzw == NULL)
    {
        piclib_mem_free(mygif89a);
        close(fd);
        return PIC_MEM_ERR;
    }

    if (gif_check_head(fd))res = PIC_FORMAT_ERR;

    if (gif_getinfo(fd, mygif89a))res = PIC_FORMAT_ERR;

    if (mygif89a->gifLSD.width > width || mygif89a->gifLSD.height > height)res = PIC_SIZE_ERR;
    else
    {
        x = (width - mygif89a->gifLSD.width) / 2 + x;
        y = (height - mygif89a->gifLSD.height) / 2 + y;
    }

    g_gif_decoding = 1;

    while (g_gif_decoding && res == 0)
    {
        res = gif_drawimage(fd, mygif89a, x, y);

        if (mygif89a->gifISD.flag & 0x80)gif_recovergctbl(mygif89a);

        if (mygif89a->delay)
        {
            dtime = mygif89a->delay;
        }
        else
        {
            dtime = 10;
        }

        while (dtime-- && g_gif_decoding)
        {
            vTaskDelay(pdMS_TO_TICKS(10));

            if (key_scan(0))
            {
                g_gif_decoding = 0;
                break;
            }
        }

        if (res == 2)
        {
            break;
        }
    }

    close(fd);
    piclib_mem_free(mygif89a->lzw);
    piclib_mem_free(mygif89a);
    return res;
}
