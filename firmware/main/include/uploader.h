// uploader.h —— 分片上传 + 语音回放拉取
#pragma once

#include <stdbool.h>
#include <stdint.h>

int uploader_init(void);          /* 从 NVS 取主机地址，建好后台上传任务 */
bool uploader_online(void);       /* 主机最近一次请求成功 */

/* 后台任务：扫 /sdcard，把完整分片 POST 上去。由 uploader 任务自己调，
 * 外部只需要保证 Wi-Fi 已连。 */
int uploader_push_pending(void);

/* 回放：从主机 GET 一段 WAV，边下边喂给功放。返回 0 成功 */
int uploader_fetch_speech(void);

/* 开机握手：GET /bootstrap 拿主机下发的会话摘要（JSON 文本）。
 * 目的：设备端不必反复探测就能知道"主机在不在、这一轮从哪继续"。
 * 返回 0 成功，buf 里是 "\\0" 结尾的文本。 */
int uploader_fetch_bootstrap(char *buf, size_t len);

/* 轮询 /command，需要说话时再去 /speak 拉流 */
int uploader_poll_command(bool *speak);
int uploader_playback_if_requested(void);
