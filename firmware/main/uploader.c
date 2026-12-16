#include "uploader.h"
#include "app_config.h"
#include "audio.h"
#include "board_pins.h"
#include "pairing.h"
#include "provision.h"
#include "storage.h"
#include "wav.h"

#include <esp_http_client.h>
#include "net.h"
#include <esp_log.h>
#include <esp_mac.h>
#include <esp_system.h>
#include <nvs.h>

#include <stdio.h>
#include <string.h>

static const char *TAG = "uploader";

static char s_host[64] = "192.168.1.10:8421";
static char s_node[16] = "M35-000000";
static volatile bool s_online = false;
static uint8_t s_token[PAIR_TOKEN_LEN];
static bool s_paired = false;

int uploader_init(void)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) == ESP_OK) {
        size_t len = sizeof(s_host);
        nvs_get_str(h, NVS_KEY_HOST, s_host, &len);
        nvs_close(h);
    }

    uint8_t mac[6] = { 0 };
    esp_read_mac(mac, ESP_MAC_WIFI_STA);
    snprintf(s_node, sizeof(s_node), "M35-%02X%02X%02X", mac[3], mac[4], mac[5]);

    s_paired = (provision_token(s_token) == 0);
    ESP_LOGI(TAG, "node=%s host=%s paired=%d", s_node, s_host, (int)s_paired);
    if (!s_paired) {
        ESP_LOGW(TAG, "未配对：上传不带签名，主机默认会拒绝（403）");
    }
    return 0;
}

bool uploader_online(void)
{
    return s_online;
}

/* 把主机地址拼成完整 URL；host 里带不带 http:// 都能用 */
static void build_url(char *out, size_t len, const char *path)
{
    if (strncmp(s_host, "http", 4) == 0) {
        snprintf(out, len, "%s%s", s_host, path);
    } else {
        snprintf(out, len, "http://%s%s", s_host, path);
    }
}

/* 单次尝试：成功返回 0，失败返回 HTTP 码或 -1 */
static int post_file_once(const char *url, uint32_t seq, const char *path,
                          uint32_t size)
{
    esp_http_client_config_t cfg = {
        .url = url,
        .method = HTTP_METHOD_POST,
        .timeout_ms = UPLOAD_TIMEOUT_MS,
        .buffer_size = 2048,
        .buffer_size_tx = 2048,
    };
    esp_http_client_handle_t cli = esp_http_client_init(&cfg);
    if (!cli) return -1;

    char hdr[32];
    snprintf(hdr, sizeof(hdr), "%lu", (unsigned long)seq);
    esp_http_client_set_header(cli, "X-Node-Id", s_node);
    esp_http_client_set_header(cli, "X-Seq", hdr);
    esp_http_client_set_header(cli, "X-Kind", "audio");
    esp_http_client_set_header(cli, "Content-Type", "audio/wav");

    /* Authorization: M35 <node>:<seq>:<hmac_hex>
     * 签名串 = POST\n/ingest\n<node>\n<seq>\n<kind>，key 是配对 token */
    if (s_paired) {
        char mac[PAIR_TOKEN_HEX_LEN];
        char auth[128];
        pair_sign_hex(s_token, "POST", "/ingest", s_node, seq, "audio", mac);
        snprintf(auth, sizeof(auth), "M35 %s:%lu:%s", s_node,
                 (unsigned long)seq, mac);
        esp_http_client_set_header(cli, "Authorization", auth);
        memset(mac, 0, sizeof(mac));
    }

    FILE *fp = fopen(path, "rb");
    if (!fp) {
        esp_http_client_cleanup(cli);
        return -1;
    }

    esp_err_t err = esp_http_client_open(cli, size);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "open %s failed: %s", url, esp_err_to_name(err));
        fclose(fp);
        esp_http_client_cleanup(cli);
        return -1;
    }

    static char buf[2048];
    uint32_t sent = 0;
    while (sent < size) {
        size_t n = fread(buf, 1, sizeof(buf), fp);
        if (n == 0) break;
        int w = esp_http_client_write(cli, buf, n);
        if (w <= 0) {
            ESP_LOGW(TAG, "write stalled at %lu/%lu", (unsigned long)sent,
                     (unsigned long)size);
            err = ESP_FAIL;
            break;
        }
        sent += (uint32_t)w;
    }
    fclose(fp);

    if (err == ESP_OK) {
        int hdr_len = esp_http_client_fetch_headers(cli);
        int code = esp_http_client_get_status_code(cli);
        ESP_LOGI(TAG, "POST seq=%lu -> %d (hdr %d)", (unsigned long)seq, code, hdr_len);
        esp_http_client_cleanup(cli);
        return code;
    }

    esp_http_client_cleanup(cli);
    return -1;
}

