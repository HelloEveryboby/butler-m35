// storage.h —— eMMC 挂载与分片轮转（/sdcard）
#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    uint32_t total_mb;
    uint32_t free_mb;
    uint32_t chunks;       // 待上传分片数
} storage_stat_t;

/* 挂载 4-bit eMMC；失败返回 -1（UI 会进 FAULT 状态） */
int storage_init(void);
bool storage_ready(void);

/* 申请下一个分片名给录音模块用，同时返回序号（用于上传去重） */
uint32_t storage_next_seq(void);
int storage_chunk_path(char *out, size_t len, uint32_t seq, const char *ext);

/* 空间管理：超 STORAGE_MAX_BYTES 或余量不足时删最旧的分片 */
int storage_reclaim(void);

int storage_stat(storage_stat_t *st);

/* 找出一个“已录完、未上传”的分片，按序号从小到大。找到返回 1 */
int storage_pick_pending(uint32_t *seq, char *path, size_t len);

/* 上传成功后改名 .wav -> .done（保留一份记录，方便排查） */
int storage_mark_done(uint32_t seq);
