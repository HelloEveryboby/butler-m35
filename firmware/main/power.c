#include "power.h"
#include "board_pins.h"
#include "i2c_bus.h"
#include "ui.h"

#include <esp_log.h>

static const char *TAG = "power";
static power_info_t s_last = { 0 };
static bool s_inited = false;

#define MAX17048_REG_VCELL  0x02
#define MAX17048_REG_SOC    0x04
#define MAX17048_REG_MODE   0x06
#define MAX17048_REG_CRATE  0x16

int power_init(void)
{
    if (!i2c_probe(MAX17048_ADDR)) {
        ESP_LOGE(TAG, "MAX17048 not found at 0x%02X", MAX17048_ADDR);
        return -1;
    }
    /* 快速启动电量换算（QUICK-START），首板上电时电量读数才有意义 */
    i2c_write_reg(MAX17048_ADDR, MAX17048_REG_MODE, 0x40);
    s_inited = true;
    return 0;
}

static uint16_t to_mv(uint16_t raw)
{
    /* VCELL: 每 LSB = 78.125 µV，高 12 位有效 */
    uint32_t uv = ((uint32_t)raw >> 4) * 78u;
    return (uint16_t)(uv / 1000u);
}

int power_read(power_info_t *out)
{
    if (!s_inited) return -1;

    uint8_t buf[2];
    uint16_t mv = 0, soc_raw = 0;

    if (i2c_read_regs(MAX17048_ADDR, MAX17048_REG_VCELL, buf, 2) == 0) {
        mv = to_mv((uint16_t)((buf[0] << 8) | buf[1]));
    }
    if (i2c_read_regs(MAX17048_ADDR, MAX17048_REG_SOC, buf, 2) == 0) {
        soc_raw = (uint16_t)((buf[0] << 8) | buf[1]);
    }

    s_last.millivolt   = mv;
    s_last.soc_percent = (uint8_t)(soc_raw >> 8);      // 高字节是整数部分
    if (s_last.soc_percent > 100) s_last.soc_percent = 100;
    s_last.charging    = ui_charging();

    if (out) *out = s_last;
    ESP_LOGD(TAG, "%u mV, %u%%, %s", mv, s_last.soc_percent,
             s_last.charging ? "charging" : "on battery");
    return 0;
}

bool power_should_stop_recording(void)
{
    if (s_last.soc_percent == 0 && s_last.millivolt == 0) return false;  // 还没读到
    if (s_last.charging) return false;
    return s_last.soc_percent < 5;
}
