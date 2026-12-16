// link_policy.h —— 链路分档：同网 Wi-Fi > 跨网中继 > 手机热点 > eSIM
//
// 对齐需求里的"远程连接方面"：一是 eSIM，二是手机热点，三是同 / 不同一个 Wi-Fi；
// 优先级 wifi > 热点 > eSIM。
//
// 硬事实：M35 V2 板上**没有蜂窝模块**（BOM 与网表里没有 modem / SIM 座），所以
// LINK_HOTSPOT 之后的那一档在 link_tier_available() 里恒为 false。等 V3 上了
// SIM7080G / A7670 之类的模组，只改这一张表，选路代码不用动。
#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    LINK_NONE = 0,          // 未联网
    LINK_LAN_DIRECT = 1,    // 同网直连（设备与主机同网段）
    LINK_LAN_RELAY = 2,     // 跨网中继（都连着 Wi-Fi，但不同网）
    LINK_HOTSPOT = 3,       // 手机热点
    LINK_ESIM = 4,          // 蜂窝（V2 硬件不支持）
} link_tier_t;

#define LINK_BIT(t)              (1u << (unsigned)(t))
#define LINK_ALL_BITS            (LINK_BIT(LINK_LAN_DIRECT) | LINK_BIT(LINK_LAN_RELAY) | \
                                  LINK_BIT(LINK_HOTSPOT) | LINK_BIT(LINK_ESIM))

const char  *link_tier_name(link_tier_t tier);
int          link_tier_rank(link_tier_t tier);      // 越小越优先；未知档排最后
bool         link_tier_available(link_tier_t tier);  // 结合硬件能力表
link_tier_t  link_choose(uint32_t present_mask);     // 在"确实可用"的档里挑最优

// 同网判定：给 "192.168.1.20" 与 "192.168.1.10" 这样的点分十进制字符串，
// 按 /24 比较；解析失败一律按"不同网"处理（宁可多绕一次中继，也别错判成直连）。
bool         link_same_subnet_24(const char *ip_a, const char *ip_b);
link_tier_t  link_tier_for(bool connected, bool hotspot, bool same_subnet);
