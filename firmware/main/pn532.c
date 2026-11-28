#include "pn532.h"

#include "board_pins.h"
#include "i2c_bus.h"
#include "ui.h"

#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <string.h>

#define PN532_TFI_HOST_TO_PN532       0xD4u
#define PN532_TFI_PN532_TO_HOST       0xD5u
#define PN532_I2C_READY               0x01u

#define PN532_CMD_GET_FIRMWARE_VERSION 0x02u
#define PN532_CMD_SAM_CONFIGURATION    0x14u
#define PN532_CMD_RF_CONFIGURATION     0x32u
#define PN532_CMD_IN_DATA_EXCHANGE     0x40u
#define PN532_CMD_IN_LIST_PASSIVE      0x4Au
#define PN532_CMD_TG_GET_DATA          0x86u
#define PN532_CMD_TG_INIT_TARGET       0x8Cu
#define PN532_CMD_TG_SET_DATA          0x8Eu

#define PN532_SAM_MODE_NORMAL          0x01u
#define PN532_RF_CFG_FIELD             0x01u
#define PN532_TARGET_1                 0x01u

#define PN532_IRQ_POLL_MS              8u
#define PN532_ACK_TIMEOUT_MS           250u
#define PN532_I2C_TIMEOUT_MS           100u

/* 最大的受支持响应是 TgGetData：TFI、命令、Status、262 字节 DataIn。 */
#define PN532_MAX_INFO_SIZE            (PN532_TARGET_DATA_MAX_SIZE + 3u)
#define PN532_MAX_PARAMS_SIZE          (PN532_MAX_INFO_SIZE - 2u)
#define PN532_MAX_TX_WIRE_SIZE         (PN532_MAX_INFO_SIZE + 10u)
#define PN532_MAX_RX_WIRE_SIZE         (PN532_MAX_INFO_SIZE + 11u)
#define PN532_ACK_WIRE_SIZE            7u

static uint8_t byte_sum(const uint8_t *data, size_t len)
{
    uint8_t sum = 0;
    for (size_t i = 0; i < len; i++) sum = (uint8_t)(sum + data[i]);
    return sum;
}

static int wait_irq(uint32_t timeout_ms)
{
    const TickType_t start = xTaskGetTickCount();
    TickType_t timeout_ticks = pdMS_TO_TICKS(timeout_ms);
    TickType_t poll_ticks = pdMS_TO_TICKS(PN532_IRQ_POLL_MS);
    if (timeout_ms != 0 && timeout_ticks == 0) timeout_ticks = 1;
    if (poll_ticks == 0) poll_ticks = 1;

    for (;;) {
        int asserted = ui_nfc_irq_asserted();
        if (asserted < 0) return PN532_ERR_I2C;
        if (asserted > 0) return PN532_OK;
        if ((TickType_t)(xTaskGetTickCount() - start) >= timeout_ticks) {
            return PN532_ERR_TIMEOUT;
        }
        vTaskDelay(poll_ticks);
    }
}

static int write_command_frame(uint8_t command, const uint8_t *params,
                               size_t params_len)
{
    uint8_t wire[PN532_MAX_TX_WIRE_SIZE];
    const size_t info_len = params_len + 2u;
    size_t info_offset;
    size_t wire_len;

    wire[0] = 0x00;
    wire[1] = 0x00;
    wire[2] = 0xFF;

    if (info_len <= 0xFFu) {
        wire[3] = (uint8_t)info_len;
        wire[4] = (uint8_t)(0u - wire[3]);
        info_offset = 5;
    } else {
        wire[3] = 0xFF;
        wire[4] = 0xFF;
        wire[5] = (uint8_t)(info_len >> 8);
        wire[6] = (uint8_t)info_len;
        wire[7] = (uint8_t)(0u - wire[5] - wire[6]);
        info_offset = 8;
    }

    wire[info_offset] = PN532_TFI_HOST_TO_PN532;
    wire[info_offset + 1u] = command;
    if (params_len != 0) memcpy(wire + info_offset + 2u, params, params_len);

    wire_len = info_offset + info_len;
    wire[wire_len] = (uint8_t)(0u - byte_sum(wire + info_offset, info_len));
    wire[wire_len + 1u] = 0x00;
    wire_len += 2u;

    return i2c_write(PN532_ADDR, wire, wire_len, PN532_I2C_TIMEOUT_MS) == 0 ?
           PN532_OK : PN532_ERR_I2C;
}

