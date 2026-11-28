#include "ui.h"
#include "app_config.h"
#include "board_pins.h"
#include "i2c_bus.h"

#include <esp_log.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>

static const char *TAG = "ui";

static SemaphoreHandle_t s_state_lock = NULL;

static uint8_t s_out0 = AW_P0_CAM_PWDN;     // 上电默认：摄像头断电
static uint8_t s_out1 = 0xFF;               // 灯灭，两路复位释放
static uint8_t s_out0_hw = 0;
static uint8_t s_out1_hw = 0;
static bool s_out0_valid = false;
static bool s_out1_valid = false;
static uint8_t s_pattern = 0;
static uint8_t s_bar_pattern = 0;
static uint32_t s_tick = 0;

/* 按键消抖状态机 */
typedef struct {
    bool     raw_last;
    uint8_t  stable_cnt;
    bool     pressed;
    uint32_t press_ms;
    bool     long_fired;
} key_state_t;

static key_state_t k1, k2;

static int write_out0(void)
{
    if (s_out0_valid && s_out0_hw == s_out0) return 0;
    int rc = i2c_write_reg(AW9523B_ADDR, AW9523B_REG_OUT0, s_out0);
    if (rc == 0) {
        s_out0_hw = s_out0;
        s_out0_valid = true;
    }
    return rc;
}

static int write_out1(void)
{
    if (s_out1_valid && s_out1_hw == s_out1) return 0;
    int rc = i2c_write_reg(AW9523B_ADDR, AW9523B_REG_OUT1, s_out1);
    if (rc == 0) {
        s_out1_hw = s_out1;
        s_out1_valid = true;
    }
    return rc;
}

static bool read_in0(uint8_t *v)
{
    return i2c_read_reg(AW9523B_ADDR, AW9523B_REG_IN0, v) == 0;
}

static bool read_in1(uint8_t *v)
{
    return i2c_read_reg(AW9523B_ADDR, AW9523B_REG_IN1, v) == 0;
}

int ui_init(void)
{
    if (!i2c_probe(AW9523B_ADDR)) {
        ESP_LOGE(TAG, "AW9523B not found at 0x%02X", AW9523B_ADDR);
        return -1;
    }

    s_state_lock = xSemaphoreCreateMutex();
    if (!s_state_lock) return -1;

    /* 软复位后重新配置；ID 寄存器应为 0x23 */
    i2c_write_reg(AW9523B_ADDR, AW9523B_REG_SW, 0x00);
    vTaskDelay(pdMS_TO_TICKS(2));

    uint8_t id = 0;
    if (i2c_read_reg(AW9523B_ADDR, AW9523B_REG_ID, &id) == 0) {
        ESP_LOGI(TAG, "AW9523B id=0x%02X", id);
    }

    /* P0/P1 均为普通 GPIO；P1_3/5 控制复位，P1_4/6/7 为输入。 */
    i2c_write_reg(AW9523B_ADDR, AW9523B_REG_LEDM0, 0xFF);
    i2c_write_reg(AW9523B_ADDR, AW9523B_REG_LEDM1, 0xFF);
    i2c_write_reg(AW9523B_ADDR, AW9523B_REG_CFG0, AW_P0_KEY1 | AW_P0_KEY2 |
                  AW_P0_CHG_STAT | AW_P0_FUEL_ALRT);
    i2c_write_reg(AW9523B_ADDR, AW9523B_REG_CFG1,
                  AW_P1_IMU_INT2 | AW_P1_NFC_IRQ | AW_P1_PWR_KEY);

    s_out0_valid = false;
    s_out1_valid = false;
    s_out0 = AW_P0_CAM_PWDN;      // 摄像头 PWDN 拉高 = 关
    write_out0();
    s_out1 = 0xFF;                // 灯带全灭，eMMC/NFC 复位释放
    write_out1();

    ESP_LOGI(TAG, "expander ready: keys / LED bar / resets / NFC IRQ");
    return 0;
}

void ui_led(bool r, bool g)
{
    if (!s_state_lock || xSemaphoreTake(s_state_lock, pdMS_TO_TICKS(100)) != pdTRUE) return;
    s_out0 &= ~(AW_P0_LED_R | AW_P0_LED_G);
    if (r) s_out0 |= AW_P0_LED_R;
    if (g) s_out0 |= AW_P0_LED_G;
    write_out0();
    xSemaphoreGive(s_state_lock);
}

void ui_led_pattern(uint8_t pattern)
{
    s_pattern = pattern;
    s_tick = 0;
}

void ui_bar(uint8_t mask)
{
    if (!s_state_lock || xSemaphoreTake(s_state_lock, pdMS_TO_TICKS(100)) != pdTRUE) return;
    uint8_t m = mask & 0x07;
    s_out1 = (uint8_t)((s_out1 | 0x07) & ~m);   // 0=点亮（灌电流）
    write_out1();
    xSemaphoreGive(s_state_lock);
}

void ui_bar_pattern(uint8_t pattern)
{
    s_bar_pattern = pattern;
    s_tick = 0;
}

