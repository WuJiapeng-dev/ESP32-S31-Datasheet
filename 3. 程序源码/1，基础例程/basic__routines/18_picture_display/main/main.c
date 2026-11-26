/**
 ******************************************************************************
 * @file        main.c
 * @version     V1.0
 * @brief       图片显示实验
 ******************************************************************************
 * @attention   Waiken-Smart 慧勤智远
 * 
 * 实验平台:     慧勤智远 ESP32-S31 开发板
 ******************************************************************************
 */

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs_flash.h"
#include "led.h"
#include "key.h"
#include "lcd.h"
#include "sdmmc.h"
#include "exfuns.h"
#include "text.h"
#include "fonts.h"
#include "piclib.h"
#include <stdio.h>

/**
 * @brief       得到path路径下,目录下文件数量
 * @param       path : 路径
 * @retval      该路径下的有效文件数
 */
uint16_t pic_get_tnum(char *path)
{
    uint8_t res;
    uint16_t rval = 0;
    FF_DIR tdir;                                    /* 临时目录 */
    FILINFO *tfileinfo;                             /* 临时文件信息 */
    tfileinfo = (FILINFO *)malloc(sizeof(FILINFO)); /* 申请内存 */
    res = f_opendir(&tdir, (const TCHAR *)path);    /* 打开目录 */

    if (res == FR_OK && tfileinfo)
    {
        while (1)                                   /* 遍历总的有效文件数 */
        {
            res = f_readdir(&tdir, tfileinfo);      /* 读取目录下的一个文件 */

            if (res != FR_OK || tfileinfo->fname[0] == 0)break; /* 错误了/到末尾了,退出 */
            res = exfuns_file_type(tfileinfo->fname);

            if ((res & 0X0F) != 0X00)               /* 取低四位,看看是不是图片文件 */
            {
                rval++;                             /* 有效文件数加1 */
            }
        }
    }

    free(tfileinfo);                                /* 释放内存 */
    return rval;
}

/**
 * @brief       簇号转扇区号 (FatFs内部函数,用于目录快速定位)
 * @param       fs  : 文件系统指针
 * @param       clst: 簇号
 * @retval      扇区号, 0表示无效
 */
static LBA_t atk_clst2sect(FATFS *fs, DWORD clst)
{
    clst -= 2;                                      /* 簇编号从2开始 */

    if (clst >= fs->n_fatent - 2)
    {
        return 0;                                   /* 无效簇号 */
    }

    return fs->database + (LBA_t)fs->csize * clst;  /* 簇的起始扇区号 */
}

/**
 * @brief       设置目录读写偏移 (FatFs内部函数,用于目录快速定位)
 * @param       dp : 目录对象指针
 * @param       ofs: 偏移量
 * @retval      FR_OK:成功, 其他:错误
 */
FRESULT atk_dir_sdi(FF_DIR *dp, DWORD ofs)
{
    DWORD clst;
    FATFS *fs = dp->obj.fs;

    if (ofs >= (DWORD)((FF_FS_EXFAT && fs->fs_type == FS_EXFAT) ? 0x10000000 : 0x200000) || ofs % 32)
    { 
        return FR_INT_ERR;                     /* 检查偏移和对齐范围 */
    }

    dp->dptr = ofs;                            /* 设置当前偏移 */
    clst = dp->obj.sclust;                     /* 表开始集群 (0:根) */

    if (clst == 0 && fs->fs_type >= FS_FAT32)
    {	
        clst = (DWORD)fs->dirbase;             /* 将集群#0替换为根集群# */

        if (FF_FS_EXFAT)
        {
            dp->obj.stat = 0;
        }
    }

    if (clst == 0)
    {	
        if (ofs / 32 >= fs->n_rootdir)         /* 静态表（FAT 卷的根目录） */
        {
            return FR_INT_ERR;                 /* 索引超出范围 */
        }

        dp->sect = fs->dirbase;

    }
    else
    {   
        dp->sect = atk_clst2sect(fs, clst);    /* 动态表（FAT32/exFAT 卷上的子目录或根目录） */
    }

    dp->clust = clst;                          /* 当前集群# */

    if (dp->sect == 0)
    {
        return FR_INT_ERR;
    }

    dp->sect += ofs / fs->ssize;               /* 目录项的扇区号 */
    dp->dir = fs->win + (ofs % fs->ssize);     /* 指向 win[] 中条目的指针 */

    return FR_OK;
}

