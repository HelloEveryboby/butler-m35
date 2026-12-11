// pairing.c —— 见 pairing.h。全部只依赖 libc，主机与设备同源编译。
#include "pairing.h"

#include <stdio.h>
#include <string.h>

/* ---------------- SHA-256（FIPS 180-4） ---------------- */

typedef struct {
    uint32_t h[8];
    uint64_t bits;
    uint8_t buf[64];
    size_t used;
} sha256_ctx;

static const uint32_t K[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1,
    0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3,
    0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786,
    0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147,
    0x06ca6351, 0x14292967, 0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13,
    0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b,
    0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a,
    0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208,
    0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2,
};

#define ROR(x, n) (((x) >> (n)) | ((x) << (32 - (n))))

static void sha256_block(sha256_ctx *c, const uint8_t *p)
{
    uint32_t w[64];
    for (int i = 0; i < 16; i++) {
        w[i] = ((uint32_t)p[i * 4] << 24) | ((uint32_t)p[i * 4 + 1] << 16) |
               ((uint32_t)p[i * 4 + 2] << 8) | (uint32_t)p[i * 4 + 3];
    }
    for (int i = 16; i < 64; i++) {
        uint32_t s0 = ROR(w[i - 15], 7) ^ ROR(w[i - 15], 18) ^ (w[i - 15] >> 3);
        uint32_t s1 = ROR(w[i - 2], 17) ^ ROR(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }

    uint32_t a = c->h[0], b = c->h[1], cc = c->h[2], d = c->h[3];
    uint32_t e = c->h[4], f = c->h[5], g = c->h[6], h = c->h[7];
    for (int i = 0; i < 64; i++) {
        uint32_t S1 = ROR(e, 6) ^ ROR(e, 11) ^ ROR(e, 25);
        uint32_t ch = (e & f) ^ (~e & g);
        uint32_t t1 = h + S1 + ch + K[i] + w[i];
        uint32_t S0 = ROR(a, 2) ^ ROR(a, 13) ^ ROR(a, 22);
        uint32_t mj = (a & b) ^ (a & cc) ^ (b & cc);
        uint32_t t2 = S0 + mj;
        h = g; g = f; f = e; e = d + t1;
        d = cc; cc = b; b = a; a = t1 + t2;
    }
    c->h[0] += a; c->h[1] += b; c->h[2] += cc; c->h[3] += d;
    c->h[4] += e; c->h[5] += f; c->h[6] += g; c->h[7] += h;
}

static void sha256_init(sha256_ctx *c)
{
    static const uint32_t IV[8] = {
        0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
        0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19,
    };
    memcpy(c->h, IV, sizeof(IV));
    c->bits = 0;
    c->used = 0;
}

static void sha256_update(sha256_ctx *c, const void *data, size_t len)
{
    const uint8_t *p = (const uint8_t *)data;
    c->bits += (uint64_t)len * 8;
    while (len--) {
        c->buf[c->used++] = *p++;
        if (c->used == 64) {
            sha256_block(c, c->buf);
            c->used = 0;
        }
    }
}

static void sha256_final(sha256_ctx *c, uint8_t out[32])
{
    uint64_t bits = c->bits;
    uint8_t pad = 0x80;
    sha256_update(c, &pad, 1);
    uint8_t zero = 0;
    while (c->used != 56) sha256_update(c, &zero, 1);
    uint8_t len[8];
    for (int i = 0; i < 8; i++) len[i] = (uint8_t)(bits >> (56 - i * 8));
    sha256_update(c, len, 8);
    for (int i = 0; i < 8; i++) {
        out[i * 4]     = (uint8_t)(c->h[i] >> 24);
        out[i * 4 + 1] = (uint8_t)(c->h[i] >> 16);
        out[i * 4 + 2] = (uint8_t)(c->h[i] >> 8);
        out[i * 4 + 3] = (uint8_t)(c->h[i]);
    }
}

/* ---------------- HMAC-SHA256（RFC 2104） ---------------- */

void pair_hmac_sha256(const uint8_t *key, size_t key_len,
                      const uint8_t *msg, size_t msg_len,
                      uint8_t out[PAIR_HMAC_LEN])
{
    uint8_t k[64] = { 0 };
    if (key_len > 64) {
        sha256_ctx t;
        sha256_init(&t);
        sha256_update(&t, key, key_len);
        sha256_final(&t, k);
    } else {
        memcpy(k, key, key_len);
    }

    uint8_t ipad[64], opad[64];
    for (int i = 0; i < 64; i++) {
        ipad[i] = (uint8_t)(k[i] ^ 0x36);
        opad[i] = (uint8_t)(k[i] ^ 0x5c);
    }

    uint8_t inner[32];
    sha256_ctx c;
    sha256_init(&c);
    sha256_update(&c, ipad, 64);
    if (msg_len) sha256_update(&c, msg, msg_len);
    sha256_final(&c, inner);

    sha256_ctx o;
    sha256_init(&o);
    sha256_update(&o, opad, 64);
    sha256_update(&o, inner, 32);
    sha256_final(&o, out);
    memset(k, 0, sizeof(k));
}

/* ---------------- 编码工具 ---------------- */

static int hex_val(char ch)
{
    if (ch >= '0' && ch <= '9') return ch - '0';
    if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
    if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
    return -1;
}

size_t pair_hex_encode(const uint8_t *in, size_t n, char *out)
{
    static const char *D = "0123456789abcdef";
    for (size_t i = 0; i < n; i++) {
        out[i * 2] = D[in[i] >> 4];
        out[i * 2 + 1] = D[in[i] & 0x0f];
    }
    out[n * 2] = '\0';
    return n * 2;
}

int pair_hex_decode(const char *hex, uint8_t *out, size_t n)
{
    if (!hex || strlen(hex) != n * 2) return -1;
    for (size_t i = 0; i < n; i++) {
        int hi = hex_val(hex[i * 2]);
        int lo = hex_val(hex[i * 2 + 1]);
        if (hi < 0 || lo < 0) return -1;
        out[i] = (uint8_t)((hi << 4) | lo);
    }
    return 0;
}

/* ---------------- 配对码 / 随机串 ---------------- */

bool pair_code_ok(const char *input, const char *expected)
{
    if (!input || !expected) return false;
    size_t n = strlen(expected);
    if (n != PAIR_CODE_LEN || strlen(input) != n) return false;

    uint8_t diff = 0;
    for (size_t i = 0; i < n; i++) {
        /* 按位或累积，不做短路返回——比较时间与内容无关 */
        diff = (uint8_t)(diff | (uint8_t)((uint8_t)input[i] ^ (uint8_t)expected[i]));
    }
    return diff == 0;
}

static uint32_t rng_u32(pair_rng_fn rng, void *ctx)
{
    uint8_t b[4];
    rng(ctx, b, sizeof(b));
    return ((uint32_t)b[0] << 24) | ((uint32_t)b[1] << 16) |
           ((uint32_t)b[2] << 8) | (uint32_t)b[3];
}

void pair_code_gen(pair_rng_fn rng, void *ctx, char out[PAIR_CODE_LEN + 1])
{
    /* 拒绝采样去掉 250..255 的偏置，保证 0-9 等概率 */
    for (int i = 0; i < PAIR_CODE_LEN; i++) {
        uint8_t b;
        do {
            rng(ctx, &b, 1);
        } while (b >= 250);
        out[i] = (char)('0' + (b % 10));
    }
    out[PAIR_CODE_LEN] = '\0';
}

void pair_ap_pass_gen(pair_rng_fn rng, void *ctx, char out[PAIR_AP_PASS_LEN + 1])
{
    static const char ALPHABET[] = "ABCDEFGHJKLMNPQRSTUVWXYZ23456789";  /* 32 个 */
    for (int i = 0; i < PAIR_AP_PASS_LEN; i++) {
        uint32_t v = rng_u32(rng, ctx);
        out[i] = ALPHABET[v & 31];       /* 32 是 2 的幂，取低 5 位无偏 */
    }
    out[PAIR_AP_PASS_LEN] = '\0';
}

void pair_token_gen(pair_rng_fn rng, void *ctx,
                    uint8_t raw[PAIR_TOKEN_LEN], char hex[PAIR_TOKEN_HEX_LEN])
{
    uint8_t local[PAIR_TOKEN_LEN];
    uint8_t *dst = raw ? raw : local;
    rng(ctx, dst, PAIR_TOKEN_LEN);
    pair_hex_encode(dst, PAIR_TOKEN_LEN, hex);
    if (!raw) memset(local, 0, sizeof(local));
}

/* ---------------- 签名串与头解析 ---------------- */

int pair_sign_canonical(char *out, size_t len, const char *method,
                        const char *path, const char *node, uint32_t seq,
                        const char *kind)
{
    if (!out || !method || !path || !node || !kind) return -1;
    if (!method[0] || !path[0] || !node[0] || !kind[0]) return -1;
    int n = snprintf(out, len, "%s\n%s\n%s\n%lu\n%s", method, path, node,
                     (unsigned long)seq, kind);
    if (n < 0 || (size_t)n >= len) return -1;
    return 0;
}

void pair_sign_hex(const uint8_t token[PAIR_TOKEN_LEN], const char *method,
                   const char *path, const char *node, uint32_t seq,
                   const char *kind, char out[PAIR_TOKEN_HEX_LEN])
{
    char canon[256];
    uint8_t mac[PAIR_HMAC_LEN];
    out[0] = '\0';
    if (pair_sign_canonical(canon, sizeof(canon), method, path, node, seq, kind) != 0) {
        return;
    }
    pair_hmac_sha256(token, PAIR_TOKEN_LEN, (const uint8_t *)canon, strlen(canon), mac);
    pair_hex_encode(mac, PAIR_HMAC_LEN, out);
    memset(canon, 0, sizeof(canon));
}

static bool node_char_ok(char ch)
{
    return (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') ||
           (ch >= '0' && ch <= '9') || ch == '-' || ch == '_' || ch == '.';
}

int pair_auth_parse(const char *header, pair_auth_t *out)
{
    if (!header || !out) return -1;
    memset(out, 0, sizeof(*out));

    if (strncmp(header, "M35 ", 4) != 0) return -1;
    const char *p = header + 4;

    /* node */
    size_t nlen = 0;
    while (p[nlen] && p[nlen] != ':' && nlen <= PAIR_NODE_MAX) {
        if (!node_char_ok(p[nlen])) return -1;
        nlen++;
    }
    if (nlen == 0 || nlen > PAIR_NODE_MAX || p[nlen] != ':') return -1;
    memcpy(out->node, p, nlen);
    out->node[nlen] = '\0';
    p += nlen + 1;

    /* seq：1..10 位十进制，溢出即非法 */
    if (*p < '0' || *p > '9') return -1;
    uint64_t acc = 0;
    int digits = 0;
    while (*p >= '0' && *p <= '9') {
        acc = acc * 10 + (uint64_t)(*p - '0');
        if (++digits > 10 || acc > 0xffffffffULL) return -1;
        p++;
    }
    if (*p != ':') return -1;
    out->seq = (uint32_t)acc;
    p++;

    /* mac：必须 64 位小写 hex */
    size_t mlen = strlen(p);
    if (mlen != PAIR_TOKEN_HEX_LEN - 1) return -1;
    for (size_t i = 0; i < mlen; i++) {
        if (hex_val(p[i]) < 0) return -1;
    }
    memcpy(out->mac, p, mlen + 1);
    return 0;
}

bool pair_seq_accept(uint32_t last_seq, bool has_last, uint32_t seq)
{
    if (!has_last) return true;
    return seq > last_seq;
}

void pair_lock_init(pair_lock_t *l)
{
    if (!l) return;
    l->fails = 0;
    l->lock_until_ms = 0;
}

bool pair_lock_locked(const pair_lock_t *l, uint32_t now_ms)
{
    if (!l || !l->lock_until_ms) return false;
    /* 用减法比较，uint32 回绕时依然正确 */
    return (int32_t)(l->lock_until_ms - now_ms) > 0;
}

void pair_lock_fail(pair_lock_t *l, uint32_t now_ms)
{
    if (!l) return;
    if (l->fails < 255) l->fails++;
    if (l->fails >= PAIR_MAX_FAILS) {
        l->lock_until_ms = now_ms + PAIR_LOCK_MS;
        l->fails = 0;                  /* 锁定后重新计数 */
    }
}

void pair_lock_ok(pair_lock_t *l)
{
    if (!l) return;
    l->fails = 0;
    l->lock_until_ms = 0;
}