static int read_ack(uint32_t timeout_ms)
{
    static const uint8_t expected_ack[PN532_ACK_WIRE_SIZE] = {
        PN532_I2C_READY, 0x00, 0x00, 0xFF, 0x00, 0xFF, 0x00
    };
    static const uint8_t expected_nack[PN532_ACK_WIRE_SIZE] = {
        PN532_I2C_READY, 0x00, 0x00, 0xFF, 0xFF, 0x00, 0x00
    };
    uint8_t wire[PN532_ACK_WIRE_SIZE];
    int rc = wait_irq(timeout_ms);
    if (rc != PN532_OK) return rc;

    /* ACK 长度固定；不要把 ACK 与随后的信息帧读在同一事务中。 */
    if (i2c_read(PN532_ADDR, wire, sizeof(wire), PN532_I2C_TIMEOUT_MS) != 0) {
        return PN532_ERR_I2C;
    }
    if (wire[0] != PN532_I2C_READY) return PN532_ERR_NOT_READY;
    if (memcmp(wire, expected_ack, sizeof(wire)) == 0) return PN532_OK;
    if (memcmp(wire, expected_nack, sizeof(wire)) == 0) return PN532_ERR_NACK;
    return PN532_ERR_RESPONSE;
}

static int read_info_frame(uint8_t *info, size_t info_capacity,
                           size_t *info_len, uint32_t timeout_ms)
{
    uint8_t wire[PN532_MAX_RX_WIRE_SIZE];
    size_t declared_len;
    size_t info_offset;
    size_t checksum_offset;
    int rc = wait_irq(timeout_ms);
    if (rc != PN532_OK) return rc;

    /* PN532 会在一个 I2C 读事务结束时丢弃未读的帧余量，因此一次读满。
     * 多出来的总线字节不参与解析，实际边界完全由帧内 LEN 决定。 */
    if (i2c_read(PN532_ADDR, wire, sizeof(wire), PN532_I2C_TIMEOUT_MS) != 0) {
        return PN532_ERR_I2C;
    }
    if (wire[0] != PN532_I2C_READY) return PN532_ERR_NOT_READY;
    if (wire[1] != 0x00 || wire[2] != 0x00 || wire[3] != 0xFF) {
        return PN532_ERR_FRAME;
    }

    if (wire[4] == 0x00 && wire[5] == 0xFF) {
        return PN532_ERR_RESPONSE;             // 非预期 ACK
    }
    if (wire[4] == 0xFF && wire[5] == 0x00) {
        return PN532_ERR_NACK;
    }

    if (wire[4] == 0xFF && wire[5] == 0xFF) {
        declared_len = ((size_t)wire[6] << 8) | wire[7];
        if ((uint8_t)(wire[6] + wire[7] + wire[8]) != 0) {
            return PN532_ERR_CHECKSUM;
        }
        info_offset = 9;
    } else {
        declared_len = wire[4];
        if ((uint8_t)(wire[4] + wire[5]) != 0) return PN532_ERR_CHECKSUM;
        if (declared_len == 0) return PN532_ERR_FRAME;
        info_offset = 6;
    }

    if (declared_len > PN532_MAX_INFO_SIZE) return PN532_ERR_TOO_LONG;
    if (declared_len > info_capacity) {
        *info_len = declared_len;
        return PN532_ERR_CAPACITY;
    }

    checksum_offset = info_offset + declared_len;
    if (wire[checksum_offset + 1u] != 0x00) return PN532_ERR_FRAME;
    if ((uint8_t)(byte_sum(wire + info_offset, declared_len) +
                  wire[checksum_offset]) != 0) {
        return PN532_ERR_CHECKSUM;
    }

    if (declared_len != 0) memcpy(info, wire + info_offset, declared_len);
    *info_len = declared_len;
    return PN532_OK;
}

