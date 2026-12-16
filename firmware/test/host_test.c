// host_test.c —— 纯逻辑单测：WAV 头、24→16bit 转换、分片完整性
#include "../main/include/wav.h"
#include "../main/include/pcm.h"
#include "../main/include/ir_protocol.h"
#include "../main/include/ndef.h"
#include "../main/include/pairing.h"
#include "../main/include/record_guard.h"
#include "../main/include/power_key_logic.h"
#include "../main/include/link_policy.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_fail = 0;
static int g_checks = 0;

#define CHECK(cond, msg) do { \
    g_checks++; \
    if (cond) { printf("  ok   %s\n", msg); } \
    else { printf("  FAIL %s  (%s:%d)\n", msg, __FILE__, __LINE__); g_fail++; } \
} while (0)

static void test_header(void)
{
    printf("[wav header]\n");
    wav_header_t h;
    wav_build_header(&h, 1, 16000, 16, 32000);

    CHECK(memcmp(h.riff, "RIFF", 4) == 0, "RIFF 标识");
    CHECK(memcmp(h.wave, "WAVE", 4) == 0, "WAVE 标识");
    CHECK(h.audio_format == 1, "PCM 格式号");
    CHECK(h.channels == 1, "单声道");
    CHECK(h.sample_rate == 16000, "采样率 16k");
    CHECK(h.block_align == 2, "block_align=2");
    CHECK(h.byte_rate == 32000, "byte_rate=32000");
    CHECK(h.data_size == 32000, "data_size 写入");
    CHECK(h.riff_size == 36 + 32000, "riff_size = 36 + data");
    CHECK(sizeof(wav_header_t) == 44, "头长度 44 字节");
}

static void test_patch(void)
{
    printf("[wav patch size]\n");
    const char *path = "/tmp/m35_test.wav";
    FILE *fp = fopen(path, "wb");
    wav_header_t h;
    wav_build_header(&h, 1, 16000, 16, 0);
    fwrite(&h, sizeof(h), 1, fp);

    int16_t pcm[1600];
    memset(pcm, 0x11, sizeof(pcm));
    fwrite(pcm, sizeof(int16_t), 1600, fp);
    fclose(fp);

    fp = fopen(path, "r+b");
    int rc = wav_patch_size(fp, 3200);
    fclose(fp);
    CHECK(rc == 0, "回填返回 0");

    fp = fopen(path, "rb");
    wav_header_t r;
    size_t nr = fread(&r, sizeof(r), 1, fp);
    fclose(fp);
    CHECK(nr == 1, "回读头成功");
    CHECK(r.data_size == 3200, "data_size 回填正确");
    CHECK(r.riff_size == 36 + 3200, "riff_size 随之更新");
    remove(path);
}

static void test_convert(void)
{
    printf("[24 -> 16 bit]\n");
    int32_t in[6] = {
        0x7FFFFF00,      // 满幅正
        0x7FFFFF80,      // 超幅正，应饱和到 32767
        0x80000000,      // 满幅负
        0x00000000,      // 零
        0x00010000,      // 极小正
        0xFFFF0000,      // 极小负
    };
    int16_t out[6];
    pcm_s32x24_to_s16(in, out, 6);
    CHECK(out[0] == 32767, "满幅正 → 32767");
    CHECK(out[1] == 32767, "超幅正被截到 32767");
    CHECK(out[2] == -32768, "满幅负 → -32768");
    CHECK(out[3] == 0, "零保持零");
    CHECK(out[4] == 1, "1 LSB 不失真");
    CHECK(out[5] == -1, "负 1 LSB 不失真");

    int16_t sig[4] = { 100, -32768, 20000, 0 };
    CHECK(pcm_peak_percent(sig, 4) == 100, "峰值取绝对值");
    int16_t quiet[4] = { 0, 0, 0, 0 };
    CHECK(pcm_peak_percent(quiet, 4) == 0, "静音峰值为 0");
}

static void test_complete(void)
{
    printf("[chunk completeness]\n");
    const char *path = "/tmp/m35_c1.wav";
    FILE *fp = wav_open_for_write(path, 1, 16000, 16);
    CHECK(fp != NULL, "新建 WAV 文件");

    int16_t buf[8000];
    memset(buf, 0, sizeof(buf));
    fwrite(buf, 2, 8000, fp);         // 16000 字节 = 0.5 秒
    fclose(fp);

    CHECK(wav_file_is_complete(path, 32000) == 0, "0.5 秒不算完整分片");
    CHECK(wav_file_is_complete(path, 16000) == 1, "1 秒算完整分片");

    /* 追加到 2 秒 */
    fp = fopen(path, "ab");
    fwrite(buf, 2, 16000, fp);
    fclose(fp);
    CHECK(wav_file_is_complete(path, 32000) == 1, "2 秒算完整分片");

    remove(path);
}

static void record_refresh_crc(uint8_t *record, size_t length)
{
    uint32_t crc = ir_crc32(record, length - IR_RECORD_CRC_SIZE);
    record[length - 4] = (uint8_t)crc;
    record[length - 3] = (uint8_t)(crc >> 8);
    record[length - 2] = (uint8_t)(crc >> 16);
    record[length - 1] = (uint8_t)(crc >> 24);
}

static void test_ir_nec(void)
{
    printf("[ir NEC]\n");
    ir_raw_t raw;
    ir_nec_t decoded;
    CHECK(ir_nec_encode(0x12, 0x34, &raw) == IR_OK, "NEC 编码成功");
    CHECK(raw.count == 67, "NEC 标准帧为 67 symbols");
    CHECK(raw.symbols[0].duration_us == 9000 && raw.symbols[0].level,
          "NEC 9ms 引导载波");
    CHECK(raw.symbols[1].duration_us == 4500 && !raw.symbols[1].level,
          "NEC 4.5ms 引导空闲");
    CHECK(ir_raw_validate(&raw) == IR_OK, "NEC 波形通过 raw 校验");
    CHECK(ir_nec_decode(&raw, &decoded) == IR_OK, "NEC 解码成功");
    CHECK(decoded.address == 0x12 && decoded.command == 0x34 && !decoded.repeat,
          "NEC 地址与命令往返一致");

    CHECK(ir_raw_append(&raw, false, 1000) == IR_OK, "NEC 可携带尾部空闲");
    CHECK(raw.count == 68 && ir_nec_decode(&raw, &decoded) == IR_OK,
          "带尾部空闲的 NEC 可解码");

    ir_raw_t repeat;
    CHECK(ir_nec_encode_repeat(&repeat) == IR_OK && repeat.count == 3,
          "NEC repeat 编码为 3 symbols");
    CHECK(ir_nec_decode(&repeat, &decoded) == IR_OK && decoded.repeat,
          "NEC repeat 解码");

    ir_raw_t bad;
    CHECK(ir_nec_encode(0x12, 0x34, &bad) == IR_OK, "构造地址反码异常帧");
    bad.symbols[3].duration_us = 1690;
    CHECK(ir_nec_decode(&bad, &decoded) == IR_ERR_NOT_NEC,
          "地址与反码不匹配被拒绝");
    CHECK(ir_nec_encode(0x12, 0x34, &bad) == IR_OK, "构造引导时长异常帧");
    bad.symbols[0].duration_us = 1000;
    CHECK(ir_nec_decode(&bad, &decoded) == IR_ERR_NOT_NEC,
          "非法 NEC 引导时长被拒绝");
}

