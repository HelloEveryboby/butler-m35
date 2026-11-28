// ir.c —— ESP-IDF 5.1 RMT 红外收发与 NVS 持久化
#include "ir.h"
#include "board_pins.h"
#include "ir_protocol.h"

#include <driver/rmt_encoder.h>
#include <driver/rmt_rx.h>
#include <driver/rmt_tx.h>
#include <esp_attr.h>
#include <esp_log.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/semphr.h>
#include <nvs.h>
#include <nvs_flash.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define IR_RESOLUTION_HZ       500000u
#define IR_TICK_US             2u
#define IR_RX_MEM_SYMBOLS      128u
#define IR_RX_MIN_PULSE_NS     2000u
#define IR_RX_MAX_PULSE_NS     (IR_MAX_GAP_US * 1000u)
#define IR_LEARN_TIMEOUT_MS    2000u
#define IR_TX_TIMEOUT_MS       2500u
#define IR_RMT_DURATION_MAX    32767u
#define IR_NVS_PARTITION       "ctrl"
#define IR_NVS_NAMESPACE       "ir"
#define IR_NAME_MAX            16u

typedef struct {
    char name[IR_NAME_MAX];
    uint16_t size;
    uint8_t used;
} ir_index_entry_t;

typedef struct {
    uint32_t magic;
    uint16_t version;
    uint16_t count;
    ir_index_entry_t entries[32];
} ir_index_t;

#define IR_INDEX_MAGIC  0x49524958u
#define IR_INDEX_VER    1u

static const char *TAG = "ir";
static bool s_inited;
static bool s_available;
static bool s_nvs_ready;
static SemaphoreHandle_t s_lock;
static rmt_channel_handle_t s_tx;
static rmt_channel_handle_t s_rx;
static rmt_encoder_handle_t s_copy_encoder;
static QueueHandle_t s_rx_queue;

static bool valid_name(const char *name)
{
    if (!name || !name[0] || strcmp(name, "index") == 0) return false;
    size_t n = strlen(name);
    if (n >= IR_NAME_MAX) return false;
    for (size_t i = 0; i < n; i++) {
        char c = name[i];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '_' || c == '-')) return false;
    }
    return true;
}

static int load_index(ir_index_t *index)
{
    memset(index, 0, sizeof(*index));
    nvs_handle_t h;
    esp_err_t err = nvs_open_from_partition(IR_NVS_PARTITION, IR_NVS_NAMESPACE,
                                            NVS_READONLY, &h);
    if (err == ESP_ERR_NVS_NOT_FOUND) return 0;
    if (err != ESP_OK) return -1;
    size_t size = sizeof(*index);
    err = nvs_get_blob(h, "index", index, &size);
    nvs_close(h);
    if (err == ESP_ERR_NVS_NOT_FOUND) {
        memset(index, 0, sizeof(*index));
        return 0;
    }
    if (err != ESP_OK || size != sizeof(*index) || index->magic != IR_INDEX_MAGIC ||
        index->version != IR_INDEX_VER || index->count > 32) return -1;
    for (uint16_t i = 0; i < index->count; i++) {
        ir_index_entry_t *e = &index->entries[i];
        if (!e->used || !valid_name(e->name) ||
            e->size < IR_RECORD_HEADER_SIZE + IR_RECORD_CRC_SIZE ||
            e->size > IR_RECORD_MAX_SIZE) return -1;
    }
    return 0;
}

static int find_record(const ir_index_t *index, const char *name)
{
    for (uint16_t i = 0; i < index->count; i++) {
        if (index->entries[i].used && strcmp(index->entries[i].name, name) == 0) return i;
    }
    return -1;
}

