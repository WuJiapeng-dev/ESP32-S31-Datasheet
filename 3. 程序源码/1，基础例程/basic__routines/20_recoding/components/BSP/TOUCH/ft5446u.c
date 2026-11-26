/**
 ******************************************************************************
 * @file        ft5446u.c
 * @version     V1.0
 * @brief       电容触摸屏-FT5446U 驱动代码
 ******************************************************************************
 * @attention   Waiken-Smart 慧勤智远
 *
 * 实验平台:     慧勤智远 ESP32-S31 开发板
 ******************************************************************************
 */

#include "ft5446u.h"
#include "esp_check.h"      

static const char *FT5446U_TAG = "FT5446U";

/* 5 个触摸点的寄存器地址表 */
const uint8_t FT5446U_TPX_TBL[FT_MAX_TOUCH] = {
    FT_TP1_REG, FT_TP2_REG, FT_TP3_REG, FT_TP4_REG, FT_TP5_REG
};

/* FT5446U 的 I2C 设备句柄 */
static i2c_master_dev_handle_t ft5446u_handle = NULL;

/**
 * @brief       配置 FT5446U 的 RST / INT 引脚
 * @param       无
 * @retval      ESP_OK:配置成功
 */
static esp_err_t ft5446u_gpio_init(void)
{
    gpio_config_t gpio_init_struct = {0};

    /* RST: 推挽输出 */
    gpio_init_struct.intr_type    = GPIO_INTR_DISABLE;          /* 失能引脚中断 */
    gpio_init_struct.mode         = GPIO_MODE_OUTPUT;           /* 输出模式 */
    gpio_init_struct.pull_up_en   = GPIO_PULLUP_DISABLE;        /* 失能上拉 */
    gpio_init_struct.pull_down_en = GPIO_PULLDOWN_DISABLE;      /* 失能下拉 */
    gpio_init_struct.pin_bit_mask = 1ULL << FT5446U_RST_GPIO_PIN;
    ESP_RETURN_ON_ERROR(gpio_config(&gpio_init_struct), FT5446U_TAG, "configure RST gpio failed");

    /* INT: 输入 */
    gpio_init_struct.mode         = GPIO_MODE_INPUT;            /* 输入模式 */
    gpio_init_struct.pin_bit_mask = 1ULL << FT5446U_INT_GPIO_PIN;
    ESP_RETURN_ON_ERROR(gpio_config(&gpio_init_struct), FT5446U_TAG, "configure INT gpio failed");

    return ESP_OK;
}

/**
 * @brief       向 FT5446U 写入寄存器
 * @param       reg : 寄存器地址
 * @param       buf : 数据缓冲区
 * @param       len : 数据长度
 * @retval      ESP_OK:写入成功
 */
esp_err_t ft5446u_wr_reg(uint8_t reg, uint8_t *buf, uint8_t len)
{
    ESP_RETURN_ON_FALSE(ft5446u_handle, ESP_ERR_INVALID_STATE, FT5446U_TAG, "device not initialized");

    /* 首字节为寄存器地址, 其后为待写入数据, 一次连续传输 */
    uint8_t *tx_buf = malloc(len + 1);
    ESP_RETURN_ON_FALSE(tx_buf, ESP_ERR_NO_MEM, FT5446U_TAG, "no mem for tx buffer");

    tx_buf[0] = reg;
    if (len) {
        memcpy(&tx_buf[1], buf, len);
    }

    esp_err_t ret = i2c_master_transmit(ft5446u_handle, tx_buf, len + 1, FT5446U_I2C_TIMEOUT_MS);
    free(tx_buf);
    return ret;
}

/**
 * @brief       从 FT5446U 读出寄存器
 * @param       reg : 寄存器地址
 * @param       buf : 接收数据缓冲区
 * @param       len : 读取长度
 * @retval      ESP_OK:读取成功
 */
esp_err_t ft5446u_rd_reg(uint8_t reg, uint8_t *buf, uint8_t len)
{
    ESP_RETURN_ON_FALSE(ft5446u_handle, ESP_ERR_INVALID_STATE, FT5446U_TAG, "device not initialized");

    /* 先写寄存器地址(不带 STOP), 再读数据 */
    return i2c_master_transmit_receive(ft5446u_handle, &reg, 1, buf, len, FT5446U_I2C_TIMEOUT_MS);
}

