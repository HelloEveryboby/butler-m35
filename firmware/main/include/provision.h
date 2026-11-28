// provision.h —— V1.3：SoftAP 配网页面（串口配网的补充）
#pragma once

/* 启动 M35-xxxx 热点 + 192.168.4.1 配网页；保存 NVS 后自动重启。
 * 返回 0 表示热点与 HTTP 服务已起来。 */
int provision_start(void);

/* 是否处于配网模式 */
int provision_active(void);
