// power_key.h —— 电源按键（P-MOS 自锁）+ 长按关机 + 深度睡眠
// 对应 ../PCB_电源键补丁.md；未装补丁电路时 POWER_KEY_ENABLE=0，全部为空操作。
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define POWER_KEY_ENABLE      1        // 未装补丁电路就改成 0

#define PIN_PWR_HOLD          GPIO_NUM_3   // 栅极经 10k 到 MCU；低=保持供电，高阻=断电
#define POWER_KEY_MIN_MS      400          // <400 ms 不认（防误触，也防开机按太短）
#define POWER_KEY_LONG_MS     1500         // ≥1500 ms 认长按 = AI 接收
#define POWER_KEY_HOLD_BOOT_MS 1200        // 开机时按住超过这个时长，认为不是"点一下开机"

typedef enum {
    PWR_KEY_NONE = 0,
    PWR_KEY_SHORT,                        // 短按 0.4–1.5s 松开：开机后 = 关机
    PWR_KEY_LONG,                         // 按住 ≥1.5s：进入 AI 接收（录音）
    PWR_KEY_RELEASE,                      // 长按后松开：结束 AI 接收、开始上传
} pwr_key_event_t;

int  power_key_init(void);                // 上电后 20ms 内调用：抢先锁住电源
void power_key_task_start(void);          // 起轮询任务（20ms 周期）
pwr_key_event_t power_key_take_event(void);

bool power_key_is_pressed(void);
void power_key_sleep_now(void);           // 直接进入深度睡眠（未装补丁时靠深睡模拟）
void power_key_power_off(void);            // 真断电：释放栅极自锁 + 深睡兜底
uint32_t power_key_press_ms(void);