int uploader_push_pending(void)
{
    uint32_t seq = 0;
    char path[300];
    if (!storage_pick_pending(&seq, path, sizeof(path))) return 0;

    FILE *fp = fopen(path, "rb");
    if (!fp) return -1;
    fseek(fp, 0, SEEK_END);
    uint32_t size = (uint32_t)ftell(fp);
    fclose(fp);

    char url[128];
    build_url(url, sizeof(url), "/ingest");

    static const int backoff[] = UPLOAD_RETRY_MS;
    int code = -1;
    for (int attempt = 0; attempt < UPLOAD_RETRY_COUNT && net_connected(); attempt++) {
        code = post_file_once(url, seq, path, size);
        if (code == 200 || code == 409) {
            storage_mark_done(seq);
            s_online = true;
            return 1;
        }
        s_online = false;
        int wait_ms = backoff[attempt < 3 ? attempt : 2];
        ESP_LOGW(TAG, "retry %d/%d in %d ms (code %d)", attempt + 1,
                 UPLOAD_RETRY_COUNT, wait_ms, code);
        vTaskDelay(pdMS_TO_TICKS(wait_ms));
    }
    return -1;
}

int uploader_fetch_speech(void)
{
    char url[128];
    build_url(url, sizeof(url), "/speak");

    esp_http_client_config_t cfg = {
        .url = url,
        .method = HTTP_METHOD_GET,
        .timeout_ms = 20000,
        .buffer_size = 2048,
    };
    esp_http_client_handle_t cli = esp_http_client_init(&cfg);
    if (!cli) return -1;

    esp_http_client_set_header(cli, "X-Node-Id", s_node);
    if (esp_http_client_open(cli, 0) != ESP_OK) {
        esp_http_client_cleanup(cli);
        return -1;
    }
    esp_http_client_fetch_headers(cli);
    if (esp_http_client_get_status_code(cli) != 200) {
        ESP_LOGW(TAG, "/speak -> %d", esp_http_client_get_status_code(cli));
        esp_http_client_close(cli);
        esp_http_client_cleanup(cli);
        return -1;
    }

    audio_tx_enable(true);

    /* 先吃掉 44 字节 WAV 头，然后按 16bit 裸 PCM 流喂功放 */
    uint8_t head[44];
    size_t hn = 0;
    while (hn < sizeof(head)) {
        int n = esp_http_client_read(cli, (char *)head + hn, sizeof(head) - hn);
        if (n <= 0) break;
        hn += n;
    }

    static int16_t pcm[APP_FRAME_SAMPLES];
    while (true) {
        int n = esp_http_client_read(cli, (char *)pcm, sizeof(pcm));
        if (n <= 0) break;
        size_t frames = n / 2;
        if (audio_write_s16(pcm, frames) != 0) break;
    }

    audio_tx_enable(false);
    esp_http_client_close(cli);
    esp_http_client_cleanup(cli);
    return 0;
}

/* 问主机：现在要不要我说话。主机回 {"speak":1} 就拉到一段语音 */
int uploader_poll_command(bool *speak)
{
    if (!net_connected()) return -1;
    char url[128];
    build_url(url, sizeof(url), "/command");

    esp_http_client_config_t cfg = {
        .url = url,
        .method = HTTP_METHOD_GET,
        .timeout_ms = 5000,
        .buffer_size = 512,
    };
    esp_http_client_handle_t cli = esp_http_client_init(&cfg);
    if (!cli) return -1;
    esp_http_client_set_header(cli, "X-Node-Id", s_node);

    int ret = -1;
    if (esp_http_client_open(cli, 0) == ESP_OK) {
        esp_http_client_fetch_headers(cli);
        char body[128] = { 0 };
        int n = esp_http_client_read(cli, body, sizeof(body) - 1);
        if (n > 0 && esp_http_client_get_status_code(cli) == 200) {
            if (speak) *speak = (strstr(body, "\"speak\":1") != NULL);
            ret = 0;
        }
        esp_http_client_close(cli);
    }
    esp_http_client_cleanup(cli);
    return ret;
}

/* 供 main 里的短按复用：先问 /command，有活再拉语音 */
int uploader_playback_if_requested(void)
{
    bool speak = false;
    if (uploader_poll_command(&speak) != 0) return -1;
    return speak ? uploader_fetch_speech() : 0;
}

/* 开机握手：拉一小段 JSON，主机侧用它告诉设备"这轮从哪继续、语速多少"。
 * 拿不到不算故障（主机还没起、或者没配对），返回 -1 让调用方只打日志。 */
int uploader_fetch_bootstrap(char *buf, size_t len)
{
    if (!buf || len < 2) return -1;
    buf[0] = '\0';
    if (!net_connected()) return -1;

    char url[128];
    build_url(url, sizeof(url), "/bootstrap");

    esp_http_client_config_t cfg = {
        .url = url,
        .method = HTTP_METHOD_GET,
        .timeout_ms = 6000,
        .buffer_size = 512,
    };
    esp_http_client_handle_t cli = esp_http_client_init(&cfg);
    if (!cli) return -1;
    esp_http_client_set_header(cli, "X-Node-Id", s_node);

    int ret = -1;
    if (esp_http_client_open(cli, 0) == ESP_OK) {
        esp_http_client_fetch_headers(cli);
        int code = esp_http_client_get_status_code(cli);
        if (code == 200) {
            int n = esp_http_client_read(cli, buf, (int)(len - 1));
            if (n > 0) {
                buf[n] = '\0';
                ret = 0;
            }
        } else {
            ESP_LOGI(TAG, "/bootstrap -> %d（未配对或主机未起，跳过）", code);
        }
        esp_http_client_close(cli);
    }
    esp_http_client_cleanup(cli);
    return ret;
}
