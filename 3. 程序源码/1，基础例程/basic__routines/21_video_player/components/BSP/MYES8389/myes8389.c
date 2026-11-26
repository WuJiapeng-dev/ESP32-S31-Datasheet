/**
 ******************************************************************************
 * @file        myes8389.c
 * @version     V1.0
 * @brief       ES8389 codec 驱动
 ******************************************************************************
 * @attention   Waiken-Smart 慧勤智远
 *
 * 实验平台:     慧勤智远 ESP32-S31 开发板
 ******************************************************************************
 */

#include <assert.h>
#include "myes8389.h"
#include "myi2s.h"
#include "driver/i2c_master.h"
#include "driver/gpio.h"
#include "esp_log.h"
#include "esp_err.h"
#include "esp_codec_dev_defaults.h"
#include "esp_codec_dev.h"

const char* es8389_tag = "es8389";

static esp_codec_dev_handle_t s_codec_dev = NULL;       /* codec设备句柄 */

/**
 * @brief       以指定采样率/位宽打开 codec 设备
 * @param       sample_rate : 采样率(Hz)
 * @param       bits        : 位宽(16/24)
 * @retval      0: 成功; 1: 失败
 */
static uint8_t es8389_dev_open(uint32_t sample_rate, uint16_t bits)
{
    esp_codec_dev_sample_info_t sample_cfg = {
        .bits_per_sample = bits,                    /* 采样位宽(bit) */
        .channel         = ES8389_CHANNELS,         /* 声道数 */
        .channel_mask    = 0x03,                    /* 声道掩码: 左右声道 */
        .sample_rate     = sample_rate,             /* 采样率(Hz) */
        .mclk_multiple   = 256,                     /* MCLK = 256 × 采样率 */
    };

    if (esp_codec_dev_open(s_codec_dev, &sample_cfg) != ESP_CODEC_DEV_OK)
    {
        ESP_LOGE(es8389_tag, "Open codec device failed(%lu Hz, %u bit)", (unsigned long)sample_rate, bits);
        return 1;
    }

    return 0;
}

/**
 * @brief       ES8389 初始化(I2C 400kHz → codec → esp_codec_dev → 开功放)
 * @param       无
 * @retval      0: 成功; 1: 失败
 */
