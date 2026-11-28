#include "ndef.h"

#include <string.h>

#define NDEF_FLAG_ME  0x40u
#define NDEF_FLAG_CF  0x20u
#define NDEF_FLAG_SR  0x10u
#define NDEF_FLAG_IL  0x08u
#define NDEF_TNF_WELL_KNOWN 0x01u

const uint8_t ndef_type4_aid[NDEF_TYPE4_AID_SIZE] = {
    0xd2, 0x76, 0x00, 0x00, 0x85, 0x01, 0x01
};

static const char *const uri_prefixes[] = {
    "",
    "http://www.", "https://www.", "http://", "https://", "tel:", "mailto:",
    "ftp://anonymous:anonymous@", "ftp://ftp.", "ftps://", "sftp://", "smb://",
    "nfs://", "ftp://", "dav://", "news:", "telnet://", "imap:", "rtsp://",
    "urn:", "pop:", "sip:", "sips:", "tftp:", "btspp://", "btl2cap://",
    "btgoep://", "tcpobex://", "irdaobex://", "file://", "urn:epc:id:",
    "urn:epc:tag:", "urn:epc:pat:", "urn:epc:raw:", "urn:epc:", "urn:nfc:"
};

const char *ndef_uri_prefix(uint8_t uri_code)
{
    if (uri_code >= sizeof(uri_prefixes) / sizeof(uri_prefixes[0])) return NULL;
    return uri_prefixes[uri_code];
}

static int begin_record(size_t payload_length, uint8_t type,
                        uint8_t *out, size_t capacity, size_t *out_size,
                        uint8_t **payload)
{
    if (payload_length > UINT32_MAX) return NDEF_ERR_LENGTH;
    bool short_record = payload_length <= 255u;
    size_t length_field_size = short_record ? 1u : 4u;
    size_t required = 2u + length_field_size + 1u + payload_length;
    if (out_size) *out_size = required;
    if (capacity < required || !out) return NDEF_ERR_CAPACITY;

    out[0] = (uint8_t)(0x80u | NDEF_FLAG_ME | NDEF_TNF_WELL_KNOWN |
                       (short_record ? NDEF_FLAG_SR : 0u));
    out[1] = 1;
    if (short_record) {
        out[2] = (uint8_t)payload_length;
    } else {
        out[2] = (uint8_t)(payload_length >> 24);
        out[3] = (uint8_t)(payload_length >> 16);
        out[4] = (uint8_t)(payload_length >> 8);
        out[5] = (uint8_t)payload_length;
    }
    out[2 + length_field_size] = type;
    *payload = out + 3 + length_field_size;
    return NDEF_OK;
}

int ndef_encode_text(const char *language, const char *text,
                     uint8_t *out, size_t capacity, size_t *out_size)
{
    if (!language || !text || (!out && capacity != 0)) return NDEF_ERR_INVALID;
    size_t language_length = strlen(language);
    size_t text_length = strlen(text);
    if (language_length > 63u) return NDEF_ERR_LENGTH;
    if (text_length > SIZE_MAX - language_length - 1u) return NDEF_ERR_LENGTH;

    uint8_t *payload = NULL;
    int rc = begin_record(1u + language_length + text_length, 'T',
                          out, capacity, out_size, &payload);
    if (rc != NDEF_OK) return rc;
    payload[0] = (uint8_t)language_length;
    memcpy(payload + 1, language, language_length);
    memcpy(payload + 1 + language_length, text, text_length);
    return NDEF_OK;
}

int ndef_encode_uri(const char *uri, uint8_t *out, size_t capacity,
                    size_t *out_size)
{
    if (!uri || (!out && capacity != 0)) return NDEF_ERR_INVALID;
    size_t uri_length = strlen(uri);
    size_t prefix_length = 0;
    uint8_t uri_code = 0;
    for (uint8_t i = 1; i < sizeof(uri_prefixes) / sizeof(uri_prefixes[0]); i++) {
        size_t length = strlen(uri_prefixes[i]);
        if (length > prefix_length && length <= uri_length &&
            memcmp(uri, uri_prefixes[i], length) == 0) {
            prefix_length = length;
            uri_code = i;
        }
    }

    uint8_t *payload = NULL;
    int rc = begin_record(1u + uri_length - prefix_length, 'U',
                          out, capacity, out_size, &payload);
    if (rc != NDEF_OK) return rc;
    payload[0] = uri_code;
    memcpy(payload + 1, uri + prefix_length, uri_length - prefix_length);
    return NDEF_OK;
}