static void test_ir_raw_limits(void)
{
    printf("[ir raw limits]\n");
    ir_raw_t raw;
    ir_raw_init(&raw);
    CHECK(ir_raw_append(&raw, true, 9000) == IR_OK, "raw 添加 mark");
    CHECK(ir_raw_append(&raw, false, 4500) == IR_OK, "raw 添加 space");
    CHECK(ir_raw_append(&raw, true, 560) == IR_OK && raw.count == 3,
          "raw symbol 计数正确");
    CHECK(ir_raw_append(&raw, true, 560) == IR_ERR_INVALID && raw.count == 3,
          "相邻同电平被拒绝且不截断");
    CHECK(ir_raw_append(&raw, false, 0) == IR_ERR_INVALID,
          "零时长被拒绝");
    CHECK(ir_raw_append(&raw, false, IR_MAX_GAP_US + 1u) == IR_ERR_GAP_TOO_LONG,
          "超长间隙有独立错误");
    CHECK(ir_raw_append(&raw, false, 100) == IR_OK, "恢复合法交替电平");
    CHECK(ir_raw_append(&raw, true, IR_MAX_DURATION_US + 1u) ==
          IR_ERR_DURATION_OVERFLOW, "uint16 微秒时长溢出被拒绝");

    ir_raw_init(&raw);
    int rc = IR_OK;
    for (size_t i = 0; i < IR_MAX_SYMBOLS; i++) {
        rc = ir_raw_append(&raw, (i & 1u) == 0, 1);
        if (rc != IR_OK) break;
    }
    CHECK(rc == IR_OK && raw.count == IR_MAX_SYMBOLS, "接受 1024 symbols 上限");
    CHECK(ir_raw_append(&raw, true, 1) == IR_ERR_TOO_MANY_SYMBOLS &&
          raw.count == IR_MAX_SYMBOLS, "第 1025 symbol 显式溢出");

    ir_raw_init(&raw);
    rc = IR_OK;
    for (size_t i = 0; i < 33; i++) {
        rc = ir_raw_append(&raw, (i & 1u) == 0, 60000);
        if (rc != IR_OK) break;
    }
    CHECK(rc == IR_OK, "1.98 秒波形可学习");
    CHECK(ir_raw_append(&raw, false, 60000) == IR_ERR_FRAME_TOO_LONG && raw.count == 33,
          "超过 2 秒的学习帧被拒绝");

    ir_raw_init(&raw);
    raw.count = 2;
    raw.symbols[0].duration_us = 10;
    raw.symbols[0].level = true;
    raw.symbols[1].duration_us = 60001;
    raw.symbols[1].level = false;
    CHECK(ir_raw_validate(&raw) == IR_ERR_GAP_TOO_LONG,
          "外部填充的超长间隙也会校验");
    raw.symbols[1].duration_us = 0;
    CHECK(ir_raw_validate(&raw) == IR_ERR_INVALID, "外部零时长数据无效");
}

static void test_ir_record(void)
{
    printf("[ir record CRC]\n");
    CHECK(ir_crc32("123456789", 9) == 0xcbf43926u, "CRC32 IEEE 标准向量");

    ir_raw_t raw;
    ir_raw_t decoded;
    ir_nec_t nec;
    ir_nec_encode(0x5a, 0xa5, &raw);
    uint8_t record[IR_RECORD_MAX_SIZE];
    size_t length = 0;
    CHECK(ir_record_encode(&raw, NULL, 0, &length) == IR_ERR_CAPACITY &&
          length == ir_record_size(raw.count), "记录编码可查询所需容量");
    CHECK(length == IR_RECORD_HEADER_SIZE + 67 * IR_RECORD_SYMBOL_SIZE +
          IR_RECORD_CRC_SIZE, "版本化记录长度计算正确");
    CHECK(ir_record_encode(&raw, record, length - 1, &length) == IR_ERR_CAPACITY,
          "记录输出容量不足不截断");
    CHECK(ir_record_encode(&raw, record, sizeof(record), &length) == IR_OK,
          "记录编码成功");
    CHECK(ir_record_decode(record, length, &decoded) == IR_OK &&
          decoded.count == raw.count, "记录 CRC 与数据解码成功");
    CHECK(ir_nec_decode(&decoded, &nec) == IR_OK && nec.address == 0x5a &&
          nec.command == 0xa5, "记录恢复后仍是原 NEC 帧");
    CHECK(ir_record_decode(record, length - 1, &decoded) == IR_ERR_TRUNCATED,
          "截断记录被拒绝");

    record[IR_RECORD_HEADER_SIZE + 4] ^= 1u;
    CHECK(ir_record_decode(record, length, &decoded) == IR_ERR_CRC,
          "时长数据篡改触发 CRC 错误");
    ir_record_encode(&raw, record, sizeof(record), &length);
    record[4] = IR_RECORD_VERSION + 1u;
    record_refresh_crc(record, length);
    CHECK(ir_record_decode(record, length, &decoded) == IR_ERR_VERSION,
          "未知记录版本被拒绝");
    ir_record_encode(&raw, record, sizeof(record), &length);
    record[8] ^= 1u;
    record_refresh_crc(record, length);
    CHECK(ir_record_decode(record, length, &decoded) == IR_ERR_CARRIER,
          "非 38kHz 记录被拒绝");
    ir_record_encode(&raw, record, sizeof(record), &length);
    record[IR_RECORD_HEADER_SIZE + 2] = 2;
    record_refresh_crc(record, length);
    CHECK(ir_record_decode(record, length, &decoded) == IR_ERR_INVALID,
          "非法 symbol 电平被拒绝");
}