/**
 * @brief       探测并挂载指定地址的 FT5446U
 * @param       dev_addr : 7 位从机地址
 * @retval      ESP_OK:该地址上有器件且版本号校验通过
 */
static esp_err_t ft5446u_probe(uint8_t dev_addr)
{
    uint8_t temp[2] = {0};

    i2c_device_config_t dev_cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,      /* 从机地址长度 */
        .scl_speed_hz    = IIC_SPEED_CLK,           /* 传输速率 */
        .device_address  = dev_addr,                /* 从机7位地址 */
    };

    if (ft5446u_handle) {
        i2c_master_bus_rm_device(ft5446u_handle);
        ft5446u_handle = NULL;
    }

    esp_err_t ret = i2c_master_bus_add_device(bus_handle, &dev_cfg, &ft5446u_handle);
    if (ret != ESP_OK) {
        ESP_LOGW(FT5446U_TAG, "add device addr=0x%02X failed: %s", dev_addr, esp_err_to_name(ret));
        ft5446u_handle = NULL;
        return ret;
    }

    /* 能应答即认为器件存在 */
    ret = ft5446u_rd_reg(FT_ID_G_LIB_VERSION, temp, 2);
    if (ret != ESP_OK) {
        ESP_LOGW(FT5446U_TAG, "probe addr=0x%02X no response: %s", dev_addr, esp_err_to_name(ret));
        return ret;
    }

    ESP_LOGI(FT5446U_TAG, "addr=0x%02X version: 0x%02X%02X", dev_addr, temp[0], temp[1]);
    return ESP_OK;
}

/**
 * @brief       初始化 FT5446U 触摸屏
 * @param       无
 * @retval      ESP_OK:初始化成功
 */
esp_err_t ft5446u_init(void)
{
    uint8_t temp[2] = {0};

    ESP_RETURN_ON_ERROR(ft5446u_gpio_init(), FT5446U_TAG, "gpio init failed");

    /* 未调用 myiic_init 初始化 IIC */
    if (bus_handle == NULL) {
        ESP_RETURN_ON_ERROR(myiic_init(), FT5446U_TAG, "iic init failed");
    }

    /* ---- 复位时序: RST 保持低 -> 释放, 期间地址锁存为 0x38 ---- */
    FT_RST(0);
    vTaskDelay(pdMS_TO_TICKS(20));
    FT_RST(1);
    vTaskDelay(pdMS_TO_TICKS(50));

    /* ---- 挂载器件: 先试主地址, 失败则试备用地址 ---- */
    esp_err_t ret = ft5446u_probe(FT5446U_DEV_ADDR_PRIMARY);
    if (ret != ESP_OK) {
        FT_RST(0);
        vTaskDelay(pdMS_TO_TICKS(20));
        FT_RST(1);
        vTaskDelay(pdMS_TO_TICKS(50));
        ret = ft5446u_probe(FT5446U_DEV_ADDR_ALTERNATE);
    }
    ESP_RETURN_ON_ERROR(ret, FT5446U_TAG, "device not found on I2C bus");

    /* ---- 寄存器初始化 ---- */
    temp[0] = 0;
    ESP_RETURN_ON_ERROR(ft5446u_wr_reg(FT_DEVIDE_MODE, temp, 1), FT5446U_TAG, "set normal mode failed");   /* 进入正常操作模式 */
    ESP_RETURN_ON_ERROR(ft5446u_wr_reg(FT_ID_G_MODE, temp, 1), FT5446U_TAG, "set query mode failed");      /* 查询模式 */

    temp[0] = FT_ID_G_THGROUP_DEFAULT;                                                                     /* 触摸有效值 */
    ESP_RETURN_ON_ERROR(ft5446u_wr_reg(FT_ID_G_THGROUP, temp, 1), FT5446U_TAG, "set threshold failed");

    temp[0] = FT_ID_G_PERIODACTIVE_DEFAULT;                                                                /* 激活周期 */
    ESP_RETURN_ON_ERROR(ft5446u_wr_reg(FT_ID_G_PERIODACTIVE, temp, 1), FT5446U_TAG, "set period failed");

    /* ---- 读回版本号确认通信正常 ---- */
    ESP_RETURN_ON_ERROR(ft5446u_rd_reg(FT_ID_G_LIB_VERSION, temp, 2), FT5446U_TAG, "read version failed");
    ESP_LOGI(FT5446U_TAG, "CTP ID: 0x%04X", (temp[0] << 8) | temp[1]);

    return ESP_OK;
}