int ndef_parse(const uint8_t *message, size_t length, ndef_record_t *out)
{
    if (!message || !out) return NDEF_ERR_INVALID;
    if (length < 4) return NDEF_ERR_TRUNCATED;

    uint8_t flags = message[0];
    if ((flags & 0x80u) == 0 || (flags & NDEF_FLAG_ME) == 0 ||
        (flags & NDEF_FLAG_CF) != 0 || (flags & 0x07u) != NDEF_TNF_WELL_KNOWN) {
        return NDEF_ERR_UNSUPPORTED;
    }
    bool short_record = (flags & NDEF_FLAG_SR) != 0;
    size_t cursor = 1;
    uint8_t type_length = message[cursor++];
    if (type_length != 1) return NDEF_ERR_UNSUPPORTED;

    uint32_t payload_length;
    if (short_record) {
        if (cursor >= length) return NDEF_ERR_TRUNCATED;
        payload_length = message[cursor++];
    } else {
        if (length - cursor < 4) return NDEF_ERR_TRUNCATED;
        payload_length = ((uint32_t)message[cursor] << 24) |
                         ((uint32_t)message[cursor + 1] << 16) |
                         ((uint32_t)message[cursor + 2] << 8) |
                         message[cursor + 3];
        cursor += 4;
    }

    size_t id_length = 0;
    if ((flags & NDEF_FLAG_IL) != 0) {
        if (cursor >= length) return NDEF_ERR_TRUNCATED;
        id_length = message[cursor++];
    }
    if (cursor >= length) return NDEF_ERR_TRUNCATED;
    uint8_t type = message[cursor++];
    if (id_length > length - cursor) return NDEF_ERR_TRUNCATED;
    cursor += id_length;
    if (payload_length > length - cursor) return NDEF_ERR_TRUNCATED;
    const uint8_t *payload = message + cursor;
    cursor += payload_length;
    if (cursor != length) return NDEF_ERR_INVALID;

    ndef_record_t decoded;
    memset(&decoded, 0, sizeof(decoded));
    if (type == 'T') {
        if (payload_length < 1) return NDEF_ERR_TRUNCATED;
        uint8_t status = payload[0];
        if ((status & 0x80u) != 0) return NDEF_ERR_UNSUPPORTED;
        if ((status & 0x40u) != 0) return NDEF_ERR_INVALID;
        size_t language_length = status & 0x3fu;
        if (language_length > payload_length - 1u) return NDEF_ERR_TRUNCATED;
        decoded.type = NDEF_RECORD_TEXT;
        decoded.language = payload + 1;
        decoded.language_length = language_length;
        decoded.data = payload + 1 + language_length;
        decoded.data_length = payload_length - 1u - language_length;
    } else if (type == 'U') {
        if (payload_length < 1) return NDEF_ERR_TRUNCATED;
        if (!ndef_uri_prefix(payload[0])) return NDEF_ERR_UNSUPPORTED;
        decoded.type = NDEF_RECORD_URI;
        decoded.uri_code = payload[0];
        decoded.data = payload + 1;
        decoded.data_length = payload_length - 1u;
    } else {
        return NDEF_ERR_UNSUPPORTED;
    }
    *out = decoded;
    return NDEF_OK;
}

static size_t type2_length_field_size(size_t message_length)
{
    return message_length < 255u ? 1u : 3u;
}