static void test_ndef_text_uri(void)
{
    printf("[NDEF text and URI]\n");
    uint8_t text_message[128];
    size_t text_length = 0;
    ndef_record_t record;
    CHECK(ndef_encode_text("en", "hello", NULL, 0, &text_length) ==
          NDEF_ERR_CAPACITY && text_length > 0, "文本编码可查询容量");
    CHECK(ndef_encode_text("en", "hello", text_message, text_length - 1,
                           &text_length) == NDEF_ERR_CAPACITY,
          "文本输出容量不足不截断");
    CHECK(ndef_encode_text("en", "hello", text_message, sizeof(text_message),
                           &text_length) == NDEF_OK, "文本 NDEF 编码成功");
    CHECK(ndef_parse(text_message, text_length, &record) == NDEF_OK &&
          record.type == NDEF_RECORD_TEXT, "文本 NDEF 解析成功");
    CHECK(record.language_length == 2 && memcmp(record.language, "en", 2) == 0 &&
          record.data_length == 5 && memcmp(record.data, "hello", 5) == 0,
          "文本语言与 UTF-8 内容正确");
    CHECK(ndef_parse(text_message, text_length - 1, &record) == NDEF_ERR_TRUNCATED,
          "文本 NDEF 截断被拒绝");
    text_message[4] |= 0x80u;
    CHECK(ndef_parse(text_message, text_length, &record) == NDEF_ERR_UNSUPPORTED,
          "UTF-16 文本明确不支持");
    text_message[4] &= 0x7fu;
    text_message[3] = 'X';
    CHECK(ndef_parse(text_message, text_length, &record) == NDEF_ERR_UNSUPPORTED,
          "未知 well-known 类型被拒绝");
    text_message[3] = 'T';
    char long_language[65];
    memset(long_language, 'a', 64);
    long_language[64] = '\0';
    CHECK(ndef_encode_text(long_language, "x", text_message,
                           sizeof(text_message), &text_length) == NDEF_ERR_LENGTH,
          "语言字段超过 63 字节被拒绝");

    uint8_t uri_message[512];
    size_t uri_length = 0;
    CHECK(ndef_encode_uri("http://192.168.4.1/", uri_message,
                          sizeof(uri_message), &uri_length) == NDEF_OK,
          "配网 URI NDEF 编码成功");
    CHECK(ndef_parse(uri_message, uri_length, &record) == NDEF_OK &&
          record.type == NDEF_RECORD_URI && record.uri_code == 3,
          "http:// URI 使用标准前缀码 3");
    CHECK(record.data_length == strlen("192.168.4.1/") &&
          memcmp(record.data, "192.168.4.1/", record.data_length) == 0 &&
          strcmp(ndef_uri_prefix(record.uri_code), "http://") == 0,
          "URI 前缀与剩余字节可还原");
    CHECK(ndef_encode_uri("https://www.example.com", uri_message,
                          sizeof(uri_message), &uri_length) == NDEF_OK &&
          ndef_parse(uri_message, uri_length, &record) == NDEF_OK &&
          record.uri_code == 2, "URI 选择最长匹配前缀");
    CHECK(ndef_encode_uri("custom:value", uri_message, sizeof(uri_message),
                          &uri_length) == NDEF_OK &&
          ndef_parse(uri_message, uri_length, &record) == NDEF_OK &&
          record.uri_code == 0, "未知 URI scheme 使用无前缀编码");
    uri_message[4] = 0xff;
    CHECK(ndef_parse(uri_message, uri_length, &record) == NDEF_ERR_UNSUPPORTED,
          "非法 URI 前缀码被拒绝");
}

