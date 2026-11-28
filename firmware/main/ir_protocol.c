#include "ir_protocol.h"

#include <string.h>

#define NEC_LEADER_MARK_US   9000u
#define NEC_LEADER_SPACE_US  4500u
#define NEC_REPEAT_SPACE_US  2250u
#define NEC_BIT_MARK_US       560u
#define NEC_ZERO_SPACE_US     560u
#define NEC_ONE_SPACE_US     1690u
#define NEC_TOLERANCE_PERCENT  25u

static uint16_t get_u16(const uint8_t *p)
{
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t get_u32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void put_u16(uint8_t *p, uint16_t value)
{
    p[0] = (uint8_t)value;
    p[1] = (uint8_t)(value >> 8);
}

static void put_u32(uint8_t *p, uint32_t value)
{
    p[0] = (uint8_t)value;
    p[1] = (uint8_t)(value >> 8);
    p[2] = (uint8_t)(value >> 16);
    p[3] = (uint8_t)(value >> 24);
}

void ir_raw_init(ir_raw_t *raw)
{
    if (raw) raw->count = 0;
}

int ir_raw_append(ir_raw_t *raw, bool level, uint32_t duration_us)
{
    if (!raw || duration_us == 0) return IR_ERR_INVALID;
    if (!level && duration_us > IR_MAX_GAP_US) return IR_ERR_GAP_TOO_LONG;
    if (duration_us > IR_MAX_DURATION_US) return IR_ERR_DURATION_OVERFLOW;
    if (raw->count > IR_MAX_SYMBOLS) return IR_ERR_TOO_MANY_SYMBOLS;
    if (raw->count == IR_MAX_SYMBOLS) return IR_ERR_TOO_MANY_SYMBOLS;
    if (raw->count > 0 && raw->symbols[raw->count - 1].level == level) {
        return IR_ERR_INVALID;
    }

    uint64_t total = duration_us;
    for (size_t i = 0; i < raw->count; i++) total += raw->symbols[i].duration_us;
    if (total > IR_MAX_FRAME_US) return IR_ERR_FRAME_TOO_LONG;

    raw->symbols[raw->count].duration_us = (uint16_t)duration_us;
    raw->symbols[raw->count].level = level;
    raw->count++;
    return IR_OK;
}

int ir_raw_validate(const ir_raw_t *raw)
{
    if (!raw || raw->count == 0) return IR_ERR_INVALID;
    if (raw->count > IR_MAX_SYMBOLS) return IR_ERR_TOO_MANY_SYMBOLS;

    uint32_t total = 0;
    for (size_t i = 0; i < raw->count; i++) {
        const ir_symbol_t *symbol = &raw->symbols[i];
        if (symbol->duration_us == 0) return IR_ERR_INVALID;
        if (!symbol->level && symbol->duration_us > IR_MAX_GAP_US) {
            return IR_ERR_GAP_TOO_LONG;
        }
        if (i > 0 && raw->symbols[i - 1].level == symbol->level) {
            return IR_ERR_INVALID;
        }
        total += symbol->duration_us;
        if (total > IR_MAX_FRAME_US) return IR_ERR_FRAME_TOO_LONG;
    }
    return IR_OK;
}

static bool nec_duration_near(uint16_t actual, uint16_t expected)
{
    uint32_t difference = actual > expected ?
                          (uint32_t)actual - expected : (uint32_t)expected - actual;
    return difference <= ((uint32_t)expected * NEC_TOLERANCE_PERCENT) / 100u;
}

static bool nec_symbol(const ir_raw_t *raw, size_t index, bool level, uint16_t duration)
{
    return raw->symbols[index].level == level &&
           nec_duration_near(raw->symbols[index].duration_us, duration);
}

int ir_nec_encode(uint8_t address, uint8_t command, ir_raw_t *out)
{
    if (!out) return IR_ERR_INVALID;
    ir_raw_init(out);

    uint8_t bytes[4] = { address, (uint8_t)~address, command, (uint8_t)~command };
    int rc = ir_raw_append(out, true, NEC_LEADER_MARK_US);
    if (rc == IR_OK) rc = ir_raw_append(out, false, NEC_LEADER_SPACE_US);
    for (size_t i = 0; rc == IR_OK && i < 4; i++) {
        for (uint8_t bit = 0; bit < 8 && rc == IR_OK; bit++) {
            rc = ir_raw_append(out, true, NEC_BIT_MARK_US);
            if (rc == IR_OK) {
                rc = ir_raw_append(out, false,
                                   (bytes[i] & (uint8_t)(1u << bit)) ?
                                   NEC_ONE_SPACE_US : NEC_ZERO_SPACE_US);
            }
        }
    }
    if (rc == IR_OK) rc = ir_raw_append(out, true, NEC_BIT_MARK_US);
    if (rc != IR_OK) ir_raw_init(out);
    return rc;
}

int ir_nec_encode_repeat(ir_raw_t *out)
{
    if (!out) return IR_ERR_INVALID;
    ir_raw_init(out);
    int rc = ir_raw_append(out, true, NEC_LEADER_MARK_US);
    if (rc == IR_OK) rc = ir_raw_append(out, false, NEC_REPEAT_SPACE_US);
    if (rc == IR_OK) rc = ir_raw_append(out, true, NEC_BIT_MARK_US);
    if (rc != IR_OK) ir_raw_init(out);
    return rc;
}

int ir_nec_decode(const ir_raw_t *raw, ir_nec_t *out)
{
    if (!raw || !out) return IR_ERR_INVALID;
    int rc = ir_raw_validate(raw);
    if (rc != IR_OK) return rc;

    size_t data_symbols = 0;
    if (raw->count == 3 || raw->count == 4) {
        data_symbols = 3;
    } else if (raw->count == 67 || raw->count == 68) {
        data_symbols = 67;
    } else {
        return IR_ERR_NOT_NEC;
    }
    if (data_symbols != raw->count &&
        raw->symbols[data_symbols].level != false) {
        return IR_ERR_NOT_NEC;
    }
    if (!nec_symbol(raw, 0, true, NEC_LEADER_MARK_US)) return IR_ERR_NOT_NEC;

    ir_nec_t decoded = { 0, 0, false };
    if (data_symbols == 3) {
        if (!nec_symbol(raw, 1, false, NEC_REPEAT_SPACE_US) ||
            !nec_symbol(raw, 2, true, NEC_BIT_MARK_US)) {
            return IR_ERR_NOT_NEC;
        }
        decoded.repeat = true;
        *out = decoded;
        return IR_OK;
    }

    if (!nec_symbol(raw, 1, false, NEC_LEADER_SPACE_US)) return IR_ERR_NOT_NEC;
    uint8_t bytes[4] = { 0, 0, 0, 0 };
    size_t index = 2;
    for (size_t i = 0; i < 4; i++) {
        for (uint8_t bit = 0; bit < 8; bit++, index += 2) {
            if (!nec_symbol(raw, index, true, NEC_BIT_MARK_US)) {
                return IR_ERR_NOT_NEC;
            }
            if (nec_symbol(raw, index + 1, false, NEC_ZERO_SPACE_US)) {
                continue;
            }
            if (nec_symbol(raw, index + 1, false, NEC_ONE_SPACE_US)) {
                bytes[i] |= (uint8_t)(1u << bit);
                continue;
            }
            return IR_ERR_NOT_NEC;
        }
    }
    if (!nec_symbol(raw, 66, true, NEC_BIT_MARK_US)) return IR_ERR_NOT_NEC;
    if ((uint8_t)(bytes[0] ^ bytes[1]) != 0xffu ||
        (uint8_t)(bytes[2] ^ bytes[3]) != 0xffu) {
        return IR_ERR_NOT_NEC;
    }

    decoded.address = bytes[0];
    decoded.command = bytes[2];
    *out = decoded;
    return IR_OK;
}

uint32_t ir_crc32(const void *data, size_t length)
{
    const uint8_t *bytes = (const uint8_t *)data;
    if (!bytes && length != 0) return 0;

    uint32_t crc = 0xffffffffu;
    for (size_t i = 0; i < length; i++) {
        crc ^= bytes[i];
        for (unsigned bit = 0; bit < 8; bit++) {
            uint32_t mask = (uint32_t)-(int32_t)(crc & 1u);
            crc = (crc >> 1) ^ (0xedb88320u & mask);
        }
    }
    return crc ^ 0xffffffffu;
}

const char *ir_status_str(int status)
{
    switch (status) {
    case IR_OK: return "ok";
    case IR_ERR_INVALID: return "invalid waveform";
    case IR_ERR_CAPACITY: return "buffer too small";
    case IR_ERR_TOO_MANY_SYMBOLS: return "too many symbols";
    case IR_ERR_DURATION_OVERFLOW: return "duration overflow";
    case IR_ERR_GAP_TOO_LONG: return "gap too long";
    case IR_ERR_FRAME_TOO_LONG: return "frame too long";
    case IR_ERR_NOT_NEC: return "not NEC";
    case IR_ERR_TRUNCATED: return "truncated record";
    case IR_ERR_CRC: return "CRC mismatch";
    case IR_ERR_VERSION: return "unsupported version";
    case IR_ERR_CARRIER: return "wrong carrier";
    default: return "unknown error";
    }
}

size_t ir_record_size(size_t symbol_count)
{
    if (symbol_count > IR_MAX_SYMBOLS) return 0;
    return IR_RECORD_HEADER_SIZE + symbol_count * IR_RECORD_SYMBOL_SIZE +
           IR_RECORD_CRC_SIZE;
}

int ir_record_encode(const ir_raw_t *raw, uint8_t *out, size_t capacity,
                     size_t *out_size)
{
    if (!raw || (!out && capacity != 0)) return IR_ERR_INVALID;
    int rc = ir_raw_validate(raw);
    if (rc != IR_OK) return rc;

    size_t required = ir_record_size(raw->count);
    if (out_size) *out_size = required;
    if (capacity < required || !out) return IR_ERR_CAPACITY;

    memcpy(out, "IRRC", 4);
    put_u16(out + 4, IR_RECORD_VERSION);
    put_u16(out + 6, 0);
    put_u32(out + 8, IR_CARRIER_HZ);
    put_u16(out + 12, (uint16_t)raw->count);
    put_u16(out + 14, 0);
    for (size_t i = 0; i < raw->count; i++) {
        uint8_t *entry = out + IR_RECORD_HEADER_SIZE + i * IR_RECORD_SYMBOL_SIZE;
        put_u16(entry, raw->symbols[i].duration_us);
        entry[2] = raw->symbols[i].level ? 1u : 0u;
        entry[3] = 0;
    }
    put_u32(out + required - IR_RECORD_CRC_SIZE,
            ir_crc32(out, required - IR_RECORD_CRC_SIZE));
    return IR_OK;
}

int ir_record_decode(const uint8_t *data, size_t length, ir_raw_t *out)
{
    if (!data || !out) return IR_ERR_INVALID;
    if (length < IR_RECORD_HEADER_SIZE + IR_RECORD_CRC_SIZE) {
        return IR_ERR_TRUNCATED;
    }
    if (memcmp(data, "IRRC", 4) != 0) return IR_ERR_INVALID;

    size_t count = get_u16(data + 12);
    if (count > IR_MAX_SYMBOLS) return IR_ERR_TOO_MANY_SYMBOLS;
    size_t expected = ir_record_size(count);
    if (length < expected) return IR_ERR_TRUNCATED;
    if (length != expected) return IR_ERR_INVALID;

    uint32_t stored_crc = get_u32(data + length - IR_RECORD_CRC_SIZE);
    if (stored_crc != ir_crc32(data, length - IR_RECORD_CRC_SIZE)) {
        return IR_ERR_CRC;
    }
    if (get_u16(data + 4) != IR_RECORD_VERSION) return IR_ERR_VERSION;
    if (get_u32(data + 8) != IR_CARRIER_HZ) return IR_ERR_CARRIER;
    if (get_u16(data + 6) != 0 || get_u16(data + 14) != 0) {
        return IR_ERR_INVALID;
    }
    if (count == 0) return IR_ERR_INVALID;

    ir_raw_init(out);
    for (size_t i = 0; i < count; i++) {
        const uint8_t *entry = data + IR_RECORD_HEADER_SIZE + i * IR_RECORD_SYMBOL_SIZE;
        if (entry[2] > 1 || entry[3] != 0) return IR_ERR_INVALID;
        int rc = ir_raw_append(out, entry[2] != 0, get_u16(entry));
        if (rc != IR_OK) return rc;
    }
    return IR_OK;
}