/**
 * @brief       扫描触摸屏
 * @param       mode : 0,屏幕扫描; 1,物理坐标(本驱动仅按触摸屏处理)
 * @retval      0,无有效触摸; 1,有有效触摸
 */
uint8_t ft5446u_scan(uint8_t mode)
{
    uint8_t  buf[FT_TP5_REG + 4 - FT_REG_NUM_FINGER];   /* 0x02(TD_STATUS) ~ 0x1E(P5 YL) */
    uint8_t  mask = 0;                                  /* 本帧有效点的 Touch ID 位图 */
    uint8_t  i;
    uint8_t  touch_num;

    (void)mode;

    /* 点数与坐标一次连续读出, 避免两次读取之间芯片刷新, 读到"点数=1 + 下一帧的无效坐标" */
    if (ft5446u_rd_reg(FT_REG_NUM_FINGER, buf, sizeof(buf)) != ESP_OK) {
        ESP_LOGW(FT5446U_TAG, "read touch data failed");
        return 0;                                       /* 读失败: 不改动 tp_dev */
    }

    touch_num = buf[0] & 0x0F;                          /* TD_STATUS 低 4 位 = 触摸点数 */
    if (touch_num > FT_MAX_TOUCH) {
        touch_num = 0;                                  /* 非法点数, 按无触摸处理 */
    }

    for (i = 0; i < touch_num; i++) {
        const uint8_t *p  = &buf[FT5446U_TPX_TBL[i] - FT_REG_NUM_FINGER];  /* XH XL YH YL */
        uint16_t       cx = ((uint16_t)(p[0] & 0x0F) << 8) | p[1];         /* 芯片 X */
        uint16_t       cy = ((uint16_t)(p[2] & 0x0F) << 8) | p[3];         /* 芯片 Y */
        uint8_t        id = FT_TOUCH_ID_GET(p[2]);                          /* Touch ID */
        uint16_t       x, y;

        if (!FT_EVENT_IS_VALID(FT_EVENT_GET(p[0]))) {
            continue;                                   /* 抬起/无事件: 丢弃, 不写 tp_dev */
        }

        if (tp_dev.touchtype & 0x01) {                  /* 横屏: X/Y 互换 */
            x = cy;
            y = cx;
        } else {                                        /* 竖屏 */
            x = cx;
            y = cy;
        }

        if (x >= lcddev.width || y >= lcddev.height || (x == 0 && y == 0)) {
            continue;                                   /* 越界或全 0: 丢弃 */
        }

        if (id >= FT_MAX_TOUCH) {
            id = i;                                     /* ID 无效: 退回按 P1~P5 位置存放 */
        }

        tp_dev.x[id] = x;                               /* 按 Touch ID 存放, 手指抬起前下标不变 */
        tp_dev.y[id] = y;
        mask |= (uint8_t)(1u << id);
    }

    if (mask) {
        tp_dev.sta = (uint16_t)(mask | TP_PRES_DOWN | TP_CATH_PRES);    /* bit i = Touch ID i 按下 */
        return 1;
    }

    /* 本帧没有有效点: 统一走松开流程 */
    if (tp_dev.sta & TP_PRES_DOWN) {                    /* 之前是被按下的 */
        tp_dev.sta &= (uint16_t)(~TP_PRES_DOWN);
    } else {                                            /* 之前就没有被按下 */
        tp_dev.x[0] = 0xFFFF;
        tp_dev.y[0] = 0xFFFF;
        tp_dev.sta &= 0xE000;                           /* 清除点有效标记 */
    }

    return 0;
}
