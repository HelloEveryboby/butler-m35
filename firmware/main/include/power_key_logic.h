// power_key_logic.h —— 按键时长判定的纯逻辑（不依赖 ESP-IDF，可在主机上断言）
//
// 语义按需求定死：
//   按住 ≥3 s          → 唤醒 Butler（进 AI 接收）
//   按住 ≥10 s         → 直接断电，**不等松手**（用户就是想要"按住不放，10 秒关机"）
//   唤醒后松手          → 结束录音、开始上传
//   短按（<3 s）        → 不再关机，什么也不做（旧版是短按关机，误触太多）
//
// 为什么单独拆出来：power_key.c 依赖 driver/gpio.h，主机测试编不动；把"多长时间算
// 什么"抽成纯函数，就能在 firmware/test 里跑断言，而不只是靠上板试。
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define PWR_WAKE_MS        3000u    // 3 s：唤醒 Butler
#define PWR_POWER_OFF_MS  10000u    // 10 s：断电（到点立刻执行）
#define PWR_MIN_MS          400u    // <400 ms 视为抖动，连短按都不算

typedef enum {
    PWR_ACT_NONE = 0,       // 无动作
    PWR_ACT_WAKE,           // 跨过 3 s：唤醒一次（同一次按压只报一次）
    PWR_ACT_POWER_OFF,      // 跨过 10 s：立即断电（同一次按压只报一次）
    PWR_ACT_RELEASE,        // 唤醒之后松手：结束录音并上传
    PWR_ACT_SHORT,          // 短按（400 ms–3 s）松手：不动作，只回报给上层打日志
} pwr_action_t;

typedef struct {
    bool     armed;         // false = 开机那次按压，只放行不动作
    bool     pressed;       // 上一次采样电平
    bool     woke;          // 本次按压已触发唤醒
    bool     off_sent;      // 本次按压已触发断电
    uint32_t t_press;       // 按下时刻（ms）
} pwr_logic_t;

// armed 传 false 表示"上电时按键就是按下的"，松手后自动放行。
void         pwr_logic_init(pwr_logic_t *st, bool armed);
pwr_action_t pwr_logic_tick(pwr_logic_t *st, bool now_pressed, uint32_t now_ms);