static int load_raw(const ir_index_entry_t *entry, ir_raw_t *raw)
{
    nvs_handle_t h = 0;
    uint8_t *data = NULL;
    size_t size = 0;
    esp_err_t err = nvs_open_from_partition(IR_NVS_PARTITION, IR_NVS_NAMESPACE,
                                            NVS_READONLY, &h);
    if (err == ESP_OK) err = nvs_get_blob(h, entry->name, NULL, &size);
    if (err == ESP_OK && (size < IR_RECORD_HEADER_SIZE + IR_RECORD_CRC_SIZE ||
                          size > IR_RECORD_MAX_SIZE)) err = ESP_ERR_INVALID_SIZE;
    if (err == ESP_OK) {
        data = malloc(size);
        if (!data) err = ESP_ERR_NO_MEM;
    }
    if (err == ESP_OK) {
        size_t actual = size;
        err = nvs_get_blob(h, entry->name, data, &actual);
        if (err == ESP_OK && actual != size) err = ESP_ERR_INVALID_SIZE;
    }
    if (h) nvs_close(h);
    int rc = err == ESP_OK ? ir_record_decode(data, size, raw) :
             err == ESP_ERR_NO_MEM ? IR_ERR_CAPACITY : IR_ERR_INVALID;
    free(data);
    return rc;
}

static int save_raw(const char *name, const ir_raw_t *raw)
{
    ir_index_t index;
    if (load_index(&index) != 0) return -1;
    index.magic = IR_INDEX_MAGIC;
    index.version = IR_INDEX_VER;
    int existing = find_record(&index, name);
    if (existing < 0 && index.count >= 32) {
        printf("红外记录已满（最多 32 条），请先删除\n");
        return -1;
    }

    size_t record_size = 0;
    if (ir_record_encode(raw, NULL, 0, &record_size) != IR_ERR_CAPACITY ||
        record_size > IR_RECORD_MAX_SIZE) return -1;
    uint8_t *data = malloc(record_size);
    if (!data) return -1;
    if (ir_record_encode(raw, data, record_size, &record_size) != IR_OK) {
        free(data);
        return -1;
    }

    nvs_handle_t h;
    if (nvs_open_from_partition(IR_NVS_PARTITION, IR_NVS_NAMESPACE,
                                NVS_READWRITE, &h) != ESP_OK) {
        free(data);
        return -1;
    }
    esp_err_t err = nvs_set_blob(h, name, data, record_size);
    if (err == ESP_OK) {
        if (existing < 0) {
            existing = index.count++;
            memset(&index.entries[existing], 0, sizeof(index.entries[existing]));
            strncpy(index.entries[existing].name, name, IR_NAME_MAX - 1);
            index.entries[existing].used = 1;
        }
        index.entries[existing].size = (uint16_t)record_size;
        err = nvs_set_blob(h, "index", &index, sizeof(index));
    }
    if (err == ESP_OK) err = nvs_commit(h);
    nvs_close(h);
    free(data);
    return err == ESP_OK ? 0 : -1;
}

static bool IRAM_ATTR rx_done(rmt_channel_handle_t channel,
                              const rmt_rx_done_event_data_t *edata, void *user_data)
{
    (void)channel;
    BaseType_t wakeup = pdFALSE;
    xQueueSendFromISR((QueueHandle_t)user_data, edata, &wakeup);
    return wakeup == pdTRUE;
}

static int create_tx(void)
{
    if (s_tx) return 0;
    rmt_tx_channel_config_t cfg = {
        .gpio_num = PIN_IR_TX,
        .clk_src = RMT_CLK_SRC_DEFAULT,
        .resolution_hz = IR_RESOLUTION_HZ,
        .mem_block_symbols = 64,
        .trans_queue_depth = 1,
    };
    if (rmt_new_tx_channel(&cfg, &s_tx) != ESP_OK) return -1;
    rmt_carrier_config_t carrier = {
        .frequency_hz = IR_CARRIER_HZ,
        .duty_cycle = 0.33f,
    };
    rmt_copy_encoder_config_t copy_cfg = { 0 };
    if (rmt_apply_carrier(s_tx, &carrier) != ESP_OK ||
        rmt_new_copy_encoder(&copy_cfg, &s_copy_encoder) != ESP_OK ||
        rmt_enable(s_tx) != ESP_OK) {
        if (s_copy_encoder) rmt_del_encoder(s_copy_encoder);
        rmt_del_channel(s_tx);
        s_copy_encoder = NULL;
        s_tx = NULL;
        return -1;
    }
    return 0;
}