static void test_ndef_type2(void)
{
    printf("[NDEF Type 2 TLV]\n");
    uint8_t message[512];
    uint8_t tlv[600];
    size_t message_length;
    size_t tlv_length;
    CHECK(ndef_encode_text("zh", "你好", message, sizeof(message),
                           &message_length) == NDEF_OK, "准备 Type 2 文本消息");
    CHECK(ndef_type2_tlv_encode(message, message_length, tlv, 2, &tlv_length) ==
          NDEF_ERR_CAPACITY && tlv_length == message_length + 3,
          "短 TLV 容量包含终止符");
    CHECK(ndef_type2_tlv_encode(message, message_length, tlv, sizeof(tlv),
                                &tlv_length) == NDEF_OK, "短 NDEF TLV 编码");
    CHECK(tlv[0] == 0x03 && tlv[1] == message_length &&
          tlv[tlv_length - 1] == 0xfe, "短 TLV 类型、长度和终止符正确");

    uint8_t memory[640];
    memset(memory, 0, sizeof(memory));
    memcpy(memory + NDEF_TYPE2_FIRST_TLV_OFFSET, tlv, tlv_length);
    ndef_type2_message_t parsed;
    CHECK(ndef_type2_tlv_parse(memory, sizeof(memory), &parsed) == NDEF_OK &&
          parsed.message_length == message_length &&
          memcmp(parsed.message, message, message_length) == 0,
          "Type 2 内存中的短 TLV 解析");
    CHECK(parsed.tlv_offset == NDEF_TYPE2_FIRST_TLV_OFFSET,
          "TLV 偏移从 page 4 开始");

    char long_uri[301];
    memset(long_uri, 'a', 300);
    memcpy(long_uri, "http://", 7);
    long_uri[300] = '\0';
    CHECK(ndef_encode_uri(long_uri, message, sizeof(message), &message_length) ==
          NDEF_OK && message_length > 255, "构造扩展长度 NDEF 消息");
    CHECK(ndef_type2_tlv_encode(message, message_length, tlv, sizeof(tlv),
                                &tlv_length) == NDEF_OK &&
          tlv[0] == 0x03 && tlv[1] == 0xff &&
          tlv[2] == (uint8_t)(message_length >> 8) &&
          tlv[3] == (uint8_t)message_length, "0xFFFF 形式扩展长度编码");
    memset(memory, 0, sizeof(memory));
    memcpy(memory + NDEF_TYPE2_FIRST_TLV_OFFSET, tlv, tlv_length);
    CHECK(ndef_type2_tlv_parse(memory, sizeof(memory), &parsed) == NDEF_OK &&
          parsed.message_length == message_length &&
          memcmp(parsed.message, message, message_length) == 0,
          "扩展长度 TLV 解析");

    memset(memory, 0, sizeof(memory));
    memory[16] = 0x03;
    memory[17] = 10;
    memory[18] = 'x';
    CHECK(ndef_type2_tlv_parse(memory, 24, &parsed) == NDEF_ERR_TRUNCATED,
          "TLV 声明长度超过内存被报截断");
    memory[16] = 0x03;
    memory[17] = 0xff;
    memory[18] = 0;
    CHECK(ndef_type2_tlv_parse(memory, 19, &parsed) == NDEF_ERR_TRUNCATED,
          "扩展长度字段自身截断被拒绝");
    memory[16] = 0xfe;
    CHECK(ndef_type2_tlv_parse(memory, 24, &parsed) == NDEF_ERR_NOT_FOUND,
          "终止符前无 NDEF 返回未找到");
    CHECK(ndef_type2_tlv_encode((const uint8_t *)"x", 65536, NULL, 0,
                                &tlv_length) == NDEF_ERR_LENGTH,
          "TLV 长度超过 uint16 被拒绝");

    uint8_t static_tag[64];
    memset(static_tag, 0, sizeof(static_tag));
    static_tag[16] = 0xfe;
    size_t written;
    CHECK(ndef_encode_text("en", "lock", message, sizeof(message),
                           &message_length) == NDEF_OK &&
          ndef_type2_tlv_write(static_tag, sizeof(static_tag), message,
                               message_length, &written) == NDEF_OK,
          "未锁 Type 2 标签原位写入");
    CHECK(ndef_type2_tlv_parse(static_tag, sizeof(static_tag), &parsed) == NDEF_OK &&
          parsed.message_length == message_length, "原位写入后可重新解析");
    static_tag[10] = 0x10;
    CHECK(ndef_type2_tlv_write(static_tag, sizeof(static_tag), message,
                               message_length, &written) == NDEF_ERR_LOCKED,
          "page 4 静态锁位阻止 TLV 写入");
    static_tag[10] = 0;

    uint8_t small_tag[20];
    memset(small_tag, 0, sizeof(small_tag));
    small_tag[16] = 0xfe;
    CHECK(ndef_type2_tlv_write(small_tag, sizeof(small_tag), message,
                               message_length, &written) == NDEF_ERR_CAPACITY,
          "Type 2 原位写入容量不足不截断");

    uint8_t dynamic_tag[180];
    memset(dynamic_tag, 0, sizeof(dynamic_tag));
    const uint8_t lock_control[] = { 0x01, 0x03, 0xa0, 0x0c, 0x34 };
    memcpy(dynamic_tag + 16, lock_control, sizeof(lock_control));
    dynamic_tag[21] = 0xfe;
    dynamic_tag[160] = 0x01;
    uint8_t long_payload[55];
    memset(long_payload, 'n', sizeof(long_payload));
    CHECK(ndef_type2_tlv_write(dynamic_tag, sizeof(dynamic_tag), long_payload,
                               sizeof(long_payload), &written) == NDEF_ERR_LOCKED,
          "NTAG213 动态锁位阻止跨 page 16 写入");
    dynamic_tag[160] = 0;
    CHECK(ndef_type2_tlv_write(dynamic_tag, sizeof(dynamic_tag), long_payload,
                               sizeof(long_payload), &written) == NDEF_OK,
          "动态锁位解除后允许写入");
    CHECK(ndef_type2_tlv_parse(dynamic_tag, sizeof(dynamic_tag), &parsed) == NDEF_OK &&
          parsed.has_lock_control && parsed.lock_bits_offset == 160 &&
          parsed.lock_bits_count == 12 && parsed.bytes_per_page == 16 &&
          parsed.bytes_per_lock_bit == 8, "Lock Control TLV 地址与粒度解析正确");

    memset(memory, 0, sizeof(memory));
    memory[16] = 0xfe;
    CHECK(ndef_type2_tlv_write(memory, 128, long_payload, sizeof(long_payload),
                               &written) == NDEF_ERR_UNSUPPORTED,
          "跨区域但无动态锁位信息时拒绝写入");
}

static uint16_t response_sw(const uint8_t *response, size_t length)
{
    return length < 2 ? 0 :
           (uint16_t)(((uint16_t)response[length - 2] << 8) | response[length - 1]);
}

static int select_aid(ndef_type4_tag_t *tag, const uint8_t *aid, size_t aid_length,
                      uint8_t *response, size_t capacity, size_t *response_length)
{
    uint8_t command[40];
    command[0] = 0x00;
    command[1] = 0xa4;
    command[2] = 0x04;
    command[3] = 0x00;
    command[4] = (uint8_t)aid_length;
    memcpy(command + 5, aid, aid_length);
    return ndef_type4_handle_apdu(tag, command, aid_length + 5,
                                  response, capacity, response_length);
}

static int select_file(ndef_type4_tag_t *tag, uint16_t file_id,
                       uint8_t *response, size_t capacity, size_t *response_length)
{
    const uint8_t command[] = {
        0x00, 0xa4, 0x00, 0x00, 0x02,
        (uint8_t)(file_id >> 8), (uint8_t)file_id
    };
    return ndef_type4_handle_apdu(tag, command, sizeof(command),
                                  response, capacity, response_length);
}

static int read_binary(ndef_type4_tag_t *tag, size_t offset, uint8_t le,
                       uint8_t *response, size_t capacity, size_t *response_length)
{
    const uint8_t command[] = {
        0x00, 0xb0, (uint8_t)(offset >> 8), (uint8_t)offset, le
    };
    return ndef_type4_handle_apdu(tag, command, sizeof(command),
                                  response, capacity, response_length);
}

