// nfc.c —— PN532 标签读写与只读 Type 4A NDEF 模拟
#include "nfc.h"
#include "ndef.h"
#include "ota.h"
#include "pn532.h"
#include "provision.h"

#include <esp_log.h>
#include <esp_random.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define NFC_CMD_TIMEOUT_MS       300u
#define NFC_POLL_TIME_MS         5000u
#define NFC_PROV_TIME_MS         120000u
#define NFC_MAX_NDEF_SIZE        2048u
#define NFC_TYPE2_CC_PAGE        3u

static const char *TAG = "nfc";
static SemaphoreHandle_t s_lock;
static bool s_available;
static volatile bool s_stop_requested;
static volatile bool s_prov_running;

static void print_bytes(const uint8_t *data, size_t len)
{
    for (size_t i = 0; i < len; i++) printf("%02X", data[i]);
}

static int print_ndef(const uint8_t *message, size_t message_len)
{
    ndef_record_t record;
    int rc = ndef_parse(message, message_len, &record);
    if (rc != NDEF_OK) {
        printf("不支持的 NDEF 或消息损坏（错误 %d）\n", rc);
        return -1;
    }
    if (record.type == NDEF_RECORD_TEXT) {
        printf("NDEF Text (%.*s): %.*s\n", (int)record.language_length,
               (const char *)record.language, (int)record.data_length,
               (const char *)record.data);
    } else {
        printf("NDEF URI: %s%.*s\n", ndef_uri_prefix(record.uri_code),
               (int)record.data_length, (const char *)record.data);
    }
    return 0;
}

static int wait_for_card(pn532_iso14443a_target_t *target)
{
    printf("请将标签靠近天线（最长等待 5 秒）…\n");
    for (uint32_t elapsed = 0; elapsed < NFC_POLL_TIME_MS && !s_stop_requested;) {
        int rc = pn532_iso14443a_poll(target, 400);
        if (rc == PN532_OK) return 0;
        if (rc != PN532_ERR_NOT_FOUND) {
            printf("NFC 轮询失败: %d\n", rc);
            return -1;
        }
        vTaskDelay(pdMS_TO_TICKS(100));
        elapsed += 500;
    }
    printf("%s", s_stop_requested ? "NFC 操作已停止\n" : "未发现 NFC 标签\n");
    return -1;
}

static void print_target(const pn532_iso14443a_target_t *target)
{
    printf("ISO14443A UID=");
    print_bytes(target->uid, target->uid_len);
    printf(" ATQA=0x%04X SAK=0x%02X\n", target->atqa, target->sak);
}

static int type2_read_memory(uint8_t **out, size_t *out_size)
{
    uint8_t cc[PN532_TYPE2_PAGE_SIZE];
    int rc = pn532_type2_read_page(NFC_TYPE2_CC_PAGE, cc, NFC_CMD_TIMEOUT_MS);
    if (rc != PN532_OK) return -1;
    if (cc[0] != 0xe1 || cc[2] == 0 || (cc[3] & 0x0fu) != 0) {
        printf("Type 2 CC 不支持或标签无读取权限\n");
        return -1;
    }
    size_t size = NDEF_TYPE2_FIRST_TLV_OFFSET + (size_t)cc[2] * 8u;
    if (size / PN532_TYPE2_PAGE_SIZE > 256u || size > NFC_MAX_NDEF_SIZE + 16u) {
        printf("Type 2 标签容量超出固件上限\n");
        return -1;
    }
    uint8_t *memory = malloc(size);
    if (!memory) return -1;
    size_t pages = size / PN532_TYPE2_PAGE_SIZE;
    for (size_t page = 0; page < pages && !s_stop_requested; page++) {
        rc = pn532_type2_read_page((uint8_t)page,
                                   memory + page * PN532_TYPE2_PAGE_SIZE,
                                   NFC_CMD_TIMEOUT_MS);
        if (rc != PN532_OK) {
            printf("Type 2 第 %u 页读取失败: %d\n", (unsigned)page, rc);
            free(memory);
            return -1;
        }
    }
    if (s_stop_requested) {
        free(memory);
        return -1;
    }
    *out = memory;
    *out_size = size;
    return 0;
}

static int type2_read_ndef(void)
{
    uint8_t *memory = NULL;
    size_t size = 0;
    if (type2_read_memory(&memory, &size) != 0) return -1;
    ndef_type2_message_t info;
    int rc = ndef_type2_tlv_parse(memory, size, &info);
    int result = -1;
    if (rc == NDEF_OK) result = print_ndef(info.message, info.message_length);
    else printf("Type 2 标签上没有可读取的文本/URI NDEF（错误 %d）\n", rc);
    free(memory);
    return result;
}