static void destroy_tx(void)
{
    if (!s_tx) return;
    rmt_disable(s_tx);
    if (s_copy_encoder) rmt_del_encoder(s_copy_encoder);
    rmt_del_channel(s_tx);
    s_copy_encoder = NULL;
    s_tx = NULL;
}

static int create_rx(void)
{
    if (s_rx) return 0;
    rmt_rx_channel_config_t cfg = {
        .gpio_num = PIN_IR_RX,
        .clk_src = RMT_CLK_SRC_DEFAULT,
        .resolution_hz = IR_RESOLUTION_HZ,
        .mem_block_symbols = IR_RX_MEM_SYMBOLS,
    };
    if (rmt_new_rx_channel(&cfg, &s_rx) != ESP_OK) return -1;
    rmt_rx_event_callbacks_t callbacks = { .on_recv_done = rx_done };
    if (!s_rx_queue) s_rx_queue = xQueueCreate(1, sizeof(rmt_rx_done_event_data_t));
    if (!s_rx_queue || rmt_rx_register_event_callbacks(s_rx, &callbacks, s_rx_queue) != ESP_OK ||
        rmt_enable(s_rx) != ESP_OK) {
        rmt_del_channel(s_rx);
        s_rx = NULL;
        return -1;
    }
    return 0;
}

static void destroy_rx(void)
{
    if (!s_rx) return;
    rmt_disable(s_rx);
    rmt_del_channel(s_rx);
    s_rx = NULL;
}

static int append_rmt_symbol(ir_raw_t *raw, rmt_symbol_word_t symbol)
{
    uint32_t durations[2] = { symbol.duration0 * IR_TICK_US,
                              symbol.duration1 * IR_TICK_US };
    /* 解调接收头空闲为高、载波期间为低；协议层统一用 true=mark。 */
    bool levels[2] = { !symbol.level0, !symbol.level1 };
    for (unsigned i = 0; i < 2; i++) {
        if (!durations[i]) continue;
        if (raw->count && raw->symbols[raw->count - 1].level == levels[i]) {
            uint32_t merged = raw->symbols[raw->count - 1].duration_us + durations[i];
            if (merged > IR_MAX_DURATION_US) return IR_ERR_DURATION_OVERFLOW;
            raw->symbols[raw->count - 1].duration_us = (uint16_t)merged;
            continue;
        }
        int rc = ir_raw_append(raw, levels[i], durations[i]);
        if (rc != IR_OK) return rc;
    }
    return IR_OK;
}

static int receive_raw(ir_raw_t *raw)
{
    ir_raw_init(raw);
    rmt_receive_config_t receive_cfg = {
        .signal_range_min_ns = IR_RX_MIN_PULSE_NS,
        .signal_range_max_ns = IR_RX_MAX_PULSE_NS,
    };
    rmt_rx_done_event_data_t event;
    while (xQueueReceive(s_rx_queue, &event, 0) == pdTRUE) { }
    rmt_symbol_word_t *buffer = malloc((IR_MAX_SYMBOLS + 1) * sizeof(*buffer));
    if (!buffer) return IR_ERR_CAPACITY;
    esp_err_t err = rmt_receive(s_rx, buffer, (IR_MAX_SYMBOLS + 1) * sizeof(*buffer),
                                &receive_cfg);
    if (err != ESP_OK) {
        free(buffer);
        return IR_ERR_INVALID;
    }
    if (xQueueReceive(s_rx_queue, &event, pdMS_TO_TICKS(IR_LEARN_TIMEOUT_MS)) != pdTRUE) {
        rmt_disable(s_rx);
        free(buffer);
        return IR_ERR_TRUNCATED;
    }
    int rc = IR_OK;
    if (!event.num_symbols || !event.received_symbols || event.num_symbols > IR_MAX_SYMBOLS) {
        rc = event.num_symbols > IR_MAX_SYMBOLS ? IR_ERR_TOO_MANY_SYMBOLS : IR_ERR_INVALID;
    }
    for (size_t i = 0; rc == IR_OK && i < event.num_symbols; i++) {
        rc = append_rmt_symbol(raw, event.received_symbols[i]);
    }
    if (rc == IR_OK) rc = ir_raw_validate(raw);
    free(buffer);
    return rc;
}

