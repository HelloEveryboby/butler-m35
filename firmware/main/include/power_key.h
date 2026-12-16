// power_key.h —— 电源按键（P-MOS 自锁）+ 3 s 唤醒 / 10 s 断电 + 深度睡眠
//
// 时长语义：≥3 s 唤醒 Butler（AI 接收）；≥10 s 直接断电；短按不动作。
// 判定逻辑在 power_key_logic.c（纯函数，主机可测），这里只做硬件适配。
// 对应 ../PCB_电源键补丁.md；未装补丁电路时 POWER_KEY_ENABLE=0，全部为空操作。
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "power_key_logic.h"

#define POWER_KEY_ENABLE          1        // 未装补丁电路就改成 0

#define POWER_KEY_MIN_MS          PWR_MIN_MS        // 400：抖动阈值
#define POWER_KEY_WAKE_MS         PWR_WAKE_MS       // 3000：唤醒 Butler
#define POWER_KEY_POWER_OFF_MS    PWR_POWER_OFF_MS  // 10000：断电

typedef enum {
    PWR_KEY_NONE = 0,
    PWR_KEY_SHORT,                        // 短按（<3 s）：不再关机，忽略
    PWR_KEY_WAKE,                         // 按住 ≥3 s：唤醒 Butler，进 AI 接收
    PWR_KEY_POWER_OFF,                    // 按住 ≥10 s：立即断电（不等松手）
    PWR_KEY_RELEASE,                      // 唤醒后松开：结束 AI 接收、开始上传
} pwr_key_event_t;

int  power_key_init(void);                // 上电后 20ms 内调用：抢先锁住电源
void power_key_task_start(void);          // 起轮询任务（20ms 周期）
pwr_key_event_t power_key_take_event(void);

bool power_key_is_pressed(void);
void power_key_sleep_now(void);           // 直接进入深度睡眠（未装补丁时靠深睡模拟）
void power_key_power_off(void);           // 真断电：释放栅极自锁 + 深睡兜底
uint32_t power_key_press_ms(void);