static void test_ndef_type4(void)
{
    printf("[NDEF Type 4A APDU]\n");
    uint8_t message[256];
    uint8_t file[300];
    size_t message_length;
    size_t file_length;
    CHECK(ndef_encode_uri("http://192.168.4.1/", message, sizeof(message),
                          &message_length) == NDEF_OK &&
          ndef_type4_file_encode(message, message_length, file, sizeof(file),
                                 &file_length) == NDEF_OK,
          "Type 4 NLEN 文件编码");
    const uint8_t *parsed_message;
    size_t parsed_length;
    CHECK(ndef_type4_file_parse(file, file_length, &parsed_message,
                                &parsed_length) == NDEF_OK &&
          parsed_length == message_length &&
          memcmp(parsed_message, message, message_length) == 0,
          "Type 4 NLEN 文件解析");
    const uint8_t truncated_file[] = { 0x00, 0x05, 'x' };
    CHECK(ndef_type4_file_parse(truncated_file, sizeof(truncated_file),
                                &parsed_message, &parsed_length) == NDEF_ERR_TRUNCATED,
          "Type 4 NLEN 截断被拒绝");
    const uint8_t trailing_file[] = { 0x00, 0x01, 'x', 'y' };
    CHECK(ndef_type4_file_parse(trailing_file, sizeof(trailing_file),
                                &parsed_message, &parsed_length) == NDEF_ERR_LENGTH,
          "Type 4 NLEN 尾部多余数据被拒绝");

    ndef_type4_tag_t tag;
    CHECK(ndef_type4_tag_init(&tag, file, file_length) == NDEF_OK,
          "只读 Type 4A 标签初始化");
    uint8_t response[512];
    size_t response_length;
    CHECK(read_binary(&tag, 0, 2, response, sizeof(response), &response_length) ==
          NDEF_OK && response_sw(response, response_length) == NDEF_SW_CONDITIONS,
          "未选择文件时 READ BINARY 返回 6985");

    const uint8_t short_apdu[] = { 0x00, 0xa4, 0x04 };
    CHECK(ndef_type4_handle_apdu(&tag, short_apdu, sizeof(short_apdu), response,
                                 sizeof(response), &response_length) == NDEF_OK &&
          response_sw(response, response_length) == NDEF_SW_WRONG_LENGTH,
          "不足 4 字节的 APDU 返回 6700");
    const uint8_t cut_select[] = { 0x00, 0xa4, 0x04, 0x00, 0x07, 0xd2, 0x76, 0x00 };
    CHECK(ndef_type4_handle_apdu(&tag, cut_select, sizeof(cut_select), response,
                                 sizeof(response), &response_length) == NDEF_OK &&
          response_sw(response, response_length) == NDEF_SW_WRONG_LENGTH,
          "Lc 声明数据被截断返回 6700");

    const uint8_t ppse[] = "2PAY.SYS.DDF01";
    CHECK(select_aid(&tag, ppse, sizeof(ppse) - 1, response, sizeof(response),
                     &response_length) == NDEF_OK &&
          response_sw(response, response_length) == NDEF_SW_NOT_FOUND,
          "PPSE/未知 AID 以 6A82 拒绝");
    CHECK(select_aid(&tag, ndef_type4_aid, NDEF_TYPE4_AID_SIZE, response,
                     sizeof(response), &response_length) == NDEF_OK &&
          response_sw(response, response_length) == NDEF_SW_SUCCESS &&
          tag.application_selected, "NDEF AID 选择成功");
    CHECK(select_file(&tag, NDEF_TYPE4_CC_FILE_ID, response, sizeof(response),
                      &response_length) == NDEF_OK &&
          response_sw(response, response_length) == NDEF_SW_SUCCESS &&
          tag.selected == NDEF_TYPE4_SELECTED_CC, "CC 文件 E103 选择成功");
    CHECK(read_binary(&tag, 0, NDEF_TYPE4_CC_SIZE, response, sizeof(response),
                      &response_length) == NDEF_OK &&
          response_length == NDEF_TYPE4_CC_SIZE + 2 &&
          memcmp(response, tag.cc, NDEF_TYPE4_CC_SIZE) == 0 &&
          response_sw(response, response_length) == NDEF_SW_SUCCESS,
          "READ BINARY 返回完整 CC 与 9000");
    CHECK(tag.cc[13] == 0x00 && tag.cc[14] == 0xff,
          "CC 声明 NDEF 文件可读、不可写");

    CHECK(select_file(&tag, NDEF_TYPE4_NDEF_FILE_ID, response, sizeof(response),
                      &response_length) == NDEF_OK &&
          response_sw(response, response_length) == NDEF_SW_SUCCESS,
          "NDEF 文件 E104 选择成功");
    CHECK(read_binary(&tag, 0, 2, response, sizeof(response), &response_length) ==
          NDEF_OK && response_length == 4 && memcmp(response, file, 2) == 0,
          "READ BINARY 读取两字节 NLEN");
    CHECK(read_binary(&tag, 2, (uint8_t)message_length, response, sizeof(response),
                      &response_length) == NDEF_OK &&
          response_length == message_length + 2 &&
          memcmp(response, message, message_length) == 0,
          "READ BINARY 按偏移读取 NDEF 消息");
    CHECK(read_binary(&tag, file_length, 1, response, sizeof(response),
                      &response_length) == NDEF_OK &&
          response_sw(response, response_length) == NDEF_SW_WRONG_OFFSET,
          "READ BINARY 起点越界返回 6B00");
    CHECK(read_binary(&tag, 0, 0, response, sizeof(response), &response_length) ==
          NDEF_OK && response_sw(response, response_length) == NDEF_SW_WRONG_OFFSET,
          "Le=256 超出文件末尾不静默截断");
    CHECK(read_binary(&tag, 0, 2, response, 3, &response_length) ==
          NDEF_ERR_CAPACITY && response_length == 4,
          "APDU 响应缓冲不足返回所需容量");

    const uint8_t update[] = { 0x00, 0xd6, 0x00, 0x00, 0x01, 0x55 };
    CHECK(ndef_type4_handle_apdu(&tag, update, sizeof(update), response,
                                 sizeof(response), &response_length) == NDEF_OK &&
          response_sw(response, response_length) == NDEF_SW_INS_NOT_SUPPORTED,
          "UPDATE BINARY 不支持，保持只读");
    const uint8_t wrong_class[] = { 0x80, 0xb0, 0x00, 0x00, 0x02 };
    CHECK(ndef_type4_handle_apdu(&tag, wrong_class, sizeof(wrong_class), response,
                                 sizeof(response), &response_length) == NDEF_OK &&
          response_sw(response, response_length) == NDEF_SW_CLA_NOT_SUPPORTED,
          "未知 CLA 返回 6E00");
    CHECK(select_file(&tag, 0xe105, response, sizeof(response), &response_length) ==
          NDEF_OK && response_sw(response, response_length) == NDEF_SW_NOT_FOUND &&
          tag.selected == NDEF_TYPE4_SELECTED_NONE, "未知文件 ID 返回 6A82");
    CHECK(ndef_type4_tag_init(&tag, truncated_file, sizeof(truncated_file)) ==
          NDEF_ERR_TRUNCATED, "非法 NDEF 文件不能初始化模拟标签");
}

