// power.h —— MAX17048 电量 + BQ25100 充电状态（充电电流 375mA）
#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    uint16_t millivolt;      // 电池电压
    uint8_t  soc_percent;    // 0..100
    bool     charging;
} power_info_t;

int  power_init(void);
int  power_read(power_info_t *out);

/* 低电策略：<5% 停录音只保留上传；<15% 提示 */
bool power_should_stop_recording(void);