static int type2_write_ndef(const uint8_t *message, size_t message_len)
{
    uint8_t *memory = NULL;
    size_t size = 0;
    if (type2_read_memory(&memory, &size) != 0) return -1;
    uint8_t *original = malloc(size);
    if (!original) {
        free(memory);
        return -1;
    }
    memcpy(original, memory, size);
    if ((memory[15] >> 4) != 0) {
        printf("Type 2 CC 声明标签不可写\n");
        free(original);
        free(memory);
        return -1;
    }
    size_t written = 0;
    int rc = ndef_type2_tlv_write(memory, size, message, message_len, &written);
    int result = -1;
    if (rc == NDEF_OK) {
        size_t pages = size / PN532_TYPE2_PAGE_SIZE;
        unsigned changed = 0;
        result = 0;
        for (size_t page = 4; page < pages && !s_stop_requested; page++) {
            uint8_t *data = memory + page * PN532_TYPE2_PAGE_SIZE;
            if (memcmp(data, original + page * PN532_TYPE2_PAGE_SIZE,
                       PN532_TYPE2_PAGE_SIZE) == 0) continue;
            rc = pn532_type2_write_page((uint8_t)page, data, NFC_CMD_TIMEOUT_MS);
            if (rc != PN532_OK) {
                printf("Type 2 第 %u 页写入失败: %d\n", (unsigned)page, rc);
                result = -1;
                break;
            }
            changed++;
        }
        if (s_stop_requested) result = -1;
        if (result == 0) {
            printf("Type 2 NDEF 已写入：%u bytes，%u 页更新\n",
                   (unsigned)written, changed);
        }
    } else {
        printf("Type 2 写入被拒绝（容量/锁位/TLV 错误 %d），未静默截断\n", rc);
    }
    free(original);
    free(memory);
    return result;
}

static int type4_exchange(const uint8_t *apdu, size_t apdu_len,
                          uint8_t *response, size_t response_capacity,
                          size_t *response_len)
{
    uint8_t exchange_status = 0xff;
    int rc = pn532_type4a_apdu(apdu, apdu_len, response, response_capacity,
                               response_len, &exchange_status, NFC_CMD_TIMEOUT_MS);
    if (rc != PN532_OK) return -1;
    if (*response_len < 2) return -1;
    uint16_t sw = (uint16_t)((response[*response_len - 2] << 8) |
                             response[*response_len - 1]);
    return sw == NDEF_SW_SUCCESS ? 0 : -(int)sw;
}

static int type4_select_application(void)
{
    uint8_t apdu[5 + NDEF_TYPE4_AID_SIZE] = {
        0x00, 0xa4, 0x04, 0x00, NDEF_TYPE4_AID_SIZE
    };
    memcpy(apdu + 5, ndef_type4_aid, NDEF_TYPE4_AID_SIZE);
    uint8_t response[8];
    size_t response_len = 0;
    return type4_exchange(apdu, sizeof(apdu), response, sizeof(response), &response_len);
}

static int type4_select_file(uint16_t file_id)
{
    uint8_t apdu[] = { 0x00, 0xa4, 0x00, 0x00, 0x02,
                       (uint8_t)(file_id >> 8), (uint8_t)file_id };
    uint8_t response[8];
    size_t response_len = 0;
    return type4_exchange(apdu, sizeof(apdu), response, sizeof(response), &response_len);
}

static int type4_read(uint16_t offset, uint8_t *out, size_t length)
{
    if (!out || length == 0 || length > 256u || offset > 0x7fffu) return -1;
    uint8_t apdu[] = { 0x00, 0xb0, (uint8_t)(offset >> 8), (uint8_t)offset,
                       (uint8_t)(length == 256u ? 0 : length) };
    uint8_t response[258];
    size_t response_len = 0;
    int rc = type4_exchange(apdu, sizeof(apdu), response, sizeof(response), &response_len);
    if (rc != 0 || response_len != length + 2u) return -1;
    memcpy(out, response, length);
    return 0;
}