static int transmit_raw(const ir_raw_t *raw)
{
    int rc = ir_raw_validate(raw);
    if (rc != IR_OK) return rc;
    if (create_tx() != 0) return IR_ERR_INVALID;
    rmt_symbol_word_t *symbols = calloc(raw->count * 2 + 1, sizeof(*symbols));
    if (!symbols) {
        destroy_tx();
        return IR_ERR_CAPACITY;
    }
    size_t out_count = 0;
    size_t half_count = 0;
    for (size_t i = 0; i < raw->count; i++) {
        uint32_t remaining = (raw->symbols[i].duration_us + 1) / IR_TICK_US;
        bool level = raw->symbols[i].level;
        while (remaining) {
            uint16_t duration = remaining > IR_RMT_DURATION_MAX ? IR_RMT_DURATION_MAX : remaining;
            /* 零时长只用于整个波形的末尾；中间半段必须与相邻段合并发送。 */
            if ((half_count++ & 1u) == 0) {
                rmt_symbol_word_t *out = &symbols[out_count++];
                out->duration0 = duration;
                out->level0 = level;
            } else {
                symbols[out_count - 1].duration1 = duration;
                symbols[out_count - 1].level1 = level;
            }
            remaining -= duration;
        }
    }
    if ((half_count & 1u) == 0) out_count++;
    rmt_transmit_config_t tx_cfg = { .loop_count = 0 };
    esp_err_t err = rmt_transmit(s_tx, s_copy_encoder, symbols,
                                 out_count * sizeof(*symbols), &tx_cfg);
    if (err == ESP_OK) err = rmt_tx_wait_all_done(s_tx, IR_TX_TIMEOUT_MS);
    destroy_tx();
    free(symbols);
    return err == ESP_OK ? IR_OK : IR_ERR_INVALID;
}

int ir_init(void)
{
    if (s_inited) return s_available ? 0 : -1;
    s_inited = true;
    if (!s_nvs_ready) {
        esp_err_t err = nvs_flash_init_partition(IR_NVS_PARTITION);
        if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
            nvs_flash_erase_partition(IR_NVS_PARTITION);
            err = nvs_flash_init_partition(IR_NVS_PARTITION);
        }
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "ctrl NVS init failed: %s", esp_err_to_name(err));
            s_inited = false;
            return -1;
        }
        s_nvs_ready = true;
    }
    if (!s_lock) s_lock = xSemaphoreCreateMutex();
    s_available = s_lock != NULL;
    if (!s_available) {
        ESP_LOGE(TAG, "IR mutex init failed");
        s_inited = false;
        return -1;
    }
    ESP_LOGI(TAG, "38kHz IR ready TX=IO%d RX=IO%d", PIN_IR_TX, PIN_IR_RX);
    return 0;
}

int ir_learn(const char *name)
{
    if (!s_available || !valid_name(name)) return -1;
    if (xSemaphoreTake(s_lock, pdMS_TO_TICKS(100)) != pdTRUE) return -1;
    printf("请在 2 秒内对准接收头按一次遥控器…\n");
    ir_raw_t *raw = malloc(sizeof(*raw));
    int rc = raw && create_rx() == 0 ? receive_raw(raw) : IR_ERR_INVALID;
    destroy_rx();
    if (rc == IR_OK) rc = save_raw(name, raw);
    if (rc == IR_OK) {
        ir_nec_t nec;
        if (ir_nec_decode(raw, &nec) == IR_OK) {
            if (nec.repeat) printf("已识别 NEC repeat，保存为 %s\n", name);
            else printf("已识别 NEC addr=0x%02X cmd=0x%02X，保存为 %s\n",
                        nec.address, nec.command, name);
        } else {
            printf("已学习原始波形：%u symbols，保存为 %s\n", (unsigned)raw->count, name);
        }
    } else {
        printf("学习失败: %s\n", rc < 0 && rc >= IR_ERR_CARRIER ? ir_status_str(rc) : "存储失败");
    }
    free(raw);
    xSemaphoreGive(s_lock);
    return rc == IR_OK ? 0 : -1;
}