static void test_record_guard(void)
{
    printf("[record guard]\n");
    rg_read_guard_t g;
    rg_read_guard_init(&g, 50);
    CHECK(g.max_fails == 50 && g.fails == 0, "守卫初始化计数归零");

    CHECK(rg_read_guard_note(&g, 160) == true, "读到数据继续录音");
    CHECK(g.fails == 0, "成功读取后失败计数清零");

    /* 连续 49 次失败仍在容忍区间，第 50 次判定 stall */
    for (int i = 0; i < 49; i++) {
        CHECK(rg_read_guard_note(&g, 0) == true, "失败次数未超限继续");
    }
    CHECK(rg_read_guard_note(&g, 0) == false, "第 50 次失败判定中止分片");
    CHECK(rg_read_guard_note(&g, -1) == false, "负返回同样计为失败且保持中止");

    rg_read_guard_init(&g, 3);
    CHECK(rg_read_guard_note(&g, 0) == true, "阈值内首次失败继续");
    CHECK(rg_read_guard_note(&g, 0) == true, "阈值内第二次失败继续");
    CHECK(rg_read_guard_note(&g, 0) == false, "第三次失败中止");
    CHECK(rg_read_guard_note(&g, 160) == true, "恢复读到数据后计数复位");
    CHECK(g.fails == 0, "复位后失败计数为 0");

    CHECK(rg_record_light(true) == 1, "联网录音灯效常亮绿");
    CHECK(rg_record_light(false) == 4, "离线录音灯效呼吸攒片");

    CHECK(rg_chunk_is_empty(0) == true, "0 字节分片判为空");
    CHECK(rg_chunk_is_empty(1) == false, "1 字节分片非空");
    CHECK(rg_chunk_is_empty(32000) == false, "正常分片非空");

    /* 恢复判定谓词：阈值 15，纯比较，不携带状态编码 */
    CHECK(rg_should_recover_fault(3, false, 15) == false, "3% 未充电不恢复");
    CHECK(rg_should_recover_fault(14, false, 15) == false, "14% 未充电不恢复");
    CHECK(rg_should_recover_fault(15, false, 15) == true, "15% 含等号边界恢复");
    CHECK(rg_should_recover_fault(20, false, 15) == true, "20% 未充电也恢复");
    CHECK(rg_should_recover_fault(3, true, 15) == true, "充电中低电也恢复");
    CHECK(rg_should_recover_fault(9, false, 10) == false, "自定义阈值 10：9% 不恢复");
    CHECK(rg_should_recover_fault(10, false, 10) == true, "自定义阈值 10：10% 恢复");
}


/* ---------------- 配对与签名 ---------------- */

static void rng_zero(void *ctx, uint8_t *buf, size_t len)
{
    (void)ctx;
    memset(buf, 0, len);
}

static uint8_t g_rng_byte = 0;
static void rng_seq(void *ctx, uint8_t *buf, size_t len)
{
    (void)ctx;
    for (size_t i = 0; i < len; i++) buf[i] = g_rng_byte++;
}

static void rng_ab(void *ctx, uint8_t *buf, size_t len)
{
    (void)ctx;
    memset(buf, 0xAB, len);
}

static void test_pair_code(void)
{
    printf("[pair code]\n");
    CHECK(pair_code_ok("123456", "123456"), "码正确通过");
    CHECK(!pair_code_ok("123457", "123456"), "错一位拒绝");
    CHECK(!pair_code_ok("12345", "123456"), "长度不足拒绝");
    CHECK(!pair_code_ok("1234567", "123456"), "长度超出拒绝");
    CHECK(!pair_code_ok("", "123456"), "空串拒绝");
    CHECK(!pair_code_ok(NULL, "123456"), "NULL 输入拒绝");
    CHECK(!pair_code_ok("123456", NULL), "NULL 期望值拒绝");

    char code[PAIR_CODE_LEN + 1];
    pair_code_gen(rng_zero, NULL, code);
    CHECK(strcmp(code, "000000") == 0, "全零随机源 -> 000000");

    g_rng_byte = 250;
    pair_code_gen(rng_seq, NULL, code);
    CHECK(strlen(code) == PAIR_CODE_LEN, "生成 6 位");
    int digits = 1;
    for (int i = 0; i < PAIR_CODE_LEN; i++) {
        if (code[i] < '0' || code[i] > '9') digits = 0;
    }
    CHECK(digits, "全为十进制数字");
}

static void test_ap_pass(void)
{
    printf("[AC 热点密码]\n");
    char pass[PAIR_AP_PASS_LEN + 1];
    pair_ap_pass_gen(rng_zero, NULL, pass);
    CHECK(strlen(pass) == PAIR_AP_PASS_LEN, "长度 8");
    CHECK(strcmp(pass, "AAAAAAAA") == 0, "低 5 位全 0 -> AAAAAAAA");

    g_rng_byte = 0;
    pair_ap_pass_gen(rng_seq, NULL, pass);
    CHECK(strlen(pass) == PAIR_AP_PASS_LEN, "序列随机源仍为 8 位");
    int alpha = 1;
    for (int i = 0; i < PAIR_AP_PASS_LEN; i++) {
        if (!strchr("ABCDEFGHJKLMNPQRSTUVWXYZ23456789", pass[i])) alpha = 0;
    }
    CHECK(alpha, "字符均在去混淆字母表内");
}

static void test_token(void)
{
    printf("[token]\n");
    uint8_t raw[PAIR_TOKEN_LEN];
    char hex[PAIR_TOKEN_HEX_LEN];
    pair_token_gen(rng_ab, NULL, raw, hex);
    CHECK(strlen(hex) == 64, "hex 长度 64");
    CHECK(strcmp(hex, "abababababababababababababababab"
                      "abababababababababababababababab") == 0, "hex 内容正确");
    CHECK(raw[0] == 0xAB && raw[31] == 0xAB, "原始 32 字节已填");

    uint8_t back[PAIR_TOKEN_LEN];
    CHECK(pair_hex_decode(hex, back, sizeof(back)) == 0, "hex 可解回");
    CHECK(memcmp(back, raw, sizeof(raw)) == 0, "解码结果一致");
    CHECK(pair_hex_decode("abcd", back, sizeof(back)) != 0, "长度不符拒绝");
    CHECK(pair_hex_decode("zzabababababababababababababababab"
                          "abababababababababababababababab", back, sizeof(back)) != 0,
          "非 hex 字符拒绝");
}