int ndef_type2_tlv_encode(const uint8_t *message, size_t message_length,
                          uint8_t *out, size_t capacity, size_t *out_size)
{
    if ((!message && message_length != 0) || (!out && capacity != 0)) {
        return NDEF_ERR_INVALID;
    }
    if (message_length > UINT16_MAX) return NDEF_ERR_LENGTH;
    size_t required = 1u + type2_length_field_size(message_length) +
                      message_length + 1u;
    if (out_size) *out_size = required;
    if (capacity < required || !out) return NDEF_ERR_CAPACITY;

    size_t cursor = 0;
    out[cursor++] = 0x03;
    if (message_length < 255u) {
        out[cursor++] = (uint8_t)message_length;
    } else {
        out[cursor++] = 0xff;
        out[cursor++] = (uint8_t)(message_length >> 8);
        out[cursor++] = (uint8_t)message_length;
    }
    memcpy(out + cursor, message, message_length);
    cursor += message_length;
    out[cursor] = 0xfe;
    return NDEF_OK;
}

static int type2_read_length(const uint8_t *memory, size_t memory_size,
                             size_t *cursor, size_t *value_length)
{
    if (*cursor >= memory_size) return NDEF_ERR_TRUNCATED;
    uint8_t first = memory[(*cursor)++];
    if (first != 0xff) {
        *value_length = first;
        return NDEF_OK;
    }
    if (memory_size - *cursor < 2) return NDEF_ERR_TRUNCATED;
    *value_length = ((size_t)memory[*cursor] << 8) | memory[*cursor + 1];
    *cursor += 2;
    return NDEF_OK;
}

static int type2_parse_lock_control(ndef_type2_message_t *info,
                                    const uint8_t *memory, size_t memory_size,
                                    size_t value_offset)
{
    uint8_t position = memory[value_offset];
    uint8_t count = memory[value_offset + 1];
    uint8_t control = memory[value_offset + 2];
    unsigned lock_shift = control >> 4;
    unsigned page_shift = control & 0x0fu;
    if (count == 0 || lock_shift >= 16 || page_shift >= 16) {
        return NDEF_ERR_INVALID;
    }

    size_t bytes_per_page = (size_t)1u << page_shift;
    size_t lock_offset = (size_t)(position >> 4) * bytes_per_page +
                         (position & 0x0fu);
    size_t lock_bytes = ((size_t)count + 7u) / 8u;
    if (lock_offset > memory_size || lock_bytes > memory_size - lock_offset) {
        return NDEF_ERR_INVALID;
    }
    info->has_lock_control = true;
    info->lock_bits_offset = lock_offset;
    info->lock_bits_count = count;
    info->bytes_per_page = (uint16_t)bytes_per_page;
    info->bytes_per_lock_bit = (uint16_t)(1u << lock_shift);
    return NDEF_OK;
}

static int type2_scan(const uint8_t *memory, size_t memory_size,
                      ndef_type2_message_t *info, size_t *write_offset)
{
    if (!memory || !info || memory_size < NDEF_TYPE2_FIRST_TLV_OFFSET) {
        return NDEF_ERR_INVALID;
    }
    memset(info, 0, sizeof(*info));
    size_t cursor = NDEF_TYPE2_FIRST_TLV_OFFSET;
    while (cursor < memory_size) {
        size_t tlv_offset = cursor;
        uint8_t type = memory[cursor++];
        if (type == 0x00) continue;
        if (type == 0xfe) {
            if (write_offset) *write_offset = tlv_offset;
            return NDEF_ERR_NOT_FOUND;
        }

        size_t value_length;
        int rc = type2_read_length(memory, memory_size, &cursor, &value_length);
        if (rc != NDEF_OK) return rc;
        size_t value_offset = cursor;
        if (value_length > memory_size - cursor) return NDEF_ERR_TRUNCATED;
        if (type == 0x01) {
            if (value_length != 3 || info->has_lock_control) return NDEF_ERR_INVALID;
            rc = type2_parse_lock_control(info, memory, memory_size, value_offset);
            if (rc != NDEF_OK) return rc;
        } else if (type == 0x03) {
            info->message = memory + value_offset;
            info->message_length = value_length;
            info->tlv_offset = tlv_offset;
            info->value_offset = value_offset;
            info->tlv_length = value_offset + value_length - tlv_offset;
            if (write_offset) *write_offset = tlv_offset;
            return NDEF_OK;
        }
        cursor += value_length;
    }
    if (write_offset) *write_offset = cursor;
    return NDEF_ERR_NOT_FOUND;
}