static int type4_update(uint16_t offset, const uint8_t *data, size_t length)
{
    if (!data || length == 0 || length > 250u || offset > 0x7fffu) return -1;
    uint8_t apdu[255];
    apdu[0] = 0x00;
    apdu[1] = 0xd6;
    apdu[2] = (uint8_t)(offset >> 8);
    apdu[3] = (uint8_t)offset;
    apdu[4] = (uint8_t)length;
    memcpy(apdu + 5, data, length);
    uint8_t response[2];
    size_t response_len = 0;
    return type4_exchange(apdu, length + 5u, response, sizeof(response), &response_len) == 0 &&
           response_len == 2 ? 0 : -1;
}

static int type4_open(uint8_t cc[NDEF_TYPE4_CC_SIZE], uint16_t *file_id,
                      size_t *file_capacity)
{
    int rc = type4_select_application();
    if (rc != 0) return -1;
    rc = type4_select_file(NDEF_TYPE4_CC_FILE_ID);
    if (rc != 0 || type4_read(0, cc, NDEF_TYPE4_CC_SIZE) != 0) return -1;
    if (((cc[0] << 8) | cc[1]) != NDEF_TYPE4_CC_SIZE ||
        cc[7] != 0x04 || cc[8] != 0x06 || cc[13] != 0x00) {
        printf("Type 4 CC 格式或读取权限不受支持\n");
        return -1;
    }
    *file_id = (uint16_t)((cc[9] << 8) | cc[10]);
    *file_capacity = (size_t)((cc[11] << 8) | cc[12]);
    if (*file_capacity < 2u) return -1;
    return type4_select_file(*file_id) == 0 ? 0 : -1;
}

static int type4_read_ndef(void)
{
    uint8_t cc[NDEF_TYPE4_CC_SIZE];
    uint16_t file_id = 0;
    size_t capacity = 0;
    if (type4_open(cc, &file_id, &capacity) != 0) {
        printf("不是可读取的 NDEF Type 4A 标签\n");
        return -1;
    }
    uint8_t *file = malloc(NFC_MAX_NDEF_SIZE + 2u);
    if (!file) return -1;
    int result = -1;
    size_t max_read = ((size_t)cc[3] << 8) | cc[4];
    if (max_read < 2u) {
        printf("Type 4 CC 的 MLe 无法读取 NLEN\n");
        goto done;
    }
    if (max_read > 256u) max_read = 256u;
    if (type4_read(0, file, 2) != 0) goto done;
    size_t message_len = ((size_t)file[0] << 8) | file[1];
    if (message_len == 0 || message_len > NFC_MAX_NDEF_SIZE || message_len + 2u > capacity) {
        printf("Type 4 NDEF 长度无效或超过容量\n");
        goto done;
    }
    size_t offset = 2;
    while (offset < message_len + 2u) {
        size_t chunk = message_len + 2u - offset;
        if (chunk > max_read) chunk = max_read;
        if (type4_read((uint16_t)offset, file + offset, chunk) != 0) goto done;
        offset += chunk;
    }
    const uint8_t *message = NULL;
    size_t parsed_len = 0;
    if (ndef_type4_file_parse(file, message_len + 2u, &message, &parsed_len) == NDEF_OK) {
        result = print_ndef(message, parsed_len);
    }

done:
    free(file);
    return result;
}

static int type4_write_ndef(const uint8_t *message, size_t message_len)
{
    uint8_t cc[NDEF_TYPE4_CC_SIZE];
    uint16_t file_id = 0;
    size_t capacity = 0;
    if (type4_open(cc, &file_id, &capacity) != 0) return -1;
    if (cc[14] != 0x00 || message_len + 2u > capacity || message_len > NFC_MAX_NDEF_SIZE) {
        printf("Type 4 标签只读或 NDEF 超过文件容量\n");
        return -1;
    }
    uint8_t *file = malloc(message_len + 2u);
    if (!file) return -1;
    size_t file_size = 0;
    if (ndef_type4_file_encode(message, message_len, file, message_len + 2u,
                               &file_size) != NDEF_OK) {
        free(file);
        return -1;
    }

    size_t max_write = ((size_t)cc[5] << 8) | cc[6];
    if (max_write < 2u) {
        printf("Type 4 CC 的 MLc 无法写入 NLEN\n");
        free(file);
        return -1;
    }
    if (max_write > 250u) max_write = 250u;

    /* 先令 NLEN=0，写入完成后再恢复，避免中断时被当作完整消息。 */
    uint8_t zero_nlen[2] = { 0, 0 };
    int result = type4_update(0, zero_nlen, 2);
    size_t offset = 2;
    while (result == 0 && offset < file_size) {
        size_t chunk = file_size - offset;
        if (chunk > max_write) chunk = max_write;
        result = type4_update((uint16_t)offset, file + offset, chunk);
        offset += chunk;
    }
    if (result == 0) result = type4_update(0, file, 2);
    printf(result == 0 ? "Type 4A NDEF 已写入：%u bytes\n" : "Type 4A 写入失败\n",
           (unsigned)message_len);
    free(file);
    return result == 0 ? 0 : -1;
}

