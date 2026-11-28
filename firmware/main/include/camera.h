// camera.h —— OV2640 DVP 抓拍（PWDN/RST 走 AW9523B，SCCB 走 IO8/IO9）
#pragma once

#include <stdbool.h>
#include <stddef.h>

int  camera_init(void);
bool camera_ready(void);

/* 抓一张 JPEG 存到 /sdcard，返回 0 成功。path 可为 NULL 用默认命名 */
int camera_capture_jpeg(char *path, size_t len);

void camera_powerdown(void);