static int command(uint8_t cmd, const uint8_t *params, size_t params_len,
                   uint8_t *response, size_t response_capacity,
                   size_t *response_len, uint32_t response_timeout_ms)
{
    uint8_t info[PN532_MAX_INFO_SIZE];
    size_t info_len = 0;
    uint32_t ack_timeout_ms = response_timeout_ms;
    int rc;

    if (!response_len || (params_len != 0 && !params) ||
        (response_capacity != 0 && !response)) {
        return PN532_ERR_INVALID_ARG;
    }
    *response_len = 0;
    if (params_len > PN532_MAX_PARAMS_SIZE) return PN532_ERR_TOO_LONG;

    rc = write_command_frame(cmd, params, params_len);
    if (rc != PN532_OK) return rc;

    if (ack_timeout_ms > PN532_ACK_TIMEOUT_MS) {
        ack_timeout_ms = PN532_ACK_TIMEOUT_MS;
    }
    rc = read_ack(ack_timeout_ms);
    if (rc != PN532_OK) return rc;

    rc = read_info_frame(info, sizeof(info), &info_len, response_timeout_ms);
    if (rc != PN532_OK) return rc;
    if (info_len < 2u || info[0] != PN532_TFI_PN532_TO_HOST ||
        info[1] != (uint8_t)(cmd + 1u)) {
        return PN532_ERR_RESPONSE;
    }

    *response_len = info_len - 2u;
    if (*response_len > response_capacity) return PN532_ERR_CAPACITY;
    if (*response_len != 0) memcpy(response, info + 2u, *response_len);
    return PN532_OK;
}

int pn532_get_firmware_version(pn532_firmware_version_t *version,
                               uint32_t response_timeout_ms)
{
    uint8_t response[4];
    size_t response_len = 0;
    int rc;

    if (!version) return PN532_ERR_INVALID_ARG;
    rc = command(PN532_CMD_GET_FIRMWARE_VERSION, NULL, 0,
                 response, sizeof(response), &response_len, response_timeout_ms);
    if (rc != PN532_OK) return rc;
    if (response_len != sizeof(response)) return PN532_ERR_RESPONSE;

    version->ic = response[0];
    version->version = response[1];
    version->revision = response[2];
    version->support = response[3];
    return PN532_OK;
}

int pn532_sam_config_normal(uint32_t response_timeout_ms)
{
    const uint8_t params[] = { PN532_SAM_MODE_NORMAL, 0x00, 0x01 };
    size_t response_len = 0;
    int rc = command(PN532_CMD_SAM_CONFIGURATION, params, sizeof(params),
                     NULL, 0, &response_len, response_timeout_ms);
    if (rc != PN532_OK) return rc;
    return response_len == 0 ? PN532_OK : PN532_ERR_RESPONSE;
}

int pn532_rf_set(bool on, uint32_t response_timeout_ms)
{
    const uint8_t params[] = { PN532_RF_CFG_FIELD, on ? 0x01u : 0x00u };
    size_t response_len = 0;
    int rc = command(PN532_CMD_RF_CONFIGURATION, params, sizeof(params),
                     NULL, 0, &response_len, response_timeout_ms);
    if (rc != PN532_OK) return rc;
    return response_len == 0 ? PN532_OK : PN532_ERR_RESPONSE;
}

int pn532_init(pn532_firmware_version_t *version)
{
    pn532_firmware_version_t local_version;
    int rc;

    if (ui_nfc_reset_pulse() != 0) return PN532_ERR_I2C;
    rc = pn532_get_firmware_version(&local_version, PN532_DEFAULT_TIMEOUT_MS);
    if (rc != PN532_OK) return rc;
    rc = pn532_sam_config_normal(PN532_DEFAULT_TIMEOUT_MS);
    if (rc != PN532_OK) return rc;
    rc = pn532_rf_set(false, PN532_DEFAULT_TIMEOUT_MS);
    if (rc != PN532_OK) return rc;
    if (version) *version = local_version;
    return PN532_OK;
}

int pn532_iso14443a_poll(pn532_iso14443a_target_t *target,
                         uint32_t response_timeout_ms)
{
    const uint8_t params[] = { 0x01, 0x00 }; // MaxTg=1，106 kbps Type A
    uint8_t response[PN532_MAX_INFO_SIZE - 2u];
    size_t response_len = 0;
    size_t uid_offset = 6;
    uint8_t uid_len;
    int rc;

    if (!target) return PN532_ERR_INVALID_ARG;
    memset(target, 0, sizeof(*target));

    rc = command(PN532_CMD_IN_LIST_PASSIVE, params, sizeof(params),
                 response, sizeof(response), &response_len, response_timeout_ms);
    if (rc != PN532_OK) return rc;
    if (response_len == 0) return PN532_ERR_RESPONSE;
    if (response[0] == 0) return PN532_ERR_NOT_FOUND;
    if (response[0] != 1 || response_len < 6u || response[1] != PN532_TARGET_1) {
        return PN532_ERR_RESPONSE;
    }

    uid_len = response[5];
    if (uid_len > PN532_UID_MAX_SIZE) return PN532_ERR_TOO_LONG;
    if (uid_len == 0 || uid_offset + uid_len > response_len) {
        return PN532_ERR_RESPONSE;
    }

    target->atqa = (uint16_t)response[2] | ((uint16_t)response[3] << 8);
    target->sak = response[4];
    target->uid_len = uid_len;
    memcpy(target->uid, response + uid_offset, uid_len);
    /* Type A 目标后可带 ATS；本底层结构只承诺 UID/ATQA/SAK。 */
    return PN532_OK;
}