static int encode_message(const char *type, const char *value,
                          uint8_t **message, size_t *message_len)
{
    if (!value || !value[0]) return -1;
    size_t needed = 0;
    int rc;
    if (strcmp(type, "text") == 0) rc = ndef_encode_text("zh-CN", value, NULL, 0, &needed);
    else if (strcmp(type, "uri") == 0) rc = ndef_encode_uri(value, NULL, 0, &needed);
    else return -1;
    if (rc != NDEF_ERR_CAPACITY || needed == 0 || needed > NFC_MAX_NDEF_SIZE) return -1;
    *message = malloc(needed);
    if (!*message) return -1;
    rc = strcmp(type, "text") == 0 ?
         ndef_encode_text("zh-CN", value, *message, needed, message_len) :
         ndef_encode_uri(value, *message, needed, message_len);
    if (rc != NDEF_OK || *message_len != needed) {
        free(*message);
        *message = NULL;
        return -1;
    }
    return 0;
}

int nfc_init(void)
{
    if (ota_running()) return -1;
    if (s_available) return 0;
    if (!s_lock) s_lock = xSemaphoreCreateMutex();
    if (!s_lock || xSemaphoreTake(s_lock, pdMS_TO_TICKS(1000)) != pdTRUE) return -1;
    if (s_available) {
        xSemaphoreGive(s_lock);
        return 0;
    }
    if (ota_running()) {
        xSemaphoreGive(s_lock);
        return -1;
    }
    pn532_firmware_version_t version;
    int rc = pn532_init(&version);
    s_available = rc == PN532_OK;
    if (rc == PN532_OK) {
        ESP_LOGI(TAG, "PN532 firmware %u.%u, RF off while idle", version.version, version.revision);
    } else {
        ESP_LOGE(TAG, "PN532 init failed: %d", rc);
    }
    xSemaphoreGive(s_lock);
    return s_available ? 0 : -1;
}

static int begin_card_operation(pn532_iso14443a_target_t *target)
{
    if (ota_running() || !s_available || s_prov_running || !s_lock ||
        xSemaphoreTake(s_lock, pdMS_TO_TICKS(100)) != pdTRUE) return -1;
    if (ota_running() || !s_available || s_prov_running) {
        xSemaphoreGive(s_lock);
        return -1;
    }
    s_stop_requested = false;
    if (pn532_rf_set(true, NFC_CMD_TIMEOUT_MS) != PN532_OK || wait_for_card(target) != 0) {
        pn532_rf_set(false, NFC_CMD_TIMEOUT_MS);
        xSemaphoreGive(s_lock);
        return -1;
    }
    print_target(target);
    return 0;
}

static void end_card_operation(void)
{
    if (pn532_rf_set(false, NFC_CMD_TIMEOUT_MS) != PN532_OK) {
        ESP_LOGW(TAG, "failed to turn PN532 RF off");
    }
    xSemaphoreGive(s_lock);
}

int nfc_read(void)
{
    if (nfc_init() != 0) return -1;
    pn532_iso14443a_target_t target;
    if (begin_card_operation(&target) != 0) return -1;
    int rc = (target.sak & 0x20u) ? type4_read_ndef() : type2_read_ndef();
    end_card_operation();
    return rc;
}

int nfc_write(const char *type, const char *value)
{
    uint8_t *message = NULL;
    size_t message_len = 0;
    if (encode_message(type, value, &message, &message_len) != 0) return -1;
    if (nfc_init() != 0) {
        free(message);
        return -1;
    }
    pn532_iso14443a_target_t target;
    if (begin_card_operation(&target) != 0) {
        free(message);
        return -1;
    }
    int rc = (target.sak & 0x20u) ? type4_write_ndef(message, message_len) :
                                    type2_write_ndef(message, message_len);
    end_card_operation();
    free(message);
    return rc;
}