int ndef_type2_tlv_parse(const uint8_t *memory, size_t memory_size,
                         ndef_type2_message_t *out)
{
    if (!out) return NDEF_ERR_INVALID;
    return type2_scan(memory, memory_size, out, NULL);
}

static int type2_check_locks(const uint8_t *memory, size_t memory_size,
                             const ndef_type2_message_t *info,
                             size_t offset, size_t length)
{
    if (length == 0) return NDEF_OK;
    size_t end = offset + length;
    size_t static_end = end < 64u ? end : 64u;
    uint8_t lock0 = memory[10];
    uint8_t lock1 = memory[11];

    for (size_t position = offset; position < static_end;) {
        size_t page = position / NDEF_TYPE2_PAGE_SIZE;
        size_t next = (page + 1u) * NDEF_TYPE2_PAGE_SIZE;
        bool locked = false;
        if (page == 3) {
            locked = (lock0 & 0x08u) != 0;
        } else if (page >= 4 && page <= 7) {
            locked = (lock0 & (uint8_t)(1u << page)) != 0;
        } else if (page >= 8 && page <= 15) {
            locked = (lock1 & (uint8_t)(1u << (page - 8))) != 0;
        }
        if (locked) return NDEF_ERR_LOCKED;
        position = next;
    }

    for (size_t position = offset < 64u ? 64u : offset; position < end; position++) {
        if (!info->has_lock_control || info->bytes_per_lock_bit == 0) {
            return NDEF_ERR_UNSUPPORTED;
        }
        size_t bit = (position - 64u) / info->bytes_per_lock_bit;
        if (bit >= info->lock_bits_count) return NDEF_ERR_UNSUPPORTED;
        size_t lock_byte = info->lock_bits_offset + bit / 8u;
        if (lock_byte >= memory_size) return NDEF_ERR_INVALID;
        if ((memory[lock_byte] & (uint8_t)(1u << (bit % 8u))) != 0) {
            return NDEF_ERR_LOCKED;
        }
    }
    return NDEF_OK;
}

int ndef_type2_tlv_write(uint8_t *memory, size_t memory_size,
                         const uint8_t *message, size_t message_length,
                         size_t *written)
{
    if ((!message && message_length != 0)) return NDEF_ERR_INVALID;
    if (message_length > UINT16_MAX) return NDEF_ERR_LENGTH;

    ndef_type2_message_t info;
    size_t offset = 0;
    int rc = type2_scan(memory, memory_size, &info, &offset);
    if (rc != NDEF_OK && rc != NDEF_ERR_NOT_FOUND) return rc;

    size_t required = 1u + type2_length_field_size(message_length) +
                      message_length + 1u;
    if (written) *written = required;
    if (offset > memory_size || required > memory_size - offset) {
        return NDEF_ERR_CAPACITY;
    }
    rc = type2_check_locks(memory, memory_size, &info, offset, required);
    if (rc != NDEF_OK) return rc;
    return ndef_type2_tlv_encode(message, message_length, memory + offset,
                                 memory_size - offset, written);
}

int ndef_type4_file_encode(const uint8_t *message, size_t message_length,
                           uint8_t *out, size_t capacity, size_t *out_size)
{
    if ((!message && message_length != 0) || (!out && capacity != 0)) {
        return NDEF_ERR_INVALID;
    }
    if (message_length > UINT16_MAX - 2u) return NDEF_ERR_LENGTH;
    size_t required = message_length + 2u;
    if (out_size) *out_size = required;
    if (capacity < required || !out) return NDEF_ERR_CAPACITY;
    out[0] = (uint8_t)(message_length >> 8);
    out[1] = (uint8_t)message_length;
    memcpy(out + 2, message, message_length);
    return NDEF_OK;
}

