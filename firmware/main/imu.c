#include "imu.h"
#include "board_pins.h"
#include "i2c_bus.h"

#include <esp_attr.h>
#include <esp_log.h>
#include <driver/gpio.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>

static const char *TAG = "imu";

#define LIS2DW12_WHO_AM_I   0x0F
#define LIS2DW12_CTRL1      0x20
#define LIS2DW12_CTRL2      0x21
#define LIS2DW12_CTRL4_INT1 0x23
#define LIS2DW12_CTRL6      0x25
#define LIS2DW12_OUT_X_L    0x28
#define LIS2DW12_ID         0x44

static bool s_ok = false;
static bool s_int_ok = false;
static SemaphoreHandle_t s_intr_sem = NULL;
static int16_t s_prev_mag = 0;
static uint32_t s_shake_until = 0;

static void IRAM_ATTR imu_isr(void *arg)
{
    BaseType_t hp = pdFALSE;
    if (s_intr_sem) xSemaphoreGiveFromISR(s_intr_sem, &hp);
    if (hp) portYIELD_FROM_ISR();
}

static int reg_write(uint8_t reg, uint8_t v)
{
    return i2c_write_reg(LIS2DW12_ADDR, reg, v);
}

int imu_init(void)
{
    if (!i2c_probe(LIS2DW12_ADDR)) {
        ESP_LOGW(TAG, "LIS2DW12 not found at 0x%02X, skip IMU", LIS2DW12_ADDR);
        return -1;
    }

    uint8_t id = 0;
    i2c_read_reg(LIS2DW12_ADDR, LIS2DW12_WHO_AM_I, &id);
    if (id != LIS2DW12_ID) {
        ESP_LOGW(TAG, "WHO_AM_I=0x%02X (expect 0x44)", id);
    }

    /* 100 Hz，高量程 ±2g，低功耗模式 1 */
    reg_write(LIS2DW12_CTRL1, 0x24);      // ODR=100Hz, MODE=LP
    reg_write(LIS2DW12_CTRL2, 0x04);      // BDU=1，避免读到半新半旧
    reg_write(LIS2DW12_CTRL6, 0x00);      // ±2g
    reg_write(LIS2DW12_CTRL4_INT1, 0x10); // INT1_DRDY → INT1 引脚

    /* V1.3：INT1 接 GPIO1，数据就绪上升沿中断 */
    s_intr_sem = xSemaphoreCreateBinary();
    gpio_config_t gi = {
        .pin_bit_mask = 1ULL << PIN_IMU_INT1,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_ENABLE,
        .intr_type = GPIO_INTR_POSEDGE,
    };
    gpio_config(&gi);
    if (s_intr_sem && gpio_isr_handler_add(PIN_IMU_INT1, imu_isr, NULL) == ESP_OK) {
        s_int_ok = true;
        ESP_LOGI(TAG, "INT1 ready on GPIO%d", PIN_IMU_INT1);
    } else {
        ESP_LOGW(TAG, "INT1 handler not installed, fallback to polling");
    }

    s_ok = true;
    vTaskDelay(pdMS_TO_TICKS(20));
    return 0;
}

int imu_wait_event(uint32_t timeout_ms)
{
    if (!s_int_ok || !s_intr_sem) return -1;
    return xSemaphoreTake(s_intr_sem, pdMS_TO_TICKS(timeout_ms)) == pdTRUE ? 0 : 1;
}

int imu_read(imu_sample_t *out)
{
    if (!s_ok) return -1;
    uint8_t buf[6];
    if (i2c_read_regs(LIS2DW12_ADDR, LIS2DW12_OUT_X_L, buf, 6) != 0) return -1;

    /* 16bit 左对齐输出，低 4 位无效 → 右移 4 */
    int16_t x = (int16_t)((buf[1] << 8) | buf[0]) >> 4;
    int16_t y = (int16_t)((buf[3] << 8) | buf[2]) >> 4;
    int16_t z = (int16_t)((buf[5] << 8) | buf[4]) >> 4;

    /* ±2g / 12bit：1 LSB ≈ 0.976 mg，取 1 mg 近似 */
    if (out) { out->x = x; out->y = y; out->z = z; }

    int16_t mag = (int16_t)(x > 0 ? x : -x);
    int16_t ay = (int16_t)(y > 0 ? y : -y);
    int16_t az = (int16_t)(z > 0 ? z : -z);
    if (ay > mag) mag = ay;
    if (az > mag) mag = az;

    /* 相邻两拍变化 > 200 (~0.2g) 判为晃动，保持 1 秒 */
    int16_t delta = (int16_t)(mag - s_prev_mag);
    if (delta < 0) delta = -delta;
    if (delta > 200) {
        s_shake_until = xTaskGetTickCount() + pdMS_TO_TICKS(1000);
    }
    s_prev_mag = mag;

    if (out) out->moving = (mag > 80);
    return 0;
}

bool imu_shaken(void)
{
    return xTaskGetTickCount() < s_shake_until;
}