static void provision_task(void *arg)
{
    (void)arg;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    uint8_t *message = NULL;
    size_t message_len = 0;
    uint8_t *file = NULL;
    size_t file_size = 0;
    bool target_started = false;
    int rc = -1;
    if (s_stop_requested || ota_running() || !s_available ||
        encode_message("uri", "http://192.168.4.1/", &message, &message_len) != 0) goto done;
    file = malloc(message_len + 2u);
    if (!file) goto done;
    if (ndef_type4_file_encode(message, message_len, file, message_len + 2u,
                               &file_size) != NDEF_OK) goto done;
    ndef_type4_tag_t tag;
    if (ndef_type4_tag_init(&tag, file, file_size) != NDEF_OK) goto done;

    uint8_t uid[4] = { 0x08, 0, 0, 0 };
    uint32_t random = esp_random();
    uid[1] = (uint8_t)random;
    uid[2] = (uint8_t)(random >> 8);
    uid[3] = (uint8_t)(random >> 16);
    rc = pn532_tg_init_target(uid, 1000);
    if (rc != PN532_OK) goto done;
    target_started = true;
    printf("碰一碰配网已开启（120 秒）：手机读取 URI 后仍需手动连接 M35-xxxx 热点\n");

    uint32_t start = xTaskGetTickCount();
    bool announced = false;
    while (!s_stop_requested && !ota_running() &&
           (xTaskGetTickCount() - start) < pdMS_TO_TICKS(NFC_PROV_TIME_MS)) {
        uint8_t apdu[PN532_TARGET_DATA_MAX_SIZE];
        uint8_t response[PN532_TARGET_DATA_MAX_SIZE];
        size_t apdu_len = 0, response_len = 0;
        uint8_t target_status = 0xff;
        rc = pn532_tg_get_data(apdu, sizeof(apdu), &apdu_len, &target_status, 500);
        if (rc == PN532_ERR_TIMEOUT) continue;
        if (rc != PN532_OK) {
            /* 场丢失后重建只读 NDEF 状态，不沿用任何外部卡片的 UID。 */
            ndef_type4_tag_init(&tag, file, file_size);
            if (pn532_tg_init_target(uid, 500) != PN532_OK) continue;
            continue;
        }
        if (ndef_type4_handle_apdu(&tag, apdu, apdu_len, response,
                                   sizeof(response), &response_len) != NDEF_OK) continue;
        rc = pn532_tg_set_data(response, response_len, &target_status, 500);
        if (rc == PN532_OK && !announced && apdu_len >= 2 && apdu[1] == 0xb0 &&
            response_len >= 2 && response[response_len - 2] == 0x90 &&
            response[response_len - 1] == 0x00) {
            printf("手机已读取只读 NDEF；请打开 http://192.168.4.1/ 完成保存\n");
            announced = true;
        }
    }

done:
    pn532_rf_set(false, NFC_CMD_TIMEOUT_MS);
    if (!s_stop_requested && !ota_running()) {
        printf("%s", target_started ? "碰一碰配网模拟已到时停止，SoftAP 保持开启\n" :
                                      "碰一碰配网模拟失败，请检查 PN532/手机兼容性\n");
    }
    free(file);
    free(message);
    s_prov_running = false;
    xSemaphoreGive(s_lock);
    vTaskDelete(NULL);
}

int nfc_provision(void)
{
    if (ota_running() || s_prov_running || nfc_init() != 0) return -1;
    if (xSemaphoreTake(s_lock, pdMS_TO_TICKS(100)) != pdTRUE) return -1;
    if (ota_running() || !s_available || s_prov_running) {
        xSemaphoreGive(s_lock);
        return -1;
    }
    s_stop_requested = false;
    if (provision_start() != 0 ||
        xTaskCreate(provision_task, "nfc_prov", 6144, NULL, 3, NULL) != pdPASS) {
        xSemaphoreGive(s_lock);
        return -1;
    }
    s_prov_running = true;
    xSemaphoreGive(s_lock);
    return 0;
}

void nfc_stop(void)
{
    s_stop_requested = true;
    if (!s_lock) return;
    if (xSemaphoreTake(s_lock, portMAX_DELAY) == pdTRUE) {
        if (s_available && pn532_rf_set(false, NFC_CMD_TIMEOUT_MS) != PN532_OK) {
            ESP_LOGW(TAG, "failed to stop PN532 RF");
        }
        s_available = false;
        xSemaphoreGive(s_lock);
    } else {
        ESP_LOGW(TAG, "NFC operation did not stop before timeout");
    }
}
