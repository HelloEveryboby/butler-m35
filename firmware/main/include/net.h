// net.h —— Wi-Fi STA 连接（SSID/密码存 NVS，掉线自动重连）+ 链路分档
//
// 分档规则见 link_policy.h：同网直连 > 跨网中继 > 手机热点 > eSIM（V2 无 modem）。
// 设备与主机是否同网，靠比较设备 IP 与 NVS 里主机 IP 的前三段判断。
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "link_policy.h"

int  net_start(void);
bool net_connected(void);
const char *net_ip(void);

/* ---------------- 链路分档 ---------------- */
link_tier_t net_tier(void);                 // 当前档位；未联网为 LINK_NONE
const char *net_tier_name(void);            // 档位字符串，便于日志
uint32_t    net_present_mask(void);         // 当前"在场"的档位位图，交给 link_choose 选
bool        net_hotspot(void);              // 是否被标为"连着手机热点"
void        net_set_hotspot(bool on);       // 标记并写 NVS（下次开机仍生效）
const char *net_host_ip(void);              // NVS 里主机地址去掉端口后的 IP
