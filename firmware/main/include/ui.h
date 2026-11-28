// ui.h —— AW9523B 上的按键、双色灯、摄像头上下电（板上没把这几根接到 MCU）
#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    bool key1_short;
    bool key1_long;
    bool key2_short;
    bool key2_long;
} ui_events_t;

int  ui_init(void);

/* 20 ms 周期调用：扫描按键（含消抖与长按判定），刷新灯 */
void ui_poll(ui_events_t *ev);

/* 灯：r/g 亮度用 0/1 表示（AW9523 的 GPIO 模式只能开/关，PWM 走 LED 模式，
 * 这里先用开关 + 软件闪烁，够表达状态） */
void ui_led(bool r, bool g);
void ui_led_pattern(uint8_t pattern);   // 0=常灭 1=常亮绿 2=红慢闪 3=红快闪 4=绿呼吸

/* V1.3：三颗白光灯带（AW9523B P1_0..P1_2，低电平点亮） */
void ui_bar(uint8_t mask);              // bit0..2 对应 W1..W3
void ui_bar_pattern(uint8_t pattern);   // 0=灭 1=全亮 2=呼吸 3=流水 4=中段

/* 摄像头上下电：PWDN / RST 都在扩展器上 */
int ui_camera_power(bool on);

/* 读状态位：true = 充电中 / 电量报警 */
bool ui_charging(void);
bool ui_fuel_alert(void);

/* V2 扩展器上的低速控制与输入 */
int ui_emmc_reset_pulse(void);
int ui_nfc_reset_pulse(void);
int ui_nfc_irq_asserted(void);             // 1=低有效中断，0=空闲，-1=读取失败
int ui_power_key_pressed(bool *pressed);   // I2C 失败时返回 -1，不改写输出
