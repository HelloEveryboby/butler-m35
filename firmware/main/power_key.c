// power_key.c —— 电源键锁存 + 按键节拍（3 s 唤醒 / 10 s 断电）
//
// 电路（见 PCB_电源键补丁.md）：
//   VBAT --[R30 100k]-- Q1(AO3401A) 栅极 --[R31 10k]-- 按键 -- GND
//                                          |
//                                     [R32 10k]
//                                          |
//                                     GPIO3 (PIN_PWR_HOLD)
// 上电瞬间按键把栅极拉低 -> Q1 导通 -> 3.3V 起来 -> 固件 20ms 内把 GPIO3 拉低自锁；
// 松键后靠 GPIO 维持。按住 10 s -> GPIO 改高阻 -> 电荷放掉即断电。
//
// 时长判定全部交给 power_key_logic.c（纯函数），这里只管采样、锁存和点灯。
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
static volatile pwr_key_event_t s_event = PWR_KEY_NONE;
static bool s_holding = false;
static pwr_logic_t s_logic;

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

/* 把纯逻辑的动作翻译成对外事件 + 灯语 */
static void emit(pwr_action_t act, uint32_t held_ms)
{
    switch (act) {
    case PWR_ACT_WAKE:
        s_event = PWR_KEY_WAKE;
        ESP_LOGI(TAG, "hold %lu ms -> wake Butler", (unsigned long)held_ms);
        ui_led_pattern(1);                    // 绿灯常亮 = 正在听
        break;
    case PWR_ACT_POWER_OFF:
        s_event = PWR_KEY_POWER_OFF;
        ESP_LOGW(TAG, "hold %lu ms -> power off", (unsigned long)held_ms);
        ui_led_pattern(0);
        break;
    case PWR_ACT_RELEASE:
        s_event = PWR_KEY_RELEASE;
        ESP_LOGI(TAG, "release after wake -> stop & upload");
        break;
    case PWR_ACT_SHORT:
        s_event = PWR_KEY_SHORT;
        ESP_LOGI(TAG, "short press %lu ms (ignored: 3 s wake / 10 s off)",
                 (unsigned long)held_ms);
        break;
    case PWR_ACT_NONE:
    default:
        break;
    }
}

static void key_task(void *arg)
{
    (void)arg;
    bool prev = false;
    uint32_t t0 = 0;
    for (;;) {
        bool now = prev;
        bool sampled = false;
        if (ui_power_key_pressed(&sampled) == 0) now = sampled;
        /* I²C 抖动时保持上一状态，不能误判成按下或松键。 */
        if (now && !prev) {
            t0 = (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS);
            s_press_ms = t0;
        }
        uint32_t now_ms = (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS);
        pwr_action_t act = pwr_logic_tick(&s_logic, now, now_ms);
        if (act != PWR_ACT_NONE) {
            emit(act, now_ms - t0);
        }
        if (!now && prev) {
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
    /* 自锁必须先于 I²C 和外设初始化；V2 的按键检测稍后再走 AW9523B。 */
    latch_on();
    /* 上电时按键十有八九还按着：先不放行，等这次松手之后再认按键，
     * 否则"开机那一下"会被当成短按/长按处理。 */
    bool held_now = true;
    bool sampled = false;
    if (ui_power_key_pressed(&sampled) == 0) held_now = sampled;
    pwr_logic_init(&s_logic, !held_now);
    ESP_LOGI(TAG, "power latch held on GPIO%d, key sense on AW9523B P1_7, armed=%d",
             PIN_PWR_HOLD, (int)!held_now);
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
