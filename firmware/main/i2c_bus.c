#include "i2c_bus.h"
#include "board_pins.h"

#include <driver/i2c.h>
#include <esp_log.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <stdbool.h>

static const char *TAG = "i2c";
static bool s_inited = false;
static SemaphoreHandle_t s_lock = NULL;

static bool bus_lock(uint32_t timeout_ms)
{
    return s_lock && xSemaphoreTake(s_lock, pdMS_TO_TICKS(timeout_ms)) == pdTRUE;
}

static void bus_unlock(void)
{
    if (s_lock) xSemaphoreGive(s_lock);
}

int i2c_bus_init(void)
{
    if (s_inited) return 0;

    s_lock = xSemaphoreCreateMutex();
    if (!s_lock) return -1;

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

int i2c_write(uint8_t addr, const uint8_t *buf, size_t len, uint32_t timeout_ms)
{
    if (!buf || !len || !bus_lock(timeout_ms)) return -1;
    esp_err_t err = i2c_master_write_to_device(I2C_PORT_NUM, addr, buf, len,
                                               pdMS_TO_TICKS(timeout_ms));
    bus_unlock();
    return err == ESP_OK ? 0 : -1;
}

int i2c_read(uint8_t addr, uint8_t *buf, size_t len, uint32_t timeout_ms)
{
    if (!buf || !len || !bus_lock(timeout_ms)) return -1;

    i2c_cmd_handle_t cmd = i2c_cmd_link_create();
    if (!cmd) {
        bus_unlock();
        return -1;
    }
    i2c_master_start(cmd);
    i2c_master_write_byte(cmd, (addr << 1) | I2C_MASTER_READ, true);
    if (len > 1) i2c_master_read(cmd, buf, len - 1, I2C_MASTER_ACK);
    i2c_master_read_byte(cmd, buf + len - 1, I2C_MASTER_NACK);
    i2c_master_stop(cmd);
    esp_err_t err = i2c_master_cmd_begin(I2C_PORT_NUM, cmd, pdMS_TO_TICKS(timeout_ms));
    i2c_cmd_link_delete(cmd);
    bus_unlock();
    return err == ESP_OK ? 0 : -1;
}

int i2c_write_read(uint8_t addr, const uint8_t *tx, size_t tx_len,
                   uint8_t *rx, size_t rx_len, uint32_t timeout_ms)
{
    if (!tx || !tx_len || !rx || !rx_len || !bus_lock(timeout_ms)) return -1;
    esp_err_t err = i2c_master_write_read_device(I2C_PORT_NUM, addr, tx, tx_len,
                                                 rx, rx_len, pdMS_TO_TICKS(timeout_ms));
    bus_unlock();
    return err == ESP_OK ? 0 : -1;
}

int i2c_write_regs(uint8_t addr, uint8_t reg, const uint8_t *buf, size_t len)
{
    uint8_t tmp[8];
    if (len > sizeof(tmp) - 1) return -1;
    tmp[0] = reg;
    for (size_t i = 0; i < len; i++) tmp[i + 1] = buf[i];
    return i2c_write(addr, tmp, len + 1, 20);
}

int i2c_write_reg(uint8_t addr, uint8_t reg, uint8_t val)
{
    return i2c_write_regs(addr, reg, &val, 1);
}

int i2c_read_regs(uint8_t addr, uint8_t reg, uint8_t *buf, size_t len)
{
    return i2c_write_read(addr, &reg, 1, buf, len, 20);
}

int i2c_read_reg(uint8_t addr, uint8_t reg, uint8_t *val)
{
    return i2c_read_regs(addr, reg, val, 1);
}

int i2c_probe(uint8_t addr)
{
    if (!bus_lock(20)) return 0;
    i2c_cmd_handle_t cmd = i2c_cmd_link_create();
    if (!cmd) {
        bus_unlock();
        return 0;
    }
    i2c_master_start(cmd);
    i2c_master_write_byte(cmd, (addr << 1) | I2C_MASTER_WRITE, true);
    i2c_master_stop(cmd);
    esp_err_t err = i2c_master_cmd_begin(I2C_PORT_NUM, cmd, pdMS_TO_TICKS(20));
    i2c_cmd_link_delete(cmd);
    bus_unlock();
    return err == ESP_OK ? 1 : 0;
}
