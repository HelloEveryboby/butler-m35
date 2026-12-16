// link_policy.c —— 纯逻辑，不依赖 ESP-IDF，主机单测直接编。
#include "link_policy.h"

#include <stdio.h>
#include <string.h>

const char *link_tier_name(link_tier_t tier)
{
    switch (tier) {
    case LINK_LAN_DIRECT: return "lan_direct";
    case LINK_LAN_RELAY:  return "lan_relay";
    case LINK_HOTSPOT:    return "hotspot";
    case LINK_ESIM:       return "esim";
    case LINK_NONE:
    default:              return "none";
    }
}

int link_tier_rank(link_tier_t tier)
{
    switch (tier) {
    case LINK_LAN_DIRECT: return 0;
    case LINK_LAN_RELAY:  return 1;
    case LINK_HOTSPOT:    return 2;
    case LINK_ESIM:       return 3;
    case LINK_NONE:
    default:              return 4;
    }
}

bool link_tier_available(link_tier_t tier)
{
    switch (tier) {
    case LINK_LAN_DIRECT:
    case LINK_LAN_RELAY:
    case LINK_HOTSPOT:
        return true;
    case LINK_ESIM:
        return false;   // V2 无 modem：显式不可用，而不是"连不上再说"
    case LINK_NONE:
    default:
        return false;
    }
}

link_tier_t link_choose(uint32_t present_mask)
{
    /* 按优先级从高到低扫一遍，第一个"在场且硬件支持"的就是答案。 */
    static const link_tier_t order[4] = {
        LINK_LAN_DIRECT, LINK_LAN_RELAY, LINK_HOTSPOT, LINK_ESIM,
    };
    for (int i = 0; i < 4; i++) {
        link_tier_t t = order[i];
        if ((present_mask & LINK_BIT(t)) && link_tier_available(t)) return t;
    }
    return LINK_NONE;
}

static bool parse_octets(const char *ip, int out[4])
{
    if (!ip || !out) return false;
    int a = 0, b = 0, c = 0, d = 0;
    char tail = 0;
    /* 只认严格的 a.b.c.d，多余字符直接判失败，避免 "1.2.3.4:8421" 混进来 */
    if (sscanf(ip, "%d.%d.%d.%d%c", &a, &b, &c, &d, &tail) != 4) return false;
    if (a < 0 || a > 255 || b < 0 || b > 255 || c < 0 || c > 255 || d < 0 || d > 255) return false;
    out[0] = a; out[1] = b; out[2] = c; out[3] = d;
    return true;
}

bool link_same_subnet_24(const char *ip_a, const char *ip_b)
{
    int a[4], b[4];
    if (!parse_octets(ip_a, a) || !parse_octets(ip_b, b)) return false;
    return a[0] == b[0] && a[1] == b[1] && a[2] == b[2];
}

link_tier_t link_tier_for(bool connected, bool hotspot, bool same_subnet)
{
    if (!connected) return LINK_NONE;
    if (hotspot) return LINK_HOTSPOT;
    return same_subnet ? LINK_LAN_DIRECT : LINK_LAN_RELAY;
}