int ndef_type4_file_parse(const uint8_t *file, size_t file_size,
                          const uint8_t **message, size_t *message_length)
{
    if (!file || !message || !message_length) return NDEF_ERR_INVALID;
    if (file_size < 2) return NDEF_ERR_TRUNCATED;
    size_t declared = ((size_t)file[0] << 8) | file[1];
    if (declared > file_size - 2u) return NDEF_ERR_TRUNCATED;
    if (declared != file_size - 2u) return NDEF_ERR_LENGTH;
    *message = file + 2;
    *message_length = declared;
    return NDEF_OK;
}

int ndef_type4_tag_init(ndef_type4_tag_t *tag,
                        const uint8_t *ndef_file, size_t ndef_file_size)
{
    if (!tag || !ndef_file) return NDEF_ERR_INVALID;
    const uint8_t *message;
    size_t message_length;
    int rc = ndef_type4_file_parse(ndef_file, ndef_file_size,
                                   &message, &message_length);
    if (rc != NDEF_OK) return rc;

    memset(tag, 0, sizeof(*tag));
    tag->ndef_file = ndef_file;
    tag->ndef_file_size = ndef_file_size;
    tag->selected = NDEF_TYPE4_SELECTED_NONE;
    static const uint8_t cc_prefix[] = {
        0x00, 0x0f, 0x20, 0x00, 0xff, 0x00, 0xff, 0x04, 0x06, 0xe1, 0x04
    };
    memcpy(tag->cc, cc_prefix, sizeof(cc_prefix));
    tag->cc[11] = (uint8_t)(ndef_file_size >> 8);
    tag->cc[12] = (uint8_t)ndef_file_size;
    tag->cc[13] = 0x00;
    tag->cc[14] = 0xff;
    return NDEF_OK;
}

typedef struct {
    uint8_t cla;
    uint8_t ins;
    uint8_t p1;
    uint8_t p2;
    const uint8_t *data;
    size_t data_length;
    bool has_le;
    uint8_t le;
} apdu_t;

static int apdu_parse(const uint8_t *bytes, size_t length, apdu_t *apdu)
{
    if (length < 4) return NDEF_ERR_TRUNCATED;
    memset(apdu, 0, sizeof(*apdu));
    apdu->cla = bytes[0];
    apdu->ins = bytes[1];
    apdu->p1 = bytes[2];
    apdu->p2 = bytes[3];
    if (length == 4) return NDEF_OK;
    if (length == 5) {
        apdu->has_le = true;
        apdu->le = bytes[4];
        return NDEF_OK;
    }

    size_t lc = bytes[4];
    if (lc == 0) return NDEF_ERR_UNSUPPORTED;
    if (lc > length - 5u) return NDEF_ERR_TRUNCATED;
    apdu->data = bytes + 5;
    apdu->data_length = lc;
    size_t remaining = length - 5u - lc;
    if (remaining > 1) return NDEF_ERR_LENGTH;
    if (remaining == 1) {
        apdu->has_le = true;
        apdu->le = bytes[5 + lc];
    }
    return NDEF_OK;
}

static int apdu_status(uint16_t status, uint8_t *response, size_t capacity,
                       size_t *response_size)
{
    *response_size = 2;
    if (capacity < 2 || !response) return NDEF_ERR_CAPACITY;
    response[0] = (uint8_t)(status >> 8);
    response[1] = (uint8_t)status;
    return NDEF_OK;
}

static int apdu_data(const uint8_t *data, size_t data_length,
                     uint8_t *response, size_t capacity, size_t *response_size)
{
    *response_size = data_length + 2u;
    if (capacity < *response_size || !response) return NDEF_ERR_CAPACITY;
    memcpy(response, data, data_length);
    response[data_length] = 0x90;
    response[data_length + 1] = 0x00;
    return NDEF_OK;
}

