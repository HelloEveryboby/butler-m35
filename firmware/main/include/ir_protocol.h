// ir_protocol.h —— 38kHz 解调红外波形、NEC 与持久化记录，纯 C11
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define IR_CARRIER_HZ              38000u
#define IR_MAX_SYMBOLS             1024u
#define IR_MAX_DURATION_US         65535u
#define IR_MAX_GAP_US              60000u
#define IR_MAX_FRAME_US            2000000u
#define IR_RECORD_VERSION          1u
#define IR_RECORD_HEADER_SIZE      16u
#define IR_RECORD_SYMBOL_SIZE      4u
#define IR_RECORD_CRC_SIZE         4u
#define IR_RECORD_MAX_SIZE         (IR_RECORD_HEADER_SIZE + \
                                    IR_MAX_SYMBOLS * IR_RECORD_SYMBOL_SIZE + \
                                    IR_RECORD_CRC_SIZE)

typedef enum {
    IR_OK = 0,
    IR_ERR_INVALID = -1,
    IR_ERR_CAPACITY = -2,
    IR_ERR_TOO_MANY_SYMBOLS = -3,
    IR_ERR_DURATION_OVERFLOW = -4,
    IR_ERR_GAP_TOO_LONG = -5,
    IR_ERR_FRAME_TOO_LONG = -6,
    IR_ERR_NOT_NEC = -7,
    IR_ERR_TRUNCATED = -8,
    IR_ERR_CRC = -9,
    IR_ERR_VERSION = -10,
    IR_ERR_CARRIER = -11,
} ir_status_t;

/* level=true 表示 38kHz 载波开启（mark），false 表示空闲（space）。 */
typedef struct {
    uint16_t duration_us;
    bool level;
} ir_symbol_t;

typedef struct {
    size_t count;
    ir_symbol_t symbols[IR_MAX_SYMBOLS];
} ir_raw_t;

typedef struct {
    uint8_t address;
    uint8_t command;
    bool repeat;
} ir_nec_t;

void ir_raw_init(ir_raw_t *raw);
int ir_raw_append(ir_raw_t *raw, bool level, uint32_t duration_us);
int ir_raw_validate(const ir_raw_t *raw);

/* 标准 NEC：8 位地址、地址反码、8 位命令、命令反码，低位先发。 */
int ir_nec_encode(uint8_t address, uint8_t command, ir_raw_t *out);
int ir_nec_encode_repeat(ir_raw_t *out);
int ir_nec_decode(const ir_raw_t *raw, ir_nec_t *out);

uint32_t ir_crc32(const void *data, size_t length);
const char *ir_status_str(int status);

/* NVS 记录使用固定小端格式：头、4 字节/symbol、CRC32，不依赖结构体布局。 */
size_t ir_record_size(size_t symbol_count);
int ir_record_encode(const ir_raw_t *raw, uint8_t *out, size_t capacity,
                     size_t *out_size);
int ir_record_decode(const uint8_t *data, size_t length, ir_raw_t *out);
