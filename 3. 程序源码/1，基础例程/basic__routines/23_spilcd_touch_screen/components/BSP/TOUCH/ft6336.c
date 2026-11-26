/**
 ******************************************************************************
 * @file        ft6336.c
 * @version     V1.0
 * @brief       FT6336电容触摸屏驱动代码

 ******************************************************************************
 * @attention   Waiken-Smart 慧勤智远
 *
 * 实验平台:     慧勤智远 ESP32-S31 开发板
 ******************************************************************************
 */

#include "ft6336.h"
#include "touch.h"
#include "myiic.h"
#include "string.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define FT6336_RD_ERR_MAX   5       /* I2C连续读失败5次就强制松开 */

const char *ft6336_tag = "ft6336";
i2c_master_dev_handle_t ft6336_handle = NULL;

/**
 * @brief       向ft6336写入数据
 * @param       reg : 寄存器地址(8位)
 * @param       buf : 数据缓存区
 * @param       len : 写数据长度
 * @retval      ESP_OK:成功; 其它:失败
 */
esp_err_t ft6336_wr_reg(uint8_t reg, uint8_t *buf, uint8_t len)
{
    uint8_t wr_buf[8];              /* 1字节寄存器地址 + 最多7字节数据 */

    if (len > sizeof(wr_buf) - 1)   /* 超长直接报错 */
    {
        return ESP_ERR_INVALID_ARG;
    }

    wr_buf[0] = reg;
    memcpy(wr_buf + 1, buf, len);

    return i2c_master_transmit(ft6336_handle, wr_buf, 1 + len, FT6336_I2C_TIMEOUT_MS);
}

/**
 * @brief       从ft6336读出数据
 * @param       reg : 寄存器地址(8位)
 * @param       buf : 数据缓存区
 * @param       len : 读数据长度
 * @retval      ESP_OK:成功; 其它:失败
 */
esp_err_t ft6336_rd_reg(uint8_t reg, uint8_t *buf, uint8_t len)
{
    return i2c_master_transmit_receive(ft6336_handle, &reg, 1, buf, len, FT6336_I2C_TIMEOUT_MS);
}

/**
 * @brief       向ft6336写入一个字节(寄存器地址+数据)
 * @param       reg   : 寄存器地址(8位)
 * @param       value : 写入的数据
 * @retval      ESP_OK:成功; 其它:失败
 */
static esp_err_t ft6336_write_byte(uint8_t reg, uint8_t value)
{
    return ft6336_wr_reg(reg, &value, 1);
}

/**
 * @brief       读取ft6336芯片ID
 * @param       id : 读到的芯片ID
 * @retval      ESP_OK:成功; 其它:失败
 */
esp_err_t ft6336_read_id(uint8_t *id)
{
    esp_err_t ret;
    uint8_t reg = FT6336_CHIP_ID_REG;
    i2c_master_dev_handle_t temp_handle = NULL;
    i2c_device_config_t i2c_dev_conf = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .scl_speed_hz    = IIC_SPEED_CLK,
        .device_address  = FT6336_DEV_ADDR,
    };

    ret = i2c_master_bus_add_device(bus_handle, &i2c_dev_conf, &temp_handle);
    if (ret != ESP_OK)
    {
        return ret;
    }

    ret = i2c_master_transmit_receive(temp_handle, &reg, 1, id, 1, FT6336_I2C_TIMEOUT_MS);

    i2c_master_bus_rm_device(temp_handle);      /* 临时设备用完就删 */

    return ret;
}

/**
 * @brief       初始化ft6336触摸屏
 * @param       无
 * @retval      ESP_OK:初始化成功; ESP_FAIL:初始化失败
 */
esp_err_t ft6336_init(void)
{
    uint8_t id = 0;

    if (bus_handle == NULL)
    {
        ESP_ERROR_CHECK(myiic_init());
    }

    i2c_device_config_t ft6336_i2c_dev_conf = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .scl_speed_hz    = IIC_SPEED_CLK,
        .device_address  = FT6336_DEV_ADDR,
    };
    ESP_ERROR_CHECK(i2c_master_bus_add_device(bus_handle, &ft6336_i2c_dev_conf, &ft6336_handle));

    /* RST配成输出, INT配成输入 */
    gpio_config_t gpio_init_struct = {0};
    gpio_init_struct.intr_type    = GPIO_INTR_DISABLE;
    gpio_init_struct.mode         = GPIO_MODE_OUTPUT;
    gpio_init_struct.pull_up_en   = GPIO_PULLUP_ENABLE;
    gpio_init_struct.pull_down_en = GPIO_PULLDOWN_DISABLE;
    gpio_init_struct.pin_bit_mask = 1ull << FT6336_RST_GPIO_PIN;
    gpio_config(&gpio_init_struct);

    gpio_init_struct.mode         = GPIO_MODE_INPUT;
    gpio_init_struct.pin_bit_mask = 1ull << FT6336_INT_GPIO_PIN;
    gpio_config(&gpio_init_struct);

    FT_RST(0);
    vTaskDelay(pdMS_TO_TICKS(10));
    FT_RST(1);
    vTaskDelay(pdMS_TO_TICKS(300));             /* 复位后等300ms */

    if ((ft6336_rd_reg(FT6336_CHIP_ID_REG, &id, 1) != ESP_OK) || (id != FT6336_CHIP_ID))
    {
        ESP_LOGE(ft6336_tag, "CTP ID check failed: 0x%02X", id);
        i2c_master_bus_rm_device(ft6336_handle);
        ft6336_handle = NULL;
        return ESP_FAIL;
    }
    ESP_LOGI(ft6336_tag, "CTP:FT6336 (ID:0x%02X)", id);

    /* 正常模式, 并一直保持Active */
    ft6336_write_byte(FT6336_DEVICE_MODE_REG, 0x00);
    ft6336_write_byte(FT6336_CTRL_REG, 0x00);

    return ESP_OK;
}

