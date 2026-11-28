// power_key.c —— 电源键锁存与关机
//
// 电路（见 PCB_电源键补丁.md）：
//   VBAT --[R30 100k]-- Q1(AO3401A) 栅极 --[R31 10k]-- 按键 -- GND
//                                          |
//                                     [R32 10k]
//                                          |
//                                     GPIO3 (PIN_PWR_HOLD)
// 上电瞬间按键把栅极拉低 -> Q1 导通 -> 3.3V 起来 -> 固件 20ms 内把 GPIO3 拉低自锁；
// 松键后靠 GPIO 维持。长按 3s -> GPIO 改成高阻 -> 松键即断电。
#include "power_key.h"
#include "board_pins.h"
#include "ui.h"

#include <driver/gpio.h>
#include <esp_log.h>
#include <esp_sleep.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

static const char *TAG = "pwrkey";

#if POWER_KEY_ENABLE
static volatile uint32_t s_press_ms = 0;
static volatile bool     s_long_fired = false;
static volatile bool     s_armed = false;      // 开机那次按压不放行，避免刚上电就判成"关机"
static volatile pwr_key_event_t s_event = PWR_KEY_NONE;
static bool s_holding = false;

static void latch_on(void)
{
    gpio_config_t io = {
        .pin_bit_mask = 1ULL << PIN_PWR_HOLD,
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_config(&io);
    gpio_set_level(PIN_PWR_HOLD, 0);          // 拉低 = 保持导通
    s_holding = true;
}

static void latch_release(void)
{
    gpio_set_level(PIN_PWR_HOLD, 0);
    gpio_set_direction(PIN_PWR_HOLD, GPIO_MODE_INPUT);
    gpio_set_pull_mode(PIN_PWR_HOLD, GPIO_FLOATING);  // 高阻：R30 把栅极拉回 VBAT
    s_holding = false;
}

static void key_task(void *arg)
{
    (void)arg;
    bool prev = false;
    uint32_t t0 = 0;
    for (;;) {
        bool now = (gpio_get_level(PIN_PWR_KEY) == 0);    // 按键把栅极拉低 = 按下
        if (now && !prev) {                               // 按下沿
            t0 = (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS);
            s_press_ms = t0;
            s_long_fired = false;
        } else if (s_armed && now && !s_long_fired) {
            uint32_t held = (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS) - t0;
            if (held >= POWER_KEY_LONG_MS) {               // 按住 1.5 s → AI 接收
                s_long_fired = true;
                s_event = PWR_KEY_LONG;
                ESP_LOGI(TAG, "hold 1.5s -> AI receive");
                ui_led_pattern(1);                        // 绿灯常亮 = 正在听
            }
        } else if (!now && prev) {                        // 松开
            uint32_t held = (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS) - t0;
            if (!s_armed) {                               // 开机那次按压：只放行，不上报
                if (held >= POWER_KEY_HOLD_BOOT_MS) {
                    ESP_LOGW(TAG, "boot press too long, ignored");
                }
                s_armed = true;
            } else if (s_long_fired) {                    // 长按松开 → 结束 AI 接收
                s_event = PWR_KEY_RELEASE;
                ESP_LOGI(TAG, "release -> stop AI receive");
            } else if (held >= POWER_KEY_MIN_MS) {        // 短按松开 → 关机
                s_event = PWR_KEY_SHORT;
                ESP_LOGI(TAG, "short press -> power off");
            }
            s_press_ms = 0;
        }
        prev = now;
        vTaskDelay(pdMS_TO_TICKS(20));
    }
}
#endif

int power_key_init(void)
{
#if POWER_KEY_ENABLE
    /* V1.3：PWR_KEY 单独引到 IO35，按住时与栅极同电位，可安全检测 */
    gpio_config_t gi = {
        .pin_bit_mask = 1ULL << PIN_PWR_KEY,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_config(&gi);
    latch_on();                                       // 最优先，先自锁再说别的
    ESP_LOGI(TAG, "power latch held on GPIO%d, key sense on GPIO%d",
             PIN_PWR_HOLD, PIN_PWR_KEY);
#endif
    return 0;
}

void power_key_task_start(void)
{
#if POWER_KEY_ENABLE
    xTaskCreate(key_task, "pwrkey", 3072, NULL, 5, NULL);
#endif
}

pwr_key_event_t power_key_take_event(void)
{
#if POWER_KEY_ENABLE
    pwr_key_event_t e = s_event;
    s_event = PWR_KEY_NONE;
    return e;
#else
    return PWR_KEY_NONE;
#endif
}

bool power_key_is_pressed(void)
{
#if POWER_KEY_ENABLE
    return s_press_ms != 0;
#else
    return false;
#endif
}

uint32_t power_key_press_ms(void)
{
#if POWER_KEY_ENABLE
    return s_press_ms;
#else
    return 0;
#endif
}

void power_key_power_off(void)
{
#if POWER_KEY_ENABLE
    ui_led_pattern(0);
    if (s_holding) latch_release();               // 栅极回 VBAT → Q1 关断
#endif
    vTaskDelay(pdMS_TO_TICKS(30));
    esp_deep_sleep_start();                       // 兜底
}

void power_key_sleep_now(void)
{
#if POWER_KEY_ENABLE
    if (s_holding) latch_release();
#endif
    esp_deep_sleep_start();
}