int pn532_type2_read_page(uint8_t page, uint8_t data[PN532_TYPE2_PAGE_SIZE],
                          uint32_t response_timeout_ms)
{
    const uint8_t params[] = { PN532_TARGET_1, 0x00, 0x30, page };
    uint8_t response[17];                   // Status + 16 字节 READ 数据
    size_t response_len = 0;
    int rc;

    if (!data) return PN532_ERR_INVALID_ARG;
    rc = command(PN532_CMD_IN_DATA_EXCHANGE, params, sizeof(params),
                 response, sizeof(response), &response_len, response_timeout_ms);
    if (rc != PN532_OK) return rc;
    if (response_len == 0) return PN532_ERR_RESPONSE;
    if (response[0] != 0) return PN532_ERR_EXCHANGE;
    if (response_len != sizeof(response)) return PN532_ERR_RESPONSE;

    memcpy(data, response + 1u, PN532_TYPE2_PAGE_SIZE);
    return PN532_OK;
}

int pn532_type2_write_page(uint8_t page,
                           const uint8_t data[PN532_TYPE2_PAGE_SIZE],
                           uint32_t response_timeout_ms)
{
    uint8_t params[8] = { PN532_TARGET_1, 0x00, 0xA2, page };
    uint8_t response[2];                    // Status + 4 位 ACK（0x0A）
    size_t response_len = 0;
    int rc;

    if (!data) return PN532_ERR_INVALID_ARG;
    memcpy(params + 4u, data, PN532_TYPE2_PAGE_SIZE);
    rc = command(PN532_CMD_IN_DATA_EXCHANGE, params, sizeof(params),
                 response, sizeof(response), &response_len, response_timeout_ms);
    if (rc != PN532_OK) return rc;
    if (response_len == 0) return PN532_ERR_RESPONSE;
    if (response[0] != 0) return PN532_ERR_EXCHANGE;
    if (response_len != sizeof(response)) return PN532_ERR_RESPONSE;
    return (response[1] & 0x0Fu) == 0x0Au ? PN532_OK : PN532_ERR_CARD_REFUSED;
}

int pn532_type4a_apdu(const uint8_t *apdu, size_t apdu_len,
                      uint8_t *response, size_t response_capacity,
                      size_t *response_len, uint8_t *exchange_status,
                      uint32_t response_timeout_ms)
{
    uint8_t params[PN532_TYPE4_APDU_MAX_SIZE + 2u];
    uint8_t raw[PN532_TARGET_DATA_MAX_SIZE + 1u];
    size_t raw_len = 0;
    size_t apdu_response_len;
    int rc;

    if (!response_len) return PN532_ERR_INVALID_ARG;
    *response_len = 0;
    if (apdu_len > PN532_TYPE4_APDU_MAX_SIZE) return PN532_ERR_TOO_LONG;
    if (!apdu || apdu_len < 4u || (response_capacity != 0 && !response)) {
        return PN532_ERR_INVALID_ARG;
    }
    if (exchange_status) *exchange_status = 0xFF;

    params[0] = PN532_TARGET_1;
    params[1] = 0x00;
    memcpy(params + 2u, apdu, apdu_len);
    rc = command(PN532_CMD_IN_DATA_EXCHANGE, params, apdu_len + 2u,
                 raw, sizeof(raw), &raw_len, response_timeout_ms);
    if (rc == PN532_ERR_CAPACITY) return PN532_ERR_TOO_LONG;
    if (rc != PN532_OK) return rc;
    if (raw_len == 0) return PN532_ERR_RESPONSE;

    if (exchange_status) *exchange_status = raw[0];
    if (raw[0] != 0) return PN532_ERR_EXCHANGE; // 包括未展开的 MoreInformation
    apdu_response_len = raw_len - 1u;
    if (apdu_response_len < 2u) return PN532_ERR_RESPONSE;
    if (apdu_response_len > PN532_TYPE4_RESPONSE_MAX_SIZE) {
        return PN532_ERR_TOO_LONG;
    }

    if (apdu_response_len > response_capacity) {
        *response_len = apdu_response_len;
        return PN532_ERR_CAPACITY;
    }
    memcpy(response, raw + 1u, apdu_response_len);
    *response_len = apdu_response_len;
    return PN532_OK;
}

