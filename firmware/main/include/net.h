// net.h —— Wi-Fi STA 连接（SSID/密码存 NVS，掉线自动重连）
#pragma once

#include <stdbool.h>

int  net_start(void);
bool net_connected(void);
const char *net_ip(void);