/**
 * @brief       扫描触摸屏(采用轮询方式)
 * @param       mode : 电容屏未用到此参数, 为了兼容电阻屏
 * @retval      当前触屏状态
 *   @arg       0, 触屏无触摸;
 *   @arg       1, 触屏有触摸;
 */
uint8_t ft6336_scan(uint8_t mode)
{
    uint8_t buf[1 + FT6336_TP_REG_SIZE * FT6336_MAX_TOUCH] = {0};
    uint8_t touches = 0;
    uint8_t i, j;
    uint8_t best;
    uint8_t event;
    uint16_t raw_x, raw_y, x, y;
    uint16_t sta = 0;
    uint8_t used = 0;               /* 已经用掉的触点下标 */
    uint8_t *pt = NULL;
    uint16_t prev_x[FT6336_MAX_TOUCH];
    uint16_t prev_y[FT6336_MAX_TOUCH];
    uint8_t prev_sta = tp_dev.sta & ((1u << FT6336_MAX_TOUCH) - 1);
    int32_t dx, dy, dist, best_dist;
    static uint8_t t = 0;           /* 空闲时隔10次扫一次, 省CPU */
    static uint8_t rd_err_cnt = 0;  /* I2C连续读失败次数 */

    (void)mode;

    /* 记下上一帧的坐标, 用来判断这一帧的点该续到哪个下标 */
    for (i = 0; i < FT6336_MAX_TOUCH; i++)
    {
        prev_x[i] = tp_dev.x[i];
        prev_y[i] = tp_dev.y[i];
    }

    t++;

    if ((t % 10) == 0 || t < 10)
    {
        if (ft6336_rd_reg(FT6336_TD_STATUS_REG, buf, sizeof(buf)) != ESP_OK)
        {
            /* 偶发失败先不动; 连续5次失败就强制松开, 免得卡在按下状态 */
            if (++rd_err_cnt >= FT6336_RD_ERR_MAX)
            {
                rd_err_cnt = 0;
                tp_dev.x[0] = 0xFFFF;
                tp_dev.y[0] = 0xFFFF;
                tp_dev.sta = 0;
            }

            return 0;
        }

        rd_err_cnt = 0;

        if (buf[0] != 0xFF)         /* 全1说明没读到有效数据 */
        {
            touches = buf[0] & 0x0F;

            if (touches > FT6336_MAX_TOUCH)
            {
                touches = FT6336_MAX_TOUCH;
            }
        }

        for (i = 0; i < touches; i++)
        {
            pt = &buf[1 + i * FT6336_TP_REG_SIZE];

            /* 00按下 01抬起 10接触 11无事件, 只收按下和接触 */
            event = (pt[0] >> 6) & 0x03;

            if ((event == 0x01) || (event == 0x03))
            {
                continue;
            }

            raw_x = ((uint16_t)(pt[0] & 0x0F) << 8) | pt[1];
            raw_y = ((uint16_t)(pt[2] & 0x0F) << 8) | pt[3];

            if ((raw_x >= spilcddev.pwidth) || (raw_y >= spilcddev.pheight))
            {
                continue;           /* 坐标超出面板, 丢掉 */
            }

            /* 换算成屏幕坐标 */
            if (tp_dev.touchtype & 0X01)
            {
                x = spilcddev.width - 1 - raw_y;
                y = raw_x;
            }
            else
            {
                x = raw_x;
                y = raw_y;
            }

            /* 找上一帧离得最近的触点 */
            best = 0xFF;
            best_dist = 0x7FFFFFFF;

            for (j = 0; j < FT6336_MAX_TOUCH; j++)
            {
                if ((used & (1 << j)) || ((prev_sta & (1 << j)) == 0))
                {
                    continue;
                }

                dx = (int32_t)x - (int32_t)prev_x[j];
                dy = (int32_t)y - (int32_t)prev_y[j];
                dist = dx * dx + dy * dy;

                if (dist < best_dist)
                {
                    best_dist = dist;
                    best = j;
                }
            }

            if (best == 0xFF)           /* 新按下的手指 */
            {
                best = pt[2] >> 4;      /* 先用芯片给的Touch ID */

                if ((best >= FT6336_MAX_TOUCH) || (used & (1 << best)))
                {
                    for (best = 0; best < FT6336_MAX_TOUCH; best++)
                    {
                        if ((used & (1 << best)) == 0)
                        {
                            break;
                        }
                    }
                }

                if (best >= FT6336_MAX_TOUCH)
                {
                    continue;           /* 没空位了, 丢掉 */
                }
            }

            used |= (1 << best);
            tp_dev.x[best] = x;
            tp_dev.y[best] = y;
            sta |= (1 << best);
        }

        if (sta)
        {
            tp_dev.sta = sta | TP_PRES_DOWN | TP_CATH_PRES;
            t = 0;                      /* 有触摸就连续多扫几次 */
            return 1;
        }

        if (tp_dev.sta & TP_PRES_DOWN)
        {
            tp_dev.sta &= ~TP_PRES_DOWN;    /* 松手 */
        }
        else
        {
            tp_dev.x[0] = 0xFFFF;
            tp_dev.y[0] = 0xFFFF;
            tp_dev.sta = 0;
        }
    }

    if (t > 240)
    {
        t = 10;
    }

    return 0;
}