static void test_sign(void)
{
    printf("[签名]\n");
    char canon[256];
    CHECK(pair_sign_canonical(canon, sizeof(canon), "POST", "/ingest",
                              "M35-AABBCC", 42, "audio") == 0, "签名串拼接成功");
    CHECK(strcmp(canon, "POST\n/ingest\nM35-AABBCC\n42\naudio") == 0,
          "签名串内容固定（换行分隔、无多余空格）");

    char small[8];
    CHECK(pair_sign_canonical(small, sizeof(small), "POST", "/ingest",
                              "M35-AABBCC", 42, "audio") != 0, "缓冲不足拒绝");
    CHECK(pair_sign_canonical(canon, sizeof(canon), "", "/ingest", "n", 1, "k") != 0,
          "空 method 拒绝");

    /* RFC 4231 TC2：key="Jefe" */
    uint8_t mac[PAIR_HMAC_LEN];
    pair_hmac_sha256((const uint8_t *)"Jefe", 4,
                     (const uint8_t *)"what do ya want for nothing?", 28, mac);
    char h[PAIR_TOKEN_HEX_LEN];
    pair_hex_encode(mac, PAIR_HMAC_LEN, h);
    CHECK(strcmp(h, "5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843") == 0,
          "HMAC-SHA256 与 RFC 4231 测试向量一致");

    /* token = 00 01 .. 1f，node=M35-AABBCC，seq=42 —— 期望值由 Python hmac 独立算出 */
    uint8_t token[PAIR_TOKEN_LEN];
    for (int i = 0; i < PAIR_TOKEN_LEN; i++) token[i] = (uint8_t)i;
    char sig[PAIR_TOKEN_HEX_LEN];
    pair_sign_hex(token, "POST", "/ingest", "M35-AABBCC", 42, "audio", sig);
    CHECK(strcmp(sig, "f03b37503cbf6319aa0d3361fe564b036051e986763ef9e92020e04cfee37e0c") == 0,
          "签名与主机侧独立实现一致");
}

static void test_auth_parse(void)
{
    printf("[Authorization 解析]\n");
    pair_auth_t a;
    const char *good = "M35 M35-AABBCC:42:"
                       "f03b37503cbf6319aa0d3361fe564b036051e986763ef9e92020e04cfee37e0c";
    CHECK(pair_auth_parse(good, &a) == 0, "合法头解析成功");
    CHECK(strcmp(a.node, "M35-AABBCC") == 0, "node 提取正确");
    CHECK(a.seq == 42, "seq 提取正确");
    CHECK(strlen(a.mac) == 64, "mac 长度 64");

    CHECK(pair_auth_parse("Basic abc", &a) != 0, "非 M35 方案拒绝");
    CHECK(pair_auth_parse("M35", &a) != 0, "缺空格拒绝");
    CHECK(pair_auth_parse("M35 :42:" "00000000000000000000000000000000"
                          "00000000000000000000000000000000", &a) != 0, "空 node 拒绝");
    CHECK(pair_auth_parse("M35 M35-AABBCC:x:"
                          "00000000000000000000000000000000"
                          "00000000000000000000000000000000", &a) != 0, "seq 非数字拒绝");
    CHECK(pair_auth_parse("M35 M35-AABBCC:4294967296:"
                          "00000000000000000000000000000000"
                          "00000000000000000000000000000000", &a) != 0, "seq 溢出拒绝");
    CHECK(pair_auth_parse("M35 M35-AAAAAAAAAAAAAAAA:1:"
                          "00000000000000000000000000000000"
                          "00000000000000000000000000000000", &a) != 0, "node 过长拒绝");
    CHECK(pair_auth_parse("M35 M35-AABBCC:1:abcd", &a) != 0, "mac 长度不符拒绝");
    CHECK(pair_auth_parse("M35 M35-AABBCC:1:"
                          "zzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzz"
                          "zzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzz", &a) != 0, "mac 非 hex 拒绝");
    CHECK(pair_auth_parse("M35 M35-AABBCC:1:2:"
                          "00000000000000000000000000000000"
                          "00000000000000000000000000000000", &a) != 0, "多余冒号拒绝");
    CHECK(pair_auth_parse(NULL, &a) != 0, "NULL 拒绝");
}

static void test_replay(void)
{
    printf("[seq 单调]\n");
    CHECK(pair_seq_accept(0, false, 0), "首包 seq=0 接受");
    CHECK(pair_seq_accept(5, true, 6), "递增接受");
    CHECK(!pair_seq_accept(5, true, 5), "重复 seq 拒绝");
    CHECK(!pair_seq_accept(5, true, 4), "回退 seq 拒绝");
    CHECK(!pair_seq_accept(0xFFFFFFFFu, true, 0), "计数器到顶后 seq=0 被拒（不是回绕放行）");
}

static void test_pair_lock(void)
{
    printf("[配对锁]\n");
    pair_lock_t l;
    pair_lock_init(&l);
    CHECK(!pair_lock_locked(&l, 1000), "初始未锁");

    for (int i = 0; i < PAIR_MAX_FAILS - 1; i++) pair_lock_fail(&l, 1000);
    CHECK(!pair_lock_locked(&l, 1000), "4 次失败仍未锁");

    pair_lock_fail(&l, 1000);
    CHECK(pair_lock_locked(&l, 1000), "第 5 次失败立刻锁定");
    CHECK(pair_lock_locked(&l, 1000 + PAIR_LOCK_MS - 1), "锁定期内仍拒绝");
    CHECK(!pair_lock_locked(&l, 1000 + PAIR_LOCK_MS), "到期自动解锁");

    pair_lock_fail(&l, 5000);
    CHECK(l.fails == 1, "锁定后计数从头开始");
    pair_lock_ok(&l);
    CHECK(l.fails == 0 && l.lock_until_ms == 0, "成功一次清零");
}