int ir_send(const char *name)
{
    if (!s_available || !valid_name(name)) return -1;
    if (xSemaphoreTake(s_lock, pdMS_TO_TICKS(100)) != pdTRUE) return -1;
    ir_index_t index;
    int rc = load_index(&index);
    int slot = rc == 0 ? find_record(&index, name) : -1;
    ir_raw_t *raw = malloc(sizeof(*raw));
    if (slot < 0 || !raw) {
        printf("红外记录不存在: %s\n", name);
        rc = -1;
    } else {
        rc = load_raw(&index.entries[slot], raw);
        if (rc == IR_OK) rc = transmit_raw(raw);
    }
    free(raw);
    if (rc == IR_OK) printf("已发送: %s\n", name);
    else printf("发送失败: %s\n", ir_status_str(rc));
    xSemaphoreGive(s_lock);
    return rc == IR_OK ? 0 : -1;
}

int ir_list(void)
{
    if (!s_available) return -1;
    if (xSemaphoreTake(s_lock, pdMS_TO_TICKS(100)) != pdTRUE) return -1;
    ir_index_t index;
    int rc = load_index(&index);
    if (rc == 0) {
        printf("红外记录 %u/32:\n", (unsigned)index.count);
        for (uint16_t i = 0; i < index.count; i++) {
            printf("  %-15s %u bytes\n", index.entries[i].name,
                   (unsigned)index.entries[i].size);
        }
    }
    xSemaphoreGive(s_lock);
    return rc;
}

int ir_delete(const char *name)
{
    if (!s_available || !valid_name(name)) return -1;
    if (xSemaphoreTake(s_lock, pdMS_TO_TICKS(100)) != pdTRUE) return -1;
    ir_index_t index;
    int rc = load_index(&index);
    int slot = rc == 0 ? find_record(&index, name) : -1;
    if (slot < 0) {
        xSemaphoreGive(s_lock);
        return -1;
    }
    nvs_handle_t h;
    rc = nvs_open_from_partition(IR_NVS_PARTITION, IR_NVS_NAMESPACE, NVS_READWRITE, &h) == ESP_OK ? 0 : -1;
    if (rc == 0) {
        for (uint16_t i = (uint16_t)slot; i + 1 < index.count; i++) {
            index.entries[i] = index.entries[i + 1];
        }
        index.count--;
        memset(&index.entries[index.count], 0, sizeof(index.entries[index.count]));
        /* 先提交索引，掉电最多留下不可见记录，不会留下悬空索引。 */
        rc = nvs_set_blob(h, "index", &index, sizeof(index)) == ESP_OK ? 0 : -1;
        if (rc == 0) rc = nvs_commit(h) == ESP_OK ? 0 : -1;
        if (rc == 0) {
            esp_err_t erase_err = nvs_erase_key(h, name);
            rc = (erase_err == ESP_OK || erase_err == ESP_ERR_NVS_NOT_FOUND) ? 0 : -1;
        }
        if (rc == 0) rc = nvs_commit(h) == ESP_OK ? 0 : -1;
        nvs_close(h);
    }
    xSemaphoreGive(s_lock);
    return rc;
}

void ir_stop(void)
{
    if (!s_available) return;
    if (xSemaphoreTake(s_lock, portMAX_DELAY) == pdTRUE) {
        destroy_rx();
        destroy_tx();
        s_available = false;
        s_inited = false;
        xSemaphoreGive(s_lock);
    }
}
