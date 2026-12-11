// provision.h —— SoftAP 配对：一次性热点密码 + 6 位配对码换 token
#pragma once

#include <stdbool.h>
#include <stdint.h>

/* 首次启动确保 NVS 里有 dev_secret / pair_code，并把配对码打到串口。
 * 已有则只打印配对码。返回 0 成功。 */
int provision_pair_init(void);

/* 起 M35-xxxx 热点（8 位随机密码，串口打印）+ 192.168.4.1 配对页。
 * 返回 0 表示热点与 HTTP 服务已起来。 */
int provision_start(void);

/* 是否处于配网模式（热点在跑） */
int provision_active(void);

/* 当前热点的随机密码；没起过热点返回空串。 */
const char *provision_ap_pass(void);

/* 已配对（NVS 有 token）返回 true。 */
bool provision_paired(void);

/* 取 token 原始字节；未配对返回 -1。 */
int provision_token(uint8_t out[32]);

/* 取 token 的 hex 形式（65 字节）；未配对返回 -1。 */
int provision_token_hex(char out[65]);

/* 取 6 位配对码字符串；没生成过返回空串。 */
const char *provision_pair_code(void);

/* 串口 `pair reset`：清 token，回到待配网（不动 ssid/pass/host）。 */
int provision_pair_reset(void);