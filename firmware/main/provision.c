// provision.c —— SoftAP 配对（V2.2）
//
// 流程：首次启动生成 dev_secret + 6 位配对码 → 热点用一次性随机密码 →
// 主机 POST /pair 带配对码 → 校验通过发 token（存 NVS）→ 重启进正常模式。
// 已配对后 /pair 直接 403，重配必须走串口 `pair reset`（物理接触视为可信）。
#include "provision.h"
#include "app_config.h"
#include "pairing.h"

#include <esp_event.h>
#include <esp_http_server.h>
#include <esp_log.h>
#include <esp_mac.h>
#include <esp_netif.h>
#include <esp_random.h>
#include <esp_system.h>
#include <esp_wifi.h>
#include <nvs.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include <stdio.h>
#include <string.h>

static const char *TAG = "prov";

static httpd_handle_t s_srv = NULL;
static int s_active = 0;
static char s_ap_pass[PAIR_AP_PASS_LEN + 1] = "";
static char s_code[PAIR_CODE_LEN + 1] = "";
static pair_lock_t s_lock;

int provision_active(void)
{
    return s_active;
}

const char *provision_ap_pass(void)
{
    return s_ap_pass;
}

const char *provision_pair_code(void)
{
    return s_code;
}

static void esp_rng(void *ctx, uint8_t *buf, size_t len)
{
    (void)ctx;
    esp_fill_random(buf, len);
}

/* ---------------- NVS 里的配对状态 ---------------- */

bool provision_paired(void)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) != ESP_OK) return false;
    size_t len = 0;
    bool ok = (nvs_get_blob(h, NVS_KEY_TOKEN, NULL, &len) == ESP_OK &&
               len == PAIR_TOKEN_LEN);
    nvs_close(h);
    return ok;
}

int provision_token(uint8_t out[32])
{
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) != ESP_OK) return -1;
    size_t len = PAIR_TOKEN_LEN;
    esp_err_t err = nvs_get_blob(h, NVS_KEY_TOKEN, out, &len);
    nvs_close(h);
    return (err == ESP_OK && len == PAIR_TOKEN_LEN) ? 0 : -1;
}

int provision_token_hex(char out[65])
{
    uint8_t raw[PAIR_TOKEN_LEN];
    out[0] = '\0';
    if (provision_token(raw) != 0) return -1;
    pair_hex_encode(raw, PAIR_TOKEN_LEN, out);
    memset(raw, 0, sizeof(raw));
    return 0;
}

static void node_name(char *out, size_t len)
{
    uint8_t mac[6] = { 0 };
    esp_read_mac(mac, ESP_MAC_WIFI_STA);
    snprintf(out, len, "M35-%02X%02X%02X", mac[3], mac[4], mac[5]);
}

int provision_pair_init(void)
{
    uint8_t secret[PAIR_SECRET_LEN];
    char code[PAIR_CODE_LEN + 1] = "";
    bool created = false;

    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) != ESP_OK) {
        ESP_LOGE(TAG, "nvs open failed, pairing disabled");
        return -1;
    }

    size_t slen = sizeof(secret);
    if (nvs_get_blob(h, NVS_KEY_SECRET, secret, &slen) != ESP_OK ||
        slen != PAIR_SECRET_LEN) {
        esp_fill_random(secret, sizeof(secret));
        nvs_set_blob(h, NVS_KEY_SECRET, secret, sizeof(secret));
        created = true;
    }

    size_t clen = sizeof(code);
    if (nvs_get_str(h, NVS_KEY_CODE, code, &clen) != ESP_OK || !code[0]) {
        pair_code_gen(esp_rng, NULL, code);
        nvs_set_str(h, NVS_KEY_CODE, code);
        created = true;
    }
    nvs_commit(h);
    nvs_close(h);

    memset(secret, 0, sizeof(secret));
    memcpy(s_code, code, sizeof(s_code));
    pair_lock_init(&s_lock);

    if (created) {
        ESP_LOGI(TAG, "首次启动：已生成 dev_secret / pair_code");
    }

    char node[16];
    node_name(node, sizeof(node));
    /* 显眼打一行，用户不用翻日志 */
    printf("\n========================================\n"
           "  Butler M35 %s\n"
           "  配对码: %s\n"
           "  （串口输入 pair code 可再次显示）\n"
           "========================================\n\n", node, s_code);
    ESP_LOGW(TAG, "配对码: %s", s_code);
    return 0;
}

int provision_pair_reset(void)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) != ESP_OK) return -1;
    nvs_erase_key(h, NVS_KEY_TOKEN);
    nvs_commit(h);
    nvs_close(h);
    pair_lock_init(&s_lock);
    ESP_LOGW(TAG, "token 已清除，重启后回到待配网");
    return 0;
}

/* ---------------- 表单解析 ---------------- */