/**
 * @brief       程序入口
 * @param       无
 * @retval      无
 */
void app_main(void)
{
    esp_err_t ret;
    FF_DIR picdir;                             /* 图片目录 */
    FILINFO *picfileinfo;                      /* 文件信息 */
    char *pname;                               /* 带路径的文件名 */
    uint16_t totpicnum;                        /* 图片文件数量 */
    uint16_t curindex = 0;                     /* 图片当前序号 */
    uint8_t key = 0;                           /* 键值 */
    uint8_t t;
    uint16_t temp;
    uint32_t *picoffsettbl;                    /* 图片文件offset偏移表 */

    ret = nvs_flash_init();                    /* 初始化NVS */
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND)
    {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ESP_ERROR_CHECK(nvs_flash_init());
    }

    led_init();                                /* LED初始化 */
    key_init();                                /* KEY初始化 */
    lcd_init();                                /* LCD屏初始化 */

    while (sdmmc_init())                       /* 检测不到SD卡 */
    {
        lcd_show_string(30, 110, 200, 16, 16, "SD Card Error!", RED);
        vTaskDelay(pdMS_TO_TICKS(200));
        lcd_fill(30, 110, 239, 126, WHITE);
        vTaskDelay(pdMS_TO_TICKS(200));
    }

    ret = exfuns_init();                       /* 为fatfs申请相关内存 */

    while (fonts_init())                       /* 检查字库 */
    {
        lcd_clear(WHITE);
        lcd_show_string(30, 30, 200, 16, 16, "ESP32-S31", RED);
        
        key = fonts_update_font(30, 50, 16, (uint8_t *)"0:", RED);  /* 更新字库 */

        while (key)             /* 更新失败 */
        {
            lcd_show_string(30, 50, 200, 16, 16, "Font Update Failed!", RED);
            vTaskDelay(pdMS_TO_TICKS(200));
            lcd_fill(20, 50, 200 + 20, 90 + 16, WHITE);
            vTaskDelay(pdMS_TO_TICKS(200));
        }

        lcd_show_string(30, 50, 200, 16, 16, "Font Update Success!   ", RED);
        vTaskDelay(pdMS_TO_TICKS(1000));
        lcd_clear(WHITE); 
    }

    text_show_string(30, 50,  200, 16, "慧勤智远ESP32-S31开发板",16,0, RED);
    text_show_string(30, 70,  200, 16, "图片显示 实验", 16, 0, RED);
    text_show_string(30, 90,  200, 16, "WKS SMART", 16, 0, RED);
    text_show_string(30, 110, 200, 16, "KEY0:NEXT", 16, 0, RED);

    while (f_opendir(&picdir, "0:/PICTURE"))    /* 打开图片文件夹 */
    {
        text_show_string(30, 150, 240, 16, "PICTURE文件夹不存在!", 16, 0, RED);
        vTaskDelay(pdMS_TO_TICKS(200));
        lcd_fill(30, 150, 240, 186, WHITE);
        vTaskDelay(pdMS_TO_TICKS(200));
    }

    totpicnum = pic_get_tnum("0:/PICTURE");     /* 得到总有效文件数 */
    while (totpicnum == 0)                      /* 图片文件为0 */
    {
        text_show_string(30, 150, 240, 16, "没有图片文件!", 16, 0, RED);
        vTaskDelay(pdMS_TO_TICKS(200));
        lcd_fill(30, 150, 240, 186, WHITE);
        vTaskDelay(pdMS_TO_TICKS(200));
    }

    picfileinfo = (FILINFO *)malloc(sizeof(FILINFO));   /* 申请内存 */
    pname = malloc(255 * 2 + 1);                        /* 为带路径的文件名分配内存 */
    picoffsettbl = malloc(4 * totpicnum);               /* 申请4*totpicnum个字节的内存,用于存放图片偏移 */

    while (!picfileinfo || !pname || !picoffsettbl)     /* 内存分配失败 */
    {
        text_show_string(30, 150, 240, 16, "内存分配失败!", 16, 0, RED);
        vTaskDelay(pdMS_TO_TICKS(200));
        lcd_fill(30, 150, 240, 186, WHITE);             /* 清除显示 */
        vTaskDelay(pdMS_TO_TICKS(200));
    }

    /* 记录偏移 */
    ret = f_opendir(&picdir, "0:/PICTURE");             /* 打开目录 */

    if (ret == FR_OK)
    {
        curindex = 0;                                   /* 当前序号为0 */

        while (1)                                       /* 全部遍历一遍 */
        {
            temp = picdir.dptr;                         /* 记录当前dptr偏移 */
            ret = f_readdir(&picdir, picfileinfo);      /* 读取目录下的一个文件 */
            if (ret != FR_OK || picfileinfo->fname[0] == 0) break;  /* 错误了/到末尾了,退出 */

            ret = exfuns_file_type(picfileinfo->fname);

            if ((ret & 0X0F) != 0X00)                   /* 取低四位,看看是不是图片文件 */
            {
                picoffsettbl[curindex] = temp;          /* 记录偏移 */
                curindex++;
            }
        }

        ESP_LOGI("main", "0:/PICTURE pic_num:%d", curindex);
    }

    text_show_string(30, 150, 240, 16, "开始显示...", 16, 0, RED);
    vTaskDelay(pdMS_TO_TICKS(1000));
    piclib_init();                                                              /* 初始化画图 */
    curindex = 0;                                                               /* 从0开始显示 */
    ret = f_opendir(&picdir, (const TCHAR *)"0:/PICTURE");                      /* 打开目录 */

    while (ret == FR_OK)                                                        /* 打开成功 */
    {
        atk_dir_sdi(&picdir, picoffsettbl[curindex]);
        ret = f_readdir(&picdir, picfileinfo);                                  /* 读取目录下的一个文件 */

        if (ret != FR_OK || picfileinfo->fname[0] == 0)
        {
            picdir.dptr = picoffsettbl[curindex];
            ret = f_readdir(&picdir, picfileinfo);                              /* 重新读取目录下的一个文件 */
            
            if (ret != FR_OK || picfileinfo->fname[0] == 0)
            {
                ESP_LOGE(__FUNCTION__, "Read Failed");
                break;                                                          /* 错误了/到末尾了,退出 */
            }
        }

        strcpy((char *)pname, "0:/PICTURE/");                                   /* 拼接路径(目录) */
        strcat((char *)pname, (const char *)picfileinfo->fname);                /* 把文件名接在后面 */
        lcd_clear(BLACK);
        
        piclib_ai_load_picfile(pname, 0, 0, lcddev.width, lcddev.height);       /* 显示图片 */
        text_show_string(2, 2, lcddev.width, 16, (char *)pname, 16, 0, RED);    /* 显示图片名字 */
        t = 0;

        while (1)
        {
            t ++;
            key = key_scan(0);                       /* 扫描按键 */

            if (t > 250) key = KEY0_PRES;            /* 模拟一次按下KEY0 */

            if ((t % 20) == 0)
            {
                led_blink();
            }

            if (key == KEY0_PRES)                    /* 下一个 */
            {
                curindex++;

                if (curindex >= totpicnum)
                {
                    curindex = 0;                    /* 到末尾的时候,自动从头部开始 */
                }

                break;
            }

            vTaskDelay(pdMS_TO_TICKS(10));
        }

        ret = 0;
    }

    free(picfileinfo);    /* 释放内存 */
    free(pname);          /* 释放内存 */
    free(picoffsettbl);   /* 释放内存 */
}
