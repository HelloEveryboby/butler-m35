// pairing.h —— 配对与上传签名的纯逻辑（不依赖 ESP-IDF，可在主机上单测）
//
// 这里放的是“算得出来”的部分：配对码比较、随机码生成、签名串拼装、
// Authorization 头解析、失败计数与锁定、seq 单调判定、HMAC-SHA256。
// 真正碰 NVS / Wi-Fi / HTTP 的部分在 provision.c、uploader.c、console.c。
//
// HMAC-SHA256 用自带实现而不是 mbedtls：模块要在主机上编译单测，
// mbedtls 在这里只增加编译依赖、不增加可信度——正确性由 RFC 4231
// 官方测试向量保证（见 firmware/test/host_test.c）。
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define PAIR_CODE_LEN       6           // 6 位十进制配对码
#define PAIR_TOKEN_LEN      32          // token 原始字节数
#define PAIR_TOKEN_HEX_LEN  65          // 32 B -> 64 hex + NUL
#define PAIR_SECRET_LEN     32          // dev_secret 原始字节数
#define PAIR_AP_PASS_LEN    8           // SoftAP 随机密码长度
#define PAIR_MAX_FAILS      5           // 连续错码次数上限
#define PAIR_LOCK_MS        60000u      // 超过上限后锁定 60 秒
#define PAIR_NODE_MAX       15          // 节点名长度上限（不含 NUL）
#define PAIR_HMAC_LEN       32

/* 随机源：由调用方注入。设备用 esp_random 填，主机测试用确定性序列。 */
typedef void (*pair_rng_fn)(void *ctx, uint8_t *buf, size_t len);

/* 常量时间比较：等长与否都不提前返回，避免按耗时猜配对码。 */
bool pair_code_ok(const char *input, const char *expected);

/* 生成 6 位十进制配对码（含结尾 NUL，out 至少 7 字节）。 */
void pair_code_gen(pair_rng_fn rng, void *ctx, char out[PAIR_CODE_LEN + 1]);

/* 生成 8 位字母数字 SoftAP 密码（含 NUL，out 至少 9 字节）。
 * 去掉了 0/O/1/I 这类看错的字符。 */
void pair_ap_pass_gen(pair_rng_fn rng, void *ctx, char out[PAIR_AP_PASS_LEN + 1]);

/* 生成 32 B token；raw 可为 NULL，hex 必须至少 65 字节。 */
void pair_token_gen(pair_rng_fn rng, void *ctx,
                    uint8_t raw[PAIR_TOKEN_LEN], char hex[PAIR_TOKEN_HEX_LEN]);

/* 小写 hex 编码；out 至少 2*n+1 字节，返回写入的字符数（不含 NUL）。 */
size_t pair_hex_encode(const uint8_t *in, size_t n, char *out);

/* 解析 hex；返回 0 成功，-1 非法或长度不符。 */
int pair_hex_decode(const char *hex, uint8_t *out, size_t n);

/* 拼签名串：method\npath\nnode\nseq\nkind（最多 255 字节）。
 * 返回 0 成功，-1 参数非法或缓冲不够。 */
int pair_sign_canonical(char *out, size_t len, const char *method,
                        const char *path, const char *node, uint32_t seq,
                        const char *kind);

/* 计算 HMAC-SHA256，out 32 字节。key 为 token 原始字节。 */
void pair_hmac_sha256(const uint8_t *key, size_t key_len,
                      const uint8_t *msg, size_t msg_len,
                      uint8_t out[PAIR_HMAC_LEN]);

/* 直接产出 Authorization 头里的 mac 字段（64 hex + NUL）。 */
void pair_sign_hex(const uint8_t token[PAIR_TOKEN_LEN], const char *method,
                   const char *path, const char *node, uint32_t seq,
                   const char *kind, char out[PAIR_TOKEN_HEX_LEN]);

/* Authorization: M35 <node>:<seq>:<hmac_hex> */
typedef struct {
    char node[PAIR_NODE_MAX + 1];
    uint32_t seq;
    char mac[PAIR_TOKEN_HEX_LEN];
} pair_auth_t;

/* 严格解析；返回 0 成功，-1 格式非法。 */
int pair_auth_parse(const char *header, pair_auth_t *out);

/* seq 单调：已有 last 时要求 seq 严格更大（重放/回退都拒绝）。 */
bool pair_seq_accept(uint32_t last_seq, bool has_last, uint32_t seq);

/* 失败计数 + 锁定。计数在 RAM，重启清零——写进了 配对协议.md 的威胁模型。 */
typedef struct {
    uint8_t fails;
    uint32_t lock_until_ms;
} pair_lock_t;

void pair_lock_init(pair_lock_t *l);
bool pair_lock_locked(const pair_lock_t *l, uint32_t now_ms);
void pair_lock_fail(pair_lock_t *l, uint32_t now_ms);   /* 第 5 次失败起锁定 */
void pair_lock_ok(pair_lock_t *l);                      /* 成功一次即清零 */