static void url_decode(char *s)
{
    char *w = s;
    for (char *r = s; *r; r++) {
        if (*r == '+') {
            *w++ = ' ';
        } else if (*r == '%' && r[1] && r[2]) {
            int hi = r[1] <= '9' ? r[1] - '0' : (r[1] | 0x20) - 'a' + 10;
            int lo = r[2] <= '9' ? r[2] - '0' : (r[2] | 0x20) - 'a' + 10;
            if (hi < 0 || hi > 15 || lo < 0 || lo > 15) {
                *w++ = *r;
                continue;
            }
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

/* ---------------- HTTP 处理 ---------------- */

static esp_err_t send_json(httpd_req_t *req, const char *status, const char *body)
{
    httpd_resp_set_status(req, status);
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_send(req, body, HTTPD_RESP_USE_STRLEN);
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

    char page[1280];
    snprintf(page, sizeof(page),
             "<!doctype html><meta charset=utf-8><title>Butler M35 配对</title>"
             "<style>body{font-family:sans-serif;margin:24px;background:#111;color:#eee}"
             "input{width:100%%;padding:10px;margin:6px 0 14px;box-sizing:border-box}"
             "button{width:100%%;padding:12px;background:#2f7d4f;color:#fff;border:0}"
             ".c{font-family:monospace;font-size:28px;letter-spacing:6px}</style>"
             "<h2>Butler M35 配对</h2>"
             "<p>配对码在设备串口日志里，也可以串口输入 <code>pair code</code> 查看。</p>"
             "<form method=POST action=/pair>"
             "配对码<input class=c name=code inputmode=numeric maxlength=6 required>"
             "Wi-Fi 名称<input name=ssid required>"
             "Wi-Fi 密码<input name=pass type=password>"
             "主机地址<input name=host value=\"%s\" placeholder=192.168.1.10:8421>"
             "<button type=submit>配对并重启</button></form>", host);
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    return httpd_resp_send(req, page, HTTPD_RESP_USE_STRLEN);
}

static void reboot_task(void *arg)
{
    (void)arg;
    vTaskDelay(pdMS_TO_TICKS(1200));
    esp_restart();
}

static uint32_t now_ms(void)
{
    return (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS);
}

static esp_err_t post_pair(httpd_req_t *req)
{
    if (provision_paired()) {
        return send_json(req, "403 Forbidden",
                         "{\"err\":\"already paired\",\"hint\":\"串口 pair reset\"}");
    }
    if (pair_lock_locked(&s_lock, now_ms())) {
        httpd_resp_set_hdr(req, "Retry-After", "60");
        return send_json(req, "429 Too Many Requests", "{\"err\":\"locked\"}");
    }

    char body[512];
    int n = httpd_req_recv(req, body, sizeof(body) - 1);
    if (n <= 0) return httpd_resp_send_500(req);
    body[n] = '\0';

    char code[16] = "", ssid[33] = "", pass[65] = "", host[64] = "";
    if (form_value(body, "code", code, sizeof(code)) != 0 || !code[0]) {
        return send_json(req, "400 Bad Request", "{\"err\":\"missing code\"}");
    }
    if (form_value(body, "ssid", ssid, sizeof(ssid)) != 0 || !ssid[0]) {
        return send_json(req, "400 Bad Request", "{\"err\":\"missing ssid\"}");
    }
    form_value(body, "pass", pass, sizeof(pass));
    form_value(body, "host", host, sizeof(host));

    if (!pair_code_ok(code, s_code)) {
        pair_lock_fail(&s_lock, now_ms());
        ESP_LOGW(TAG, "配对码错误（第 %d 次）", (int)s_lock.fails);
        return send_json(req, "403 Forbidden", "{\"err\":\"bad code\"}");
    }
    pair_lock_ok(&s_lock);

    uint8_t token[PAIR_TOKEN_LEN];
    char hex[PAIR_TOKEN_HEX_LEN];
    pair_token_gen(esp_rng, NULL, token, hex);

    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) != ESP_OK) {
        memset(token, 0, sizeof(token));
        return send_json(req, "500 Internal Server Error", "{\"err\":\"nvs\"}");
    }
    esp_err_t err = nvs_set_blob(h, NVS_KEY_TOKEN, token, PAIR_TOKEN_LEN);
    if (err == ESP_OK) err = nvs_set_str(h, NVS_KEY_SSID, ssid);
    if (err == ESP_OK && pass[0]) err = nvs_set_str(h, NVS_KEY_PASS, pass);
    if (err == ESP_OK && host[0]) err = nvs_set_str(h, NVS_KEY_HOST, host);
    if (err == ESP_OK) err = nvs_commit(h);
    nvs_close(h);

    if (err != ESP_OK) {
        memset(token, 0, sizeof(token));
        return send_json(req, "500 Internal Server Error", "{\"err\":\"nvs write\"}");
    }

    char node[16];
    node_name(node, sizeof(node));
    ESP_LOGI(TAG, "配对成功 node=%s，1.2 s 后重启", node);

    char resp[160];
    snprintf(resp, sizeof(resp), "{\"node\":\"%s\",\"token\":\"%s\"}", node, hex);
    send_json(req, "200 OK", resp);
    memset(token, 0, sizeof(token));
    memset(hex, 0, sizeof(hex));

    if (xTaskCreate(reboot_task, "prov_rb", 2048, NULL, 3, NULL) != pdPASS) {
        ESP_LOGE(TAG, "reboot task create failed");
    }
    return ESP_OK;
}

/* ---------------- 启动 ---------------- */

int provision_start(void)
{
    if (s_active) return 0;

    pair_ap_pass_gen(esp_rng, NULL, s_ap_pass);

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
    strncpy((char *)cfg.ap.password, s_ap_pass, sizeof(cfg.ap.password) - 1);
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
    const httpd_uri_t pair = { .uri = "/pair", .method = HTTP_POST, .handler = post_pair };
    httpd_register_uri_handler(s_srv, &root);
    httpd_register_uri_handler(s_srv, &pair);

    s_active = 1;
    printf("\n热点 %s  密码 %s\n浏览器打开 http://192.168.4.1/ 输入配对码 %s\n\n",
           ssid, s_ap_pass, s_code);
    ESP_LOGW(TAG, "provision AP %s pass %s (一次性，重启即失效)", ssid, s_ap_pass);
    return 0;
}