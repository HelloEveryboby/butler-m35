#include "i2c_bus.h"
#include "board_pins.h"

#include <driver/i2c.h>
#include <esp_log.h>
#include <stdbool.h>

static const char *TAG = "i2c";
static bool s_inited = false;

int i2c_bus_init(void)
{
    if (s_inited) return 0;

    /* 新驱动（5.x）：i2c_new_master_bus 更规范，但老的 driver/i2c.h 在各版本都稳，
     * 三个从器件都是标准 7bit 寄存器式访问，够用。 */
    i2c_config_t cfg = {
        .mode = I2C_MODE_MASTER,
        .sda_io_num = PIN_I2C_SDA,
        .scl_io_num = PIN_I2C_SCL,
        .sda_pullup_en = GPIO_PULLUP_ENABLE,
        .scl_pullup_en = GPIO_PULLUP_ENABLE,
        .master.clk_speed = I2C_FREQ_HZ,
    };
    esp_err_t err = i2c_param_config(I2C_PORT_NUM, &cfg);
    if (err != ESP_OK) return -1;
    err = i2c_driver_install(I2C_PORT_NUM, I2C_MODE_MASTER, 0, 0, 0);
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) return -1;

    s_inited = true;
    ESP_LOGI(TAG, "I2C%d @ %d Hz on SDA=%d SCL=%d", I2C_PORT_NUM, I2C_FREQ_HZ,
             PIN_I2C_SDA, PIN_I2C_SCL);
    return 0;
}

int i2c_write_regs(uint8_t addr, uint8_t reg, const uint8_t *buf, size_t len)
{
    uint8_t tmp[8];
    if (len > sizeof(tmp) - 1) return -1;
    tmp[0] = reg;
    for (size_t i = 0; i < len; i++) tmp[i + 1] = buf[i];

    esp_err_t err = i2c_master_write_to_device(I2C_PORT_NUM, addr, tmp, len + 1,
                                               pdMS_TO_TICKS(20));
    return err == ESP_OK ? 0 : -1;
}

int i2c_write_reg(uint8_t addr, uint8_t reg, uint8_t val)
{
    return i2c_write_regs(addr, reg, &val, 1);
}

int i2c_read_regs(uint8_t addr, uint8_t reg, uint8_t *buf, size_t len)
{
    esp_err_t err = i2c_master_write_read_device(I2C_PORT_NUM, addr, &reg, 1,
                                                 buf, len, pdMS_TO_TICKS(20));
    return err == ESP_OK ? 0 : -1;
}

int i2c_read_reg(uint8_t addr, uint8_t reg, uint8_t *val)
{
    return i2c_read_regs(addr, reg, val, 1);
}

int i2c_probe(uint8_t addr)
{
    i2c_cmd_handle_t cmd = i2c_cmd_link_create();
    i2c_master_start(cmd);
    i2c_master_write_byte(cmd, (addr << 1) | I2C_MASTER_WRITE, true);
    i2c_master_stop(cmd);
    esp_err_t err = i2c_master_cmd_begin(I2C_PORT_NUM, cmd, pdMS_TO_TICKS(20));
    i2c_cmd_link_delete(cmd);
    return err == ESP_OK ? 1 : 0;
}