/* ---------------- 电源键时长：3 s 唤醒 / 10 s 断电 / 短按不关机 ---------------- */
static void test_power_key(void)
{
    printf("[power key]\n");
    pwr_logic_t st;

    /* 开机那一下：按键还按着，全程不动作，松手后才放行 */
    pwr_logic_init(&st, false);
    CHECK(pwr_logic_tick(&st, true, 0) == PWR_ACT_NONE, "开机按压不动作");
    CHECK(pwr_logic_tick(&st, true, 5000) == PWR_ACT_NONE, "开机按压 5 s 也不唤醒");
    CHECK(pwr_logic_tick(&st, true, 12000) == PWR_ACT_NONE, "开机按压 12 s 也不断电");
    CHECK(pwr_logic_tick(&st, false, 12200) == PWR_ACT_NONE, "开机按压松手只放行");

    /* 3 s 唤醒，松手结束 */
    CHECK(pwr_logic_tick(&st, true, 20000) == PWR_ACT_NONE, "按下沿无动作");
    CHECK(pwr_logic_tick(&st, true, 22999) == PWR_ACT_NONE, "2.999 s 还不唤醒");
    CHECK(pwr_logic_tick(&st, true, 23000) == PWR_ACT_WAKE, "整 3 s 唤醒");
    CHECK(pwr_logic_tick(&st, true, 24000) == PWR_ACT_NONE, "唤醒只报一次");
    CHECK(pwr_logic_tick(&st, false, 24100) == PWR_ACT_RELEASE, "松手结束接收");

    /* 10 s 立即断电，不等松手 */
    CHECK(pwr_logic_tick(&st, true, 30000) == PWR_ACT_NONE, "再次按下");
    CHECK(pwr_logic_tick(&st, true, 33000) == PWR_ACT_WAKE, "3 s 先唤醒");
    CHECK(pwr_logic_tick(&st, true, 39999) == PWR_ACT_NONE, "9.999 s 还没断电");
    CHECK(pwr_logic_tick(&st, true, 40000) == PWR_ACT_POWER_OFF, "整 10 s 立即断电");
    CHECK(pwr_logic_tick(&st, true, 43000) == PWR_ACT_NONE, "断电只报一次");

    /* 短按不再关机 */
    pwr_logic_init(&st, true);
    CHECK(pwr_logic_tick(&st, true, 50000) == PWR_ACT_NONE, "短按按下");
    CHECK(pwr_logic_tick(&st, false, 50600) == PWR_ACT_SHORT, "600 ms 松手只回报短按");

    /* 抖动过滤 */
    CHECK(pwr_logic_tick(&st, true, 51000) == PWR_ACT_NONE, "抖动按下");
    CHECK(pwr_logic_tick(&st, false, 51200) == PWR_ACT_NONE, "200 ms 抖动不算短按");
}

/* ---------------- 链路分档：wifi > 热点 > eSIM ---------------- */
static void test_link_policy(void)
{
    printf("[link policy]\n");
    CHECK(link_tier_available(LINK_LAN_DIRECT), "同网直连可用");
    CHECK(link_tier_available(LINK_HOTSPOT), "热点可用");
    CHECK(!link_tier_available(LINK_ESIM), "eSIM 无硬件，不可用");
    CHECK(link_choose(LINK_BIT(LINK_ESIM)) == LINK_NONE, "只有 eSIM 时选不出链路");
    CHECK(link_choose(LINK_BIT(LINK_ESIM) | LINK_BIT(LINK_HOTSPOT)) == LINK_HOTSPOT, "热点优先于 eSIM");
    CHECK(link_choose(LINK_BIT(LINK_HOTSPOT) | LINK_BIT(LINK_LAN_DIRECT)) == LINK_LAN_DIRECT,
          "wi-fi 优先于热点");
    CHECK(link_choose(LINK_BIT(LINK_LAN_RELAY) | LINK_BIT(LINK_LAN_DIRECT)) == LINK_LAN_DIRECT,
          "同网优先于跨网中继");
    CHECK(link_choose(LINK_ALL_BITS) == LINK_LAN_DIRECT, "全部在场取最优");
    CHECK(link_choose(0) == LINK_NONE, "没有链路返回 none");

    CHECK(strcmp(link_tier_name(LINK_LAN_DIRECT), "lan_direct") == 0, "档位名字");
    CHECK(strcmp(link_tier_name(LINK_ESIM), "esim") == 0, "eSIM 名字");
    CHECK(link_tier_rank(LINK_LAN_DIRECT) < link_tier_rank(LINK_HOTSPOT), "档位排序");
    CHECK(link_tier_rank(LINK_HOTSPOT) < link_tier_rank(LINK_ESIM), "热点排在 eSIM 前");

    CHECK(link_same_subnet_24("192.168.1.20", "192.168.1.10"), "同 /24");
    CHECK(!link_same_subnet_24("192.168.1.20", "192.168.2.10"), "不同 /24");
    CHECK(link_same_subnet_24("10.0.0.5", "10.0.0.200"), "10 网段同 /24");
    CHECK(!link_same_subnet_24("1.2.3.4:8421", "1.2.3.5"), "带端口不算 IP");
    CHECK(!link_same_subnet_24("300.1.1.1", "300.1.1.2"), "越界段判失败");
    CHECK(!link_same_subnet_24("", "1.2.3.4"), "空串判失败");

    CHECK(link_tier_for(false, false, true) == LINK_NONE, "未联网无档位");
    CHECK(link_tier_for(true, false, true) == LINK_LAN_DIRECT, "同网 → 直连");
    CHECK(link_tier_for(true, false, false) == LINK_LAN_RELAY, "不同网 → 中继");
    CHECK(link_tier_for(true, true, false) == LINK_HOTSPOT, "热点 → 热点档");
}

int main(void)
{
    printf("Butler M35 host tests\n");
    test_header();
    test_patch();
    test_convert();
    test_complete();
    test_ir_nec();
    test_ir_raw_limits();
    test_ir_record();
    test_ndef_text_uri();
    test_ndef_type2();
    test_ndef_type4();
    test_record_guard();
    test_pair_code();
    test_ap_pass();
    test_token();
    test_sign();
    test_auth_parse();
    test_replay();
    test_pair_lock();
    test_power_key();
    test_link_policy();

    printf("\n%s (%d 项检查，%d 个失败)\n",
           g_fail ? "FAILED" : "ALL PASSED", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