static int out1_pulse(uint8_t mask, uint32_t low_ms, uint32_t release_ms)
{
    if (!s_state_lock || xSemaphoreTake(s_state_lock, pdMS_TO_TICKS(100)) != pdTRUE) return -1;
    s_out1 &= ~mask;
    int rc = write_out1();
    vTaskDelay(pdMS_TO_TICKS(low_ms));
    s_out1 |= mask;
    if (write_out1() != 0) rc = -1;
    vTaskDelay(pdMS_TO_TICKS(release_ms));
    xSemaphoreGive(s_state_lock);
    return rc;
}

int ui_emmc_reset_pulse(void)
{
    return out1_pulse(AW_P1_EMMC_RST, 2, 5);
}

int ui_nfc_reset_pulse(void)
{
    return out1_pulse(AW_P1_NFC_RST, 10, 50);
}

int ui_nfc_irq_asserted(void)
{
    uint8_t value = 0;
    if (!read_in1(&value)) return -1;
    return (value & AW_P1_NFC_IRQ) == 0 ? 1 : 0;
}

int ui_power_key_pressed(bool *pressed)
{
    if (!pressed) return -1;
    uint8_t value = 0;
    if (!read_in1(&value)) return -1;
    *pressed = (value & AW_P1_PWR_KEY) == 0;
    return 0;
}

int ui_camera_power(bool on)
{
    if (!s_state_lock || xSemaphoreTake(s_state_lock, pdMS_TO_TICKS(100)) != pdTRUE) return -1;
    if (on) {
        s_out0 &= ~AW_P0_CAM_PWDN;        // 退出 power-down
        s_out0 &= ~AW_P0_CAM_RST;         // 保持复位
        write_out0();
        vTaskDelay(pdMS_TO_TICKS(5));
        s_out0 |= AW_P0_CAM_RST;          // 释放复位，模组开始出图
        write_out0();
        vTaskDelay(pdMS_TO_TICKS(20));
    } else {
        s_out0 |= AW_P0_CAM_PWDN;
        s_out0 &= ~AW_P0_CAM_RST;
        write_out0();
    }
    xSemaphoreGive(s_state_lock);
    return 0;
}

bool ui_charging(void)
{
    uint8_t v = 0;
    if (!read_in0(&v)) return false;
    return (v & AW_P0_CHG_STAT) == 0;     // PG 低有效
}

bool ui_fuel_alert(void)
{
    uint8_t v = 0;
    if (!read_in0(&v)) return false;
    return (v & AW_P0_FUEL_ALRT) == 0;
}

static void key_step(key_state_t *k, bool pressed_now, bool *short_ev, bool *long_ev)
{
    if (pressed_now != k->raw_last) {
        k->stable_cnt++;
        if (k->stable_cnt >= 3) {          // 3×20 ms = 60 ms 消抖
            k->raw_last = pressed_now;
            k->stable_cnt = 0;
            if (pressed_now) {
                k->pressed = true;
                k->press_ms = 0;
                k->long_fired = false;
            } else if (k->pressed) {
                if (!k->long_fired) *short_ev = true;
                k->pressed = false;
            }
        }
    } else {
        k->stable_cnt = 0;
    }

    if (k->pressed) {
        k->press_ms += UI_TASK_PERIOD_MS;
        if (!k->long_fired && k->press_ms >= UI_LONG_PRESS_MS) {
            k->long_fired = true;
            *long_ev = true;
        }
    }
}

void ui_poll(ui_events_t *ev)
{
    if (ev) { ev->key1_short = ev->key1_long = false;
              ev->key2_short = ev->key2_long = false; }

    uint8_t in = 0xFF;
    if (!read_in0(&in)) return;           // 总线抖动，本轮跳过

    bool key1 = (in & AW_P0_KEY1) == 0;   // 按键另一端接地，低有效
    /* P0_1（原 SW2）已接地封存：SW2 改成电源键，走 GPIO3 的 P-MOS 自锁，
       不再经扩展器；这里保持 false，避免误判成一直按住。 */
    bool key2 = false;

    bool s1 = false, l1 = false, s2 = false, l2 = false;
    key_step(&k1, key1, &s1, &l1);
    (void)k2;
    (void)s2; (void)l2;

    if (ev) { ev->key1_short = s1; ev->key1_long = l1;
              ev->key2_short = s2; ev->key2_long = l2; }

    /* 灯效 */
    s_tick += UI_TASK_PERIOD_MS;
    switch (s_pattern) {
    case 0: ui_led(false, false); break;
    case 1: ui_led(false, true);  break;
    case 2: ui_led((s_tick % 1000) < 500, false); break;     // 红慢闪
    case 3: ui_led((s_tick % 200)  < 100, false); break;     // 红快闪
    case 4: {                                                // 绿呼吸（软件占空）
        uint32_t phase = s_tick % 1000;
        bool on = (phase < 300 + (phase < 500 ? phase : 1000 - phase));
        ui_led(false, on);
        break;
    }
    default: break;
    }

    /* V1.3：三颗白光灯带 */
    uint8_t bar = 0;
    switch (s_bar_pattern) {
    case 0: bar = 0; break;
    case 1: bar = 0x07; break;
    case 2: {                                       // 呼吸：1 s 亮 / 1 s 灭
        bar = ((s_tick % 2000) < 1000) ? 0x07 : 0x00;
        break;
    }
    case 3: bar = (uint8_t)(1u << ((s_tick / 250) % 3));   // 流水
        break;
    case 4: bar = 0x02; break;                      // 只亮中段
    default: bar = 0; break;
    }
    ui_bar(bar);
}
