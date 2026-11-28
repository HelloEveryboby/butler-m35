// pn532.h —— PN532 I2C 底层驱动；调用方须在同一任务中串行使用
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define PN532_DEFAULT_TIMEOUT_MS     1000u
#define PN532_UID_MAX_SIZE           10u
#define PN532_TYPE2_PAGE_SIZE        4u
#define PN532_TYPE4_APDU_MAX_SIZE    261u
#define PN532_TYPE4_RESPONSE_MAX_SIZE 258u
#define PN532_TARGET_DATA_MAX_SIZE   262u

typedef enum {
    PN532_OK = 0,
    PN532_ERR_INVALID_ARG = -1,   // 空指针、无效 UID 或参数组合
    PN532_ERR_I2C = -2,           // 共享 I2C、扩展器复位或 IRQ 读取失败
    PN532_ERR_TIMEOUT = -3,       // 等待 PN532 IRQ 超时
    PN532_ERR_NACK = -4,          // PN532 返回 NACK 控制帧
    PN532_ERR_NOT_READY = -5,     // IRQ 有效但 I2C RDY 状态字节不是 0x01
    PN532_ERR_FRAME = -6,         // 前导、帧头、长度或帧尾无效
    PN532_ERR_CHECKSUM = -7,      // 长度校验和或数据校验和错误
    PN532_ERR_RESPONSE = -8,      // TFI、命令+1 或命令响应格式不符
    PN532_ERR_CAPACITY = -9,      // 调用方缓冲区不足，输出长度写为所需长度
    PN532_ERR_TOO_LONG = -10,     // 数据超过本驱动公开上限，未截断
    PN532_ERR_NOT_FOUND = -11,    // 本轮未发现 ISO14443A 目标
    PN532_ERR_EXCHANGE = -12,     // PN532 命令状态非零；适用的 API 可返回原始状态
    PN532_ERR_CARD_REFUSED = -13, // Type 2 卡未返回有效写 ACK
} pn532_status_t;

typedef struct {
    uint8_t ic;
    uint8_t version;
    uint8_t revision;
    uint8_t support;
} pn532_firmware_version_t;

typedef struct {
    uint8_t uid_len;                 // 0..PN532_UID_MAX_SIZE
    uint8_t uid[PN532_UID_MAX_SIZE];
    uint16_t atqa;                   // SENS_RES 转成主机字节序
    uint8_t sak;                     // SEL_RES
} pn532_iso14443a_target_t;

/* 硬件复位、GetFirmwareVersion、SAM Normal 配置，成功后关闭 RF 以节省功耗。
 * version 可为 NULL。失败时不保留需要释放的驱动状态。 */
int pn532_init(pn532_firmware_version_t *version);

/* response_timeout_ms 是 ACK 之后等待命令响应的上限；0 表示只检查一次 IRQ。
 * ACK 本身使用有界的短超时。所有命令 API 均返回 PN532_OK 或负错误码。 */
int pn532_get_firmware_version(pn532_firmware_version_t *version,
                               uint32_t response_timeout_ms);
int pn532_sam_config_normal(uint32_t response_timeout_ms);
int pn532_rf_set(bool on, uint32_t response_timeout_ms);

/* 单目标、106 kbps Type A 轮询。调用前需 pn532_rf_set(true)。
 * 成功返回 PN532_OK 并完整填写 target；无卡返回 PN532_ERR_NOT_FOUND。
 * UID 长度超过 10 字节或响应边界异常会报错，不会截断 UID。 */
int pn532_iso14443a_poll(pn532_iso14443a_target_t *target,
                         uint32_t response_timeout_ms);

/* Type 2（MIFARE Ultralight/NTAG）4 字节页操作，目标须先由轮询选中。
 * READ 按协议返回 16 字节，本 API 校验完整响应后只取所请求页的首 4 字节。
 * WRITE 要求卡返回 0x0A ACK；NACK/异常响应均明确报错。 */
int pn532_type2_read_page(uint8_t page, uint8_t data[PN532_TYPE2_PAGE_SIZE],
                          uint32_t response_timeout_ms);
int pn532_type2_write_page(uint8_t page,
                           const uint8_t data[PN532_TYPE2_PAGE_SIZE],
                           uint32_t response_timeout_ms);

/* 对已选中的 ISO14443-4A 目标执行 InDataExchange。
 * apdu 为 4..261 字节；response 包含完整 R-APDU（数据及 SW1/SW2），不剥离状态字。
 * R-APDU 最大 258 字节（256 字节数据 + SW1/SW2）。
 * response_len 必须非空，入口会清零；成功时为实际 R-APDU 长度。
 * response 为 NULL 时 response_capacity 必须为 0，可用于查询所需容量。
 * 缓冲区不足返回 PN532_ERR_CAPACITY，且 response_len 为所需长度，不复制部分数据。
 * exchange_status 可为 NULL；非空时 0xFF 表示没有可用的 PN532 状态。 */
int pn532_type4a_apdu(const uint8_t *apdu, size_t apdu_len,
                      uint8_t *response, size_t response_capacity,
                      size_t *response_len, uint8_t *exchange_status,
                      uint32_t response_timeout_ms);

/* 仅供只读、非支付 ISO14443-4A NDEF Type 4 模拟的原始 target mode 传输。
 * uid 是外部为本次会话生成的完整 4 字节 UID，首字节必须为 PN532 固定的 0x08；
 * 驱动不保存 UID，也绝不会从读卡结果生成或复制它。
 * 配置为 passive + PICC-only，ATQA=0x0004、SAK=0x20。
 * 上层 nfc.c 必须只允许 NDEF AID、CC/NDEF 选择和 READ BINARY，并拒绝写操作、
 * PPSE 及未知应用；这三个原始 API 本身不解析或授权 APDU。 */
int pn532_tg_init_target(const uint8_t uid[4], uint32_t response_timeout_ms);

/* TgGetData 返回 initiator 的完整 DataIn（例如 C-APDU），最多 262 字节。
 * data_len 必须非空；容量不足时返回所需长度且不截断。target_status 语义同
 * exchange_status。PN532 状态非零时返回 PN532_ERR_EXCHANGE，不交付数据。 */
int pn532_tg_get_data(uint8_t *data, size_t data_capacity, size_t *data_len,
                      uint8_t *target_status, uint32_t response_timeout_ms);

/* TgSetData 发送 0..262 字节 DataOut；data 为 NULL 时长度必须为 0。
 * 成功表示 PN532 已接受响应；非零 target_status 返回 PN532_ERR_EXCHANGE。 */
int pn532_tg_set_data(const uint8_t *data, size_t data_len,
                      uint8_t *target_status, uint32_t response_timeout_ms);