int ndef_type4_handle_apdu(ndef_type4_tag_t *tag,
                           const uint8_t *apdu_bytes, size_t apdu_length,
                           uint8_t *response, size_t response_capacity,
                           size_t *response_size)
{
    if (!tag || !apdu_bytes || !response_size || (!response && response_capacity != 0)) {
        return NDEF_ERR_INVALID;
    }
    *response_size = 0;
    apdu_t apdu;
    if (apdu_parse(apdu_bytes, apdu_length, &apdu) != NDEF_OK) {
        return apdu_status(NDEF_SW_WRONG_LENGTH, response, response_capacity,
                           response_size);
    }
    if (apdu.cla != 0x00) {
        return apdu_status(NDEF_SW_CLA_NOT_SUPPORTED, response, response_capacity,
                           response_size);
    }

    if (apdu.ins == 0xa4) {
        if (apdu.p2 != 0x00 && apdu.p2 != 0x0c) {
            return apdu_status(NDEF_SW_WRONG_PARAMETERS, response, response_capacity,
                               response_size);
        }
        if (apdu.p1 == 0x04) {
            tag->application_selected = false;
            tag->selected = NDEF_TYPE4_SELECTED_NONE;
            if (apdu.data_length != NDEF_TYPE4_AID_SIZE ||
                memcmp(apdu.data, ndef_type4_aid, NDEF_TYPE4_AID_SIZE) != 0) {
                return apdu_status(NDEF_SW_NOT_FOUND, response, response_capacity,
                                   response_size);
            }
            tag->application_selected = true;
            return apdu_status(NDEF_SW_SUCCESS, response, response_capacity,
                               response_size);
        }
        if (apdu.p1 == 0x00) {
            if (apdu.data_length != 2) {
                return apdu_status(NDEF_SW_WRONG_LENGTH, response, response_capacity,
                                   response_size);
            }
            if (!tag->application_selected) {
                return apdu_status(NDEF_SW_CONDITIONS, response, response_capacity,
                                   response_size);
            }
            uint16_t file_id = (uint16_t)(((uint16_t)apdu.data[0] << 8) | apdu.data[1]);
            tag->selected = NDEF_TYPE4_SELECTED_NONE;
            if (file_id == NDEF_TYPE4_CC_FILE_ID) {
                tag->selected = NDEF_TYPE4_SELECTED_CC;
            } else if (file_id == NDEF_TYPE4_NDEF_FILE_ID) {
                tag->selected = NDEF_TYPE4_SELECTED_NDEF;
            } else {
                return apdu_status(NDEF_SW_NOT_FOUND, response, response_capacity,
                                   response_size);
            }
            return apdu_status(NDEF_SW_SUCCESS, response, response_capacity,
                               response_size);
        }
        return apdu_status(NDEF_SW_WRONG_PARAMETERS, response, response_capacity,
                           response_size);
    }

    if (apdu.ins == 0xb0) {
        if (apdu.data_length != 0 || !apdu.has_le) {
            return apdu_status(NDEF_SW_WRONG_LENGTH, response, response_capacity,
                               response_size);
        }
        if (!tag->application_selected || tag->selected == NDEF_TYPE4_SELECTED_NONE) {
            return apdu_status(NDEF_SW_CONDITIONS, response, response_capacity,
                               response_size);
        }
        if ((apdu.p1 & 0x80u) != 0) {
            return apdu_status(NDEF_SW_WRONG_OFFSET, response, response_capacity,
                               response_size);
        }
        const uint8_t *file = tag->selected == NDEF_TYPE4_SELECTED_CC ?
                              tag->cc : tag->ndef_file;
        size_t file_size = tag->selected == NDEF_TYPE4_SELECTED_CC ?
                           NDEF_TYPE4_CC_SIZE : tag->ndef_file_size;
        size_t offset = ((size_t)apdu.p1 << 8) | apdu.p2;
        size_t read_length = apdu.le == 0 ? 256u : apdu.le;
        if (offset >= file_size || read_length > file_size - offset) {
            return apdu_status(NDEF_SW_WRONG_OFFSET, response, response_capacity,
                               response_size);
        }
        return apdu_data(file + offset, read_length, response, response_capacity,
                         response_size);
    }

    return apdu_status(NDEF_SW_INS_NOT_SUPPORTED, response, response_capacity,
                       response_size);
}
