/**
 ******************************************************************************
 * @file        audioplay.c
 * @version     V1.0
 * @brief       音乐播放器应用层
 ******************************************************************************
 * @attention   Waiken-Smart 慧勤智远
 *
 * 实验平台:     慧勤智远 ESP32-S31 开发板
 ******************************************************************************
 */

#include "audioplay.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "led.h"
#include <string.h>
#include <stdlib.h>
#include <stdio.h>

__audiodev g_audiodev;

/**
 * @brief       开启音频播放(status=播放中 + I2S TX启动)
 * @param       无
 * @retval      无
 */
void audio_start(void)
{
    g_audiodev.status = 3 << 0;
    i2s_trx_start();
}

/**
 * @brief       停止音频播放(status=停止 + I2S TX关闭)
 * @param       无
 * @retval      无
 */
void audio_stop(void)
{
    g_audiodev.status = 0;
    i2s_trx_stop();
}

/**
 * @brief       统计指定路径下的 WAV 文件数量
 * @param       path : 目录路径(如 "0:/MUSIC")
 * @retval      文件数量
 */
uint16_t audio_get_tnum(uint8_t *path)
{
    uint8_t res;
    uint16_t rval = 0;
    FF_DIR tdir;
    FILINFO *tfileinfo;

    tfileinfo = (FILINFO*)malloc(sizeof(FILINFO));

    res = f_opendir(&tdir, (const TCHAR*)path);

    if ((res == FR_OK) && tfileinfo)
    {
        while (1)
        {
            res = f_readdir(&tdir, tfileinfo);

            if ((res != FR_OK) || (tfileinfo->fname[0] == 0))
            {
                break;
            }

            res = exfuns_file_type(tfileinfo->fname);

            if ((res & 0xF0) == 0x40)
            {
                rval++;
            }
        }
    }

    free(tfileinfo);

    return rval;
}

/**
 * @brief       显示曲目索引(x=30,y=230, 宽度限 240)
 * @param       index : 当前序号(从 1 开始)
 * @param       total : 总曲目数
 * @retval      无
 */
void audio_index_show(uint16_t index, uint16_t total)
{
    lcd_show_num(30 + 0, 230, index, 3, 16, RED);
    lcd_show_char(30 + 24, 230, '/', 16, 0, RED);
    lcd_show_num(30 + 32, 230, total, 3, 16, RED);
}

/**
 * @brief       显示播放时间(x=30,y=210)和比特率(x=140)
 * @param       totsec  : 歌曲总时长(秒)
 * @param       cursec  : 当前播放位置(秒)
 * @param       bitrate : 比特率(bps)
 * @retval      无
 */
void audio_msg_show(uint32_t totsec, uint32_t cursec, uint32_t bitrate)
{
    static uint16_t playtime = 0xFFFF;

    if (playtime != cursec)
    {
        playtime = cursec;

        lcd_show_xnum(30, 210, playtime / 60, 2, 16, 0X80, RED);
        lcd_show_char(30 + 16, 210, ':', 16, 0, RED);
        lcd_show_xnum(30 + 24, 210, playtime % 60, 2, 16, 0X80, RED);
        lcd_show_char(30 + 40, 210, '/', 16, 0, RED);

        lcd_show_xnum(30 + 48, 210, totsec / 60, 2, 16, 0X80, RED);
        lcd_show_char(30 + 64, 210, ':', 16, 0, RED);
        lcd_show_xnum(30 + 72, 210, totsec % 60, 2, 16, 0X80, RED);

        lcd_show_num(140, 210, bitrate / 1000, 4, 16, RED);
        lcd_show_string(172, 210, 64, 16, 16, "Kbps", RED);
    }
}

static LBA_t fatfs_clst2sect(FATFS* fs, DWORD clst)
{
    clst -= 2;

    if (clst >= fs->n_fatent - 2)
    {
        return 0;
    }

    return fs->database + (LBA_t)fs->csize * clst;
}

