#include "provision.h"
#include "app_config.h"

#include <esp_event.h>
#include <esp_http_server.h>
#include <esp_log.h>
#include <esp_mac.h>
#include <esp_netif.h>
#include <esp_system.h>
#include <esp_wifi.h>
#include <nvs.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include <stdio.h>
#include <string.h>

static const char *TAG = "prov";

#define PROV_AP_PASS "butler1234"

static httpd_handle_t s_srv = NULL;
static int s_active = 0;

int provision_active(void)
{
    return s_active;
}

static void url_decode(char *s)
{
    char *w = s;
    for (char *r = s; *r; r++) {
        if (*r == '+') {
            *w++ = ' ';
        } else if (*r == '%' && r[1] && r[2]) {
            int hi = r[1] <= '9' ? r[1] - '0' : (r[1] | 0x20) - 'a' + 10;
            int lo = r[2] <= '9' ? r[2] - '0' : (r[2] | 0x20) - 'a' + 10;
            *w++ = (char)((hi << 4) | lo);
            r += 2;
        } else {
            *w++ = *r;
        }
    }
    *w = '\0';
}

static int form_value(const char *body, const char *key, char *out, size_t len)
{
    const char *p = strstr(body, key);
    if (!p) return -1;
    p += strlen(key);
    if (*p != '=') return -1;
    p++;
    const char *e = strchr(p, '&');
    size_t n = e ? (size_t)(e - p) : strlen(p);
    if (n >= len) n = len - 1;
    memcpy(out, p, n);
    out[n] = '\0';
    url_decode(out);
    return 0;
}

static esp_err_t get_root(httpd_req_t *req)
{
    char host[64] = "";
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) == ESP_OK) {
        size_t l = sizeof(host);
        nvs_get_str(h, NVS_KEY_HOST, host, &l);
        nvs_close(h);
    }

    char page[1024];
    snprintf(page, sizeof(page),
             "<!doctype html><meta charset=utf-8><title>Butler M35 配网</title>"
             "<style>body{font-family:sans-serif;margin:24px;background:#111;color:#eee}"
             "input{width:100%%;padding:10px;margin:6px 0 14px;box-sizing:border-box}"
             "button{width:100%%;padding:12px;background:#2f7d4f;color:#fff;border:0}</style>"
             "<h2>Butler M35 配网</h2>"
             "<form method=POST action=/save>"
             "Wi-Fi 名称<input name=ssid required>"
             "Wi-Fi 密码<input name=pass type=password>"
             "主机地址<input name=host value=\"%s\" placeholder=192.168.1.10:8421>"
             "<button type=submit>保存并重启</button></form>", host);
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    return httpd_resp_send(req, page, HTTPD_RESP_USE_STRLEN);
}

static void reboot_task(void *arg)
{
    vTaskDelay(pdMS_TO_TICKS(1200));
    esp_restart();
}

static esp_err_t post_save(httpd_req_t *req)
{
    char body[512];
    int n = httpd_req_recv(req, body, sizeof(body) - 1);
    if (n <= 0) return httpd_resp_send_500(req);
    body[n] = '\0';

    char ssid[33] = "", pass[65] = "", host[64] = "";
    if (form_value(body, "ssid", ssid, sizeof(ssid)) != 0 || !ssid[0]) {
        httpd_resp_set_status(req, "400 Bad Request");
        return httpd_resp_sendstr(req, "缺少 ssid");
    }
    form_value(body, "pass", pass, sizeof(pass));
    form_value(body, "host", host, sizeof(host));

    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_str(h, NVS_KEY_SSID, ssid);
        nvs_set_str(h, NVS_KEY_PASS, pass);
        if (host[0]) nvs_set_str(h, NVS_KEY_HOST, host);
        nvs_commit(h);
        nvs_close(h);
    }

    httpd_resp_set_type(req, "text/html; charset=utf-8");
    httpd_resp_sendstr(req, "<meta charset=utf-8><h3>已保存，正在重启…</h3>");
    xTaskCreate(reboot_task, "prov_rb", 2048, NULL, 3, NULL);
    return ESP_OK;
}

int provision_start(void)
{
    if (s_active) return 0;

    esp_netif_init();
    esp_event_loop_create_default();
    esp_netif_create_default_wifi_ap();

    wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    esp_err_t err = esp_wifi_init(&init);
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        ESP_LOGE(TAG, "wifi init: %s", esp_err_to_name(err));
        return -1;
    }
    esp_wifi_stop();

    uint8_t mac[6] = { 0 };
    esp_read_mac(mac, ESP_MAC_WIFI_SOFTAP);
    char ssid[32];
    snprintf(ssid, sizeof(ssid), "M35-%02X%02X", mac[4], mac[5]);

    wifi_config_t cfg = { 0 };
    strncpy((char *)cfg.ap.ssid, ssid, sizeof(cfg.ap.ssid) - 1);
    strncpy((char *)cfg.ap.password, PROV_AP_PASS, sizeof(cfg.ap.password) - 1);
    cfg.ap.ssid_len = (uint8_t)strlen(ssid);
    cfg.ap.max_connection = 2;
    cfg.ap.authmode = WIFI_AUTH_WPA2_PSK;

    if (esp_wifi_set_mode(WIFI_MODE_AP) != ESP_OK ||
        esp_wifi_set_config(WIFI_IF_AP, &cfg) != ESP_OK ||
        esp_wifi_start() != ESP_OK) {
        ESP_LOGE(TAG, "AP start failed");
        return -1;
    }

    httpd_config_t hc = HTTPD_DEFAULT_CONFIG();
    hc.server_port = 80;
    hc.lru_purge_enable = true;
    if (httpd_start(&s_srv, &hc) != ESP_OK) {
        ESP_LOGE(TAG, "httpd start failed");
        return -1;
    }

    const httpd_uri_t root = { .uri = "/", .method = HTTP_GET, .handler = get_root };
    const httpd_uri_t save = { .uri = "/save", .method = HTTP_POST, .handler = post_save };
    httpd_register_uri_handler(s_srv, &root);
    httpd_register_uri_handler(s_srv, &save);

    s_active = 1;
    ESP_LOGI(TAG, "provision AP %s pass %s -> http://192.168.4.1/",
             ssid, PROV_AP_PASS);
    return 0;
}
