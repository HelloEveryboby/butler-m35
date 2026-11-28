// ota.h —— V1.3：A/B 双分区 HTTPS/HTTP OTA
#pragma once

#include <stdbool.h>

/* 启动 OTA 后台任务；url 形如 http://192.168.1.10:8421/m35.bin。
 * 成功返回 0，任务结束后自动重启到新分区。 */
int  ota_start(const char *url);

/* 是否正在升级（期间不要断电 / 不要进深度睡眠） */
bool ota_running(void);
