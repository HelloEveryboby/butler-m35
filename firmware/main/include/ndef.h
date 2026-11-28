// ndef.h —— 文本/URI NDEF、Type 2 TLV 与只读 Type 4A 状态机，纯 C11
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define NDEF_TYPE2_FIRST_TLV_OFFSET 16u
#define NDEF_TYPE2_PAGE_SIZE        4u
#define NDEF_TYPE4_CC_SIZE          15u
#define NDEF_TYPE4_CC_FILE_ID       0xe103u
#define NDEF_TYPE4_NDEF_FILE_ID     0xe104u
#define NDEF_TYPE4_AID_SIZE         7u

#define NDEF_SW_SUCCESS             0x9000u
#define NDEF_SW_WRONG_LENGTH        0x6700u
#define NDEF_SW_CONDITIONS          0x6985u
#define NDEF_SW_NOT_FOUND           0x6a82u
#define NDEF_SW_WRONG_PARAMETERS    0x6a86u
#define NDEF_SW_WRONG_OFFSET        0x6b00u
#define NDEF_SW_INS_NOT_SUPPORTED   0x6d00u
#define NDEF_SW_CLA_NOT_SUPPORTED   0x6e00u

typedef enum {
    NDEF_OK = 0,
    NDEF_ERR_INVALID = -1,
    NDEF_ERR_TRUNCATED = -2,
    NDEF_ERR_CAPACITY = -3,
    NDEF_ERR_UNSUPPORTED = -4,
    NDEF_ERR_LENGTH = -5,
    NDEF_ERR_NOT_FOUND = -6,
    NDEF_ERR_LOCKED = -7,
} ndef_status_t;

typedef enum {
    NDEF_RECORD_TEXT,
    NDEF_RECORD_URI,
} ndef_record_type_t;

/* data/language 指向原消息，不分配内存；URI 的 data 不含 uri_code。 */
typedef struct {
    ndef_record_type_t type;
    const uint8_t *data;
    size_t data_length;
    const uint8_t *language;
    size_t language_length;
    uint8_t uri_code;
} ndef_record_t;

int ndef_encode_text(const char *language, const char *text,
                     uint8_t *out, size_t capacity, size_t *out_size);
int ndef_encode_uri(const char *uri, uint8_t *out, size_t capacity,
                    size_t *out_size);
int ndef_parse(const uint8_t *message, size_t length, ndef_record_t *out);
const char *ndef_uri_prefix(uint8_t uri_code);

int ndef_type2_tlv_encode(const uint8_t *message, size_t message_length,
                          uint8_t *out, size_t capacity, size_t *out_size);

typedef struct {
    const uint8_t *message;
    size_t message_length;
    size_t tlv_offset;
    size_t value_offset;
    size_t tlv_length;
    bool has_lock_control;
    size_t lock_bits_offset;
    size_t lock_bits_count;
    uint16_t bytes_per_page;
    uint16_t bytes_per_lock_bit;
} ndef_type2_message_t;

/* memory 从 Type 2 的 page 0 开始，TLV 从 page 4（偏移 16）开始。 */
int ndef_type2_tlv_parse(const uint8_t *memory, size_t memory_size,
                         ndef_type2_message_t *out);

/* 原位新增/替换首个 NDEF TLV；写前检查静态及 Lock Control TLV 动态锁位。 */
int ndef_type2_tlv_write(uint8_t *memory, size_t memory_size,
                         const uint8_t *message, size_t message_length,
                         size_t *written);

/* Type 4 NDEF 文件由两字节大端 NLEN 和消息组成。 */
int ndef_type4_file_encode(const uint8_t *message, size_t message_length,
                           uint8_t *out, size_t capacity, size_t *out_size);
int ndef_type4_file_parse(const uint8_t *file, size_t file_size,
                          const uint8_t **message, size_t *message_length);

typedef enum {
    NDEF_TYPE4_SELECTED_NONE,
    NDEF_TYPE4_SELECTED_CC,
    NDEF_TYPE4_SELECTED_NDEF,
} ndef_type4_selected_t;

typedef struct {
    const uint8_t *ndef_file;
    size_t ndef_file_size;
    bool application_selected;
    ndef_type4_selected_t selected;
    uint8_t cc[NDEF_TYPE4_CC_SIZE];
} ndef_type4_tag_t;

extern const uint8_t ndef_type4_aid[NDEF_TYPE4_AID_SIZE];

int ndef_type4_tag_init(ndef_type4_tag_t *tag,
                        const uint8_t *ndef_file, size_t ndef_file_size);

/* 返回 NDEF_OK 表示 APDU 已处理（包括非 9000 状态）；响应末尾总是 SW1/SW2。 */
int ndef_type4_handle_apdu(ndef_type4_tag_t *tag,
                           const uint8_t *apdu, size_t apdu_length,
                           uint8_t *response, size_t response_capacity,
                           size_t *response_size);
