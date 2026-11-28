// imu.h —— LIS2DW12：V1.3 起 INT1 接 GPIO1，数据就绪走中断；保留轮询兜底
#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    int16_t x, y, z;        // mg
    bool    moving;         // 是否超过“在动”阈值
} imu_sample_t;

int  imu_init(void);
int  imu_read(imu_sample_t *out);
bool imu_shaken(void);      // 最近 1 秒内检测到晃动（“摇一摇”标记）

/* V1.3：等待 INT1 数据就绪；未接中断时返回 -1，调用方退化为定时轮询 */
int  imu_wait_event(uint32_t timeout_ms);