FRESULT fatfs_dir_seek(FF_DIR* dp, DWORD ofs)
{
    DWORD clst;
    FATFS *fs = dp->obj.fs;

    if (ofs >= (DWORD)((FF_FS_EXFAT && fs->fs_type == FS_EXFAT) ? 0x10000000 : 0x200000) || ofs % 32)
    {
        return FR_INT_ERR;
    }

    dp->dptr = ofs;
    clst = dp->obj.sclust;

    if (clst == 0 && fs->fs_type >= FS_FAT32)
    {
        clst = (DWORD)fs->dirbase;

        if (FF_FS_EXFAT)
        {
            dp->obj.stat = 0;
        }
    }

    if (clst == 0)
    {
        if (ofs / 32 >= fs->n_rootdir)
        {
            return FR_INT_ERR;
        }

        dp->sect = fs->dirbase;
    }
    else
    {
        dp->sect = fatfs_clst2sect(fs, clst);
    }

    dp->clust = clst;

    if (dp->sect == 0)
    {
        return FR_INT_ERR;
    }

    dp->sect += ofs / fs->ssize;
    dp->dir = fs->win + (ofs % fs->ssize);

    return FR_OK;
}

/**
 * @brief       遍历 "0:/MUSIC" 目录循环播放, KEY0 切歌, 不支持格式自动跳过
 * @param       无
 * @retval      无
 */
void audio_play(void)
{
    uint8_t res;
    FF_DIR wavdir;
    FILINFO *wavfileinfo;
    uint8_t *pname;
    uint16_t totwavnum;
    uint16_t curindex;
    uint8_t key;
    uint32_t temp;
    uint32_t *wavoffsettbl;

    while (f_opendir(&wavdir, "0:/MUSIC"))
    {
        text_show_string(30, 150, 200, 16, "MUSIC文件夹错误!", 16, 0, BLUE);
        vTaskDelay(pdMS_TO_TICKS(200));
        lcd_fill(30, 150, 239, 206, WHITE);
        vTaskDelay(pdMS_TO_TICKS(200));
    }

    totwavnum = audio_get_tnum((uint8_t *)"0:/MUSIC");

    while (totwavnum == 0)
    {
        text_show_string(30, 150, 200, 16, "没有音频文件!", 16, 0, BLUE);
        vTaskDelay(pdMS_TO_TICKS(200));
        lcd_fill(30, 150, 239, 206, WHITE);
        vTaskDelay(pdMS_TO_TICKS(200));
    }

    wavfileinfo = (FILINFO*)malloc(sizeof(FILINFO));
    pname = malloc(255 * 2 + 1);
    wavoffsettbl = malloc(4 * totwavnum);

    while (!wavfileinfo || !pname || !wavoffsettbl)
    {
        text_show_string(30, 150, 200, 16, "内存分配失败!", 16, 0, BLUE);
        vTaskDelay(pdMS_TO_TICKS(200));
        lcd_fill(30, 150, 239, 206, WHITE);
        vTaskDelay(pdMS_TO_TICKS(200));
    }

    res = f_opendir(&wavdir, "0:/MUSIC");

    if (res == FR_OK)
    {
        curindex = 0;

        while (1)
        {
            temp = wavdir.dptr;
            res = f_readdir(&wavdir, wavfileinfo);

            if ((res != FR_OK) || (wavfileinfo->fname[0] == 0))
            {
                break;
            }

            res = exfuns_file_type(wavfileinfo->fname);

            if ((res & 0xF0) == 0x40)
            {
                wavoffsettbl[curindex] = temp;
                curindex++;
            }
        }
    }

    curindex = 0;
    res = f_opendir(&wavdir, (const TCHAR*)"0:/MUSIC");

    while (res == FR_OK)
    {
        fatfs_dir_seek(&wavdir, wavoffsettbl[curindex]);
        res = f_readdir(&wavdir, wavfileinfo);

        if ((res != FR_OK) || (wavfileinfo->fname[0] == 0))
        {
            break;
        }

        strcpy((char *)pname, "0:/MUSIC/");
        strcat((char *)pname, (const char *)wavfileinfo->fname);
        lcd_fill(30, 150, 239, 216, WHITE);
        audio_index_show(curindex + 1, totwavnum);
        text_show_string(30, 150, 200, 16, (char *)wavfileinfo->fname, 16, 0, BLUE);
        key = audio_play_song(pname);

        if (key == KEY0_PRES)
        {
            curindex++;

            if (curindex >= totwavnum)
            {
                curindex = 0;
            }
        }
        else
        {
            break;
        }
    }

    free(wavfileinfo);
    free(pname);
    free(wavoffsettbl);
}

/**
 * @brief       播放指定音频文件(按扩展名分发, 目前仅支持 WAV)
 * @param       fname : 文件路径
 * @retval      KEY0_PRES: 切歌/循环; 0xFF: 跳过不支持的格式
 */
uint8_t audio_play_song(uint8_t *fname)
{
    return wav_play_song(fname);
}