uint8_t myes8389_init(void)
{
    i2c_master_bus_config_t i2c_mst_cfg = {
        .i2c_port                     = ES8389_IIC_NUM_PORT,       /* I2C端口号 */
        .sda_io_num                   = ES8389_IIC_SDA_GPIO_PIN,   /* SDA引脚 */
        .scl_io_num                   = ES8389_IIC_SCL_GPIO_PIN,   /* SCL引脚 */
        .clk_source                   = I2C_CLK_SRC_DEFAULT,       /* I2C时钟源 */
        .glitch_ignore_cnt            = 7,                         /* 毛刺滤波周期数 */
        .flags.enable_internal_pullup = true,                      /* 使能内部上拉 */
    };
    i2c_master_bus_handle_t i2c_bus_handle = NULL;                 /* I2C主机总线句柄 */
    ESP_ERROR_CHECK(i2c_new_master_bus(&i2c_mst_cfg, &i2c_bus_handle));

    audio_codec_i2c_cfg_t i2c_cfg = {
        .addr           = ES8389_CODEC_DEFAULT_ADDR,               /* ES8389从机地址 */
        .bus_handle     = i2c_bus_handle,                          /* I2C总线句柄 */
        .clock_speed_hz = 400 * 1000,                              /* I2C时钟频率 400kHz */
    };
    const audio_codec_ctrl_if_t *ctrl_if = audio_codec_new_i2c_ctrl(&i2c_cfg);   /* I2C寄存器读写接口 */
    assert(ctrl_if);

    audio_codec_i2s_cfg_t i2s_cfg = {
        .port      = 0,                                            /* I2S端口号 */
        .rx_handle = NULL,                                         /* 接收通道句柄(仅播放, 未使用) */
        .tx_handle = tx_handle,                                    /* 发送通道句柄 */
        .clk_src   = 0,                                            /* I2S时钟源: 默认 */
    };
    const audio_codec_data_if_t *data_if = audio_codec_new_i2s_data(&i2s_cfg);   /* I2S音频数据接口 */
    assert(data_if);

    const audio_codec_gpio_if_t *gpio_if = audio_codec_new_gpio();               /* GPIO控制接口(功放使能等) */
    assert(gpio_if);
    es8389_codec_cfg_t es8389_cfg = {
        .ctrl_if = ctrl_if,                          /* 控制接口(I2C寄存器读写) */
        .gpio_if = gpio_if,                          /* GPIO控制接口 */
        .sys_cfg = {
            .is_master = false,                      /* 从模式: I2S时钟由ESP32提供 */
            .no_mclk   = true,                       /* 不使用MCLK引脚 */
        },
        .dac_cfg = {
            .ref_enable = true,                      /* 匹配 coeff 表 Ratio64 行 */
        },
        .pa_cfg = {
            .pa_pin        = -1,                     /* PA 由本驱动手动控制 */
            .pa_active_low = false,                  /* PA 高电平有效 */
            .hw_gain = {
                .pa_voltage        = 5.0,            /* PA供电电压(V) */
                .codec_dac_voltage = 3.3,            /* DAC供电电压(V) */
                .pa_gain           = 6.0,            /* PA增益(dB) */
            },
        },
    };
    const audio_codec_if_t *es8389_if = es8389_codec_new(&es8389_cfg);  /* ES8389芯片接口 */
    assert(es8389_if);

    esp_codec_dev_cfg_t dev_cfg = {
        .dev_type = ESP_CODEC_DEV_TYPE_OUT,          /* 设备类型: 输出(播放) */
        .codec_if = es8389_if,                       /* codec芯片控制接口 */
        .data_if  = data_if,                         /* 音频数据接口 */
    };
    s_codec_dev = esp_codec_dev_new(&dev_cfg);
    assert(s_codec_dev);

    if (es8389_dev_open(ES8389_SAMPLE_RATE, ES8389_BITS_PER_SAMPLE) != 0)
    {
        return 1;
    }

    if (esp_codec_dev_set_out_vol(s_codec_dev, ES8389_DEFAULT_VOLUME) != ESP_CODEC_DEV_OK)
    {
        ESP_LOGE(es8389_tag, "set output volume failed");
        return 1;
    }

    /* 开启功放 */
    gpio_config_t pa_cfg = {
        .pin_bit_mask = (1ULL << PA_CTRL_GPIO_PIN),   /* PA控制引脚位掩码 */
        .mode         = GPIO_MODE_OUTPUT,             /* 输出模式 */
        .pull_up_en   = GPIO_PULLUP_DISABLE,          /* 禁用内部上拉 */
        .pull_down_en = GPIO_PULLDOWN_DISABLE,        /* 禁用内部下拉 */
        .intr_type    = GPIO_INTR_DISABLE,            /* 禁用中断 */
    };
    gpio_config(&pa_cfg);
    gpio_set_level(PA_CTRL_GPIO_PIN, 1);

    return 0;
}

/**
 * @brief       重新配置采样率(每首歌开始前 close+open 同步更新 I2S 时钟和 codec 系数)
 * @param       sample_rate      : 采样率(Hz)
 * @param       bits_per_sample  : 位宽(16/24)
 * @retval      0: 成功; 1: 不支持的采样率
 */
uint8_t myes8389_set_fs(uint32_t sample_rate, uint16_t bits_per_sample)
{
    esp_codec_dev_close(s_codec_dev);

    if (es8389_dev_open(sample_rate, bits_per_sample) != 0)
    {
        es8389_dev_open(ES8389_SAMPLE_RATE, ES8389_BITS_PER_SAMPLE);
        return 1;
    }

    return 0;
}

/**
 * @brief       设置输出音量
 * @param       volume : 0~100, 内部映射到 DAC 增益
 * @retval      无
 */
void myes8389_set_vol(int volume)
{
    esp_codec_dev_set_out_vol(s_codec_dev, volume);
}
