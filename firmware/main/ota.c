#include "ota.h"
#include "ir.h"
#include "nfc.h"

#include <esp_https_ota.h>
#include <esp_log.h>
#include <esp_system.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include <stdlib.h>
#include <string.h>

static const char *TAG = "ota";
static volatile bool s_running = false;

bool ota_running(void)
{
    return s_running;
}

static void ota_task(void *arg)
{
    char *url = (char *)arg;
    s_running = true;
    ESP_LOGI(TAG, "OTA start: %s", url);
    nfc_stop();
    ir_stop();

    esp_http_client_config_t http = {
        .url = url,
        .timeout_ms = 20000,
        .keep_alive_enable = true,
    };
    esp_https_ota_config_t cfg = { .http_config = &http };

    esp_err_t err = esp_https_ota(&cfg);
    if (err == ESP_OK) {
        ESP_LOGI(TAG, "OTA image verified, rebooting...");
        vTaskDelay(pdMS_TO_TICKS(500));
        esp_restart();
    }

    ESP_LOGE(TAG, "OTA failed: %s", esp_err_to_name(err));
    s_running = false;
    nfc_init();
    ir_init();
    free(url);
    vTaskDelete(NULL);
}

int ota_start(const char *url)
{
    if (!url || !url[0]) return -1;
    if (s_running) return -1;

    char *copy = strdup(url);
    if (!copy) return -1;

    if (xTaskCreate(ota_task, "ota", 8192, copy, 4, NULL) != pdPASS) {
        free(copy);
        return -1;
    }
    return 0;
}