int pn532_tg_init_target(const uint8_t uid[4], uint32_t response_timeout_ms)
{
    uint8_t params[37] = { 0 };
    uint8_t response[PN532_MAX_INFO_SIZE - 2u];
    size_t response_len = 0;
    size_t offset = 0;
    int rc;

    if (!uid || uid[0] != 0x08u) return PN532_ERR_INVALID_ARG;

    params[offset++] = 0x05;                // PassiveOnly | PICCOnly
    params[offset++] = 0x04;                // ATQA=0x0004，LSB 先传
    params[offset++] = 0x00;
    params[offset++] = uid[1];              // PN532 固定首字节 0x08
    params[offset++] = uid[2];
    params[offset++] = uid[3];
    params[offset++] = 0x20;                // ISO14443-4 PICC
    offset += 18;                           // FeliCaParams：PICC-only 下不用
    offset += 10;                           // NFCID3t：不启用 DEP
    params[offset++] = 0x00;                // LEN_GT
    params[offset++] = 0x00;                // LEN_TK

    rc = command(PN532_CMD_TG_INIT_TARGET, params, sizeof(params),
                 response, sizeof(response), &response_len, response_timeout_ms);
    if (rc != PN532_OK) return rc;
    /* Mode 后可带 InitiatorCommand；PICC-only 时首帧 RATS 已由 PN532 处理。 */
    return response_len >= 1u ? PN532_OK : PN532_ERR_RESPONSE;
}

int pn532_tg_get_data(uint8_t *data, size_t data_capacity, size_t *data_len,
                      uint8_t *target_status, uint32_t response_timeout_ms)
{
    uint8_t response[PN532_TARGET_DATA_MAX_SIZE + 1u];
    size_t response_len = 0;
    size_t payload_len;
    int rc;

    if (!data_len || (data_capacity != 0 && !data)) return PN532_ERR_INVALID_ARG;
    *data_len = 0;
    if (target_status) *target_status = 0xFF;

    rc = command(PN532_CMD_TG_GET_DATA, NULL, 0,
                 response, sizeof(response), &response_len, response_timeout_ms);
    if (rc == PN532_ERR_CAPACITY) return PN532_ERR_TOO_LONG;
    if (rc != PN532_OK) return rc;
    if (response_len == 0) return PN532_ERR_RESPONSE;

    if (target_status) *target_status = response[0];
    if (response[0] != 0) return PN532_ERR_EXCHANGE;
    payload_len = response_len - 1u;
    if (payload_len > data_capacity) {
        *data_len = payload_len;
        return PN532_ERR_CAPACITY;
    }
    if (payload_len != 0) memcpy(data, response + 1u, payload_len);
    *data_len = payload_len;
    return PN532_OK;
}

int pn532_tg_set_data(const uint8_t *data, size_t data_len,
                      uint8_t *target_status, uint32_t response_timeout_ms)
{
    uint8_t response[1];
    size_t response_len = 0;
    int rc;

    if ((!data && data_len != 0) || data_len > PN532_TARGET_DATA_MAX_SIZE) {
        return data_len > PN532_TARGET_DATA_MAX_SIZE ?
               PN532_ERR_TOO_LONG : PN532_ERR_INVALID_ARG;
    }
    if (target_status) *target_status = 0xFF;

    rc = command(PN532_CMD_TG_SET_DATA, data, data_len,
                 response, sizeof(response), &response_len, response_timeout_ms);
    if (rc != PN532_OK) return rc;
    if (response_len != sizeof(response)) return PN532_ERR_RESPONSE;
    if (target_status) *target_status = response[0];
    return response[0] == 0 ? PN532_OK : PN532_ERR_EXCHANGE;
}
