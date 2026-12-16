#include "net.h"
#include "app_config.h"

#include <esp_event.h>
#include <esp_log.h>
#include <esp_netif.h>
#include <esp_wifi.h>
#include <nvs.h>

#include <string.h>

static const char *TAG = "net";

static volatile bool s_connected = false;
static char s_ip[16] = "0.0.0.0";
static char s_host_ip[16] = "0.0.0.0";
static bool s_hotspot = false;
static link_tier_t s_tier = LINK_NONE;

/* 把 NVS 里的 "192.168.1.10:8421" / "http://192.168.1.10:8421" 抠成纯 IP */
static void parse_host_ip(const char *host, char *out, size_t len)
{
    const char *p = host;
    if (!p || !out || len < 8) return;
    if (strncmp(p, "http://", 7) == 0) p += 7;
    else if (strncmp(p, "https://", 8) == 0) p += 8;
    size_t i = 0;
    while (p[i] && p[i] != ':' && p[i] != '/' && i < len - 1) {
        out[i] = p[i];
        i++;
    }
    out[i] = '\0';
}

/* 联网状态变化时重算档位并打日志（档位只在这里改，别处只读） */
static void refresh_tier(void)
{
    bool same = link_same_subnet_24(s_ip, s_host_ip);
    s_tier = link_tier_for(s_connected, s_hotspot, same);
    ESP_LOGI(TAG, "link tier=%s (dev=%s host=%s same_subnet=%d hotspot=%d)",
             link_tier_name(s_tier), s_ip, s_host_ip, (int)same, (int)s_hotspot);
}

static void on_wifi_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        esp_wifi_connect();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        s_connected = false;
        strcpy(s_ip, "0.0.0.0");
        s_tier = LINK_NONE;
        ESP_LOGW(TAG, "disconnected, retry in 3 s");
        vTaskDelay(pdMS_TO_TICKS(3000));
        esp_wifi_connect();
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *ev = (ip_event_got_ip_t *)data;
        snprintf(s_ip, sizeof(s_ip), IPSTR, IP2STR(&ev->ip_info.ip));
        s_connected = true;
        ESP_LOGI(TAG, "got ip %s", s_ip);
        refresh_tier();
    }
}

int net_start(void)
{
    char ssid[33] = { 0 }, pass[65] = { 0 };
    nvs_handle_t h;
    char host[96] = { 0 };
    if (nvs_open(NVS_NS, NVS_READONLY, &h) == ESP_OK) {
        size_t l = sizeof(ssid);
        nvs_get_str(h, NVS_KEY_SSID, ssid, &l);
        l = sizeof(pass);
        nvs_get_str(h, NVS_KEY_PASS, pass, &l);
        l = sizeof(host);
        nvs_get_str(h, NVS_KEY_HOST, host, &l);
        int8_t hs = 0;
        if (nvs_get_i8(h, NVS_KEY_HOTSPOT, &hs) == ESP_OK) s_hotspot = hs != 0;
        nvs_close(h);
    }
    parse_host_ip(host, s_host_ip, sizeof(s_host_ip));
    if (ssid[0] == '\0') {
        ESP_LOGW(TAG, "no SSID in NVS (%s/%s), 只做本地存储", NVS_NS, NVS_KEY_SSID);
        return -1;
    }

    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_create_default_wifi_sta();

    wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&init));

    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID,
                                               on_wifi_event, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP,
                                               on_wifi_event, NULL));

    wifi_config_t cfg = { 0 };
    strncpy((char *)cfg.sta.ssid, ssid, sizeof(cfg.sta.ssid) - 1);
    strncpy((char *)cfg.sta.password, pass, sizeof(cfg.sta.password) - 1);
    cfg.sta.threshold.authmode = WIFI_AUTH_WPA2_PSK;
    cfg.sta.sae_pwe_h2e = WPA3_SAE_PWE_BOTH;

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &cfg));
    ESP_ERROR_CHECK(esp_wifi_start());
    esp_wifi_set_ps(WIFI_PS_MIN_MODEM);       // 省电但保持可达

    ESP_LOGI(TAG, "STA start, ssid=%s hotspot=%d", ssid, (int)s_hotspot);
    if (!link_tier_available(LINK_ESIM)) {
        ESP_LOGI(TAG, "eSIM 档不可用（V2 无 modem）：优先 wifi > 热点 > eSIM，实际只有前两档");
    }
    return 0;
}

bool net_connected(void)
{
    return s_connected;
}

const char *net_ip(void)
{
    return s_ip;
}

/* ---------------- 链路分档对外接口 ---------------- */

link_tier_t net_tier(void)
{
    return s_tier;
}

const char *net_tier_name(void)
{
    return link_tier_name(s_tier);
}

uint32_t net_present_mask(void)
{
    if (!s_connected) return 0;
    /* 热点与 Wi-Fi 互斥；LINK_ESIM 永远不置位（无硬件），交给 link_choose 也会被跳过 */
    if (s_hotspot) return LINK_BIT(LINK_HOTSPOT);
    bool same = link_same_subnet_24(s_ip, s_host_ip);
    return same ? LINK_BIT(LINK_LAN_DIRECT) : LINK_BIT(LINK_LAN_RELAY);
}

bool net_hotspot(void)
{
    return s_hotspot;
}

void net_set_hotspot(bool on)
{
    s_hotspot = on;
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_i8(h, NVS_KEY_HOTSPOT, on ? 1 : 0);
        nvs_commit(h);
        nvs_close(h);
    }
    refresh_tier();
}

const char *net_host_ip(void)
{
    return s_host_ip;
}
