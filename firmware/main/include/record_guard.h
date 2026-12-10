// record_guard.h —— 录音分片守卫：读取失败退避、低电故障恢复判定（纯 C，可 PC 单测）
#pragma once

#include <stdbool.h>
#include <stdint.h>

/* 连续读取失败计数：达到 max_fails 次失败后判定本分片 stall，应中止 */
typedef struct {
    uint32_t fails;
    uint32_t max_fails;
} rg_read_guard_t;

void rg_read_guard_init(rg_read_guard_t *g, uint32_t max_fails);

/* 记一次 audio_read_raw 结果：frames>0 清零失败计数；
 * 返回 true 继续录音，false 表示连续失败超限，应中止本分片 */
bool rg_read_guard_note(rg_read_guard_t *g, int frames);

/* 录音灯效：联网 = 1 常亮绿，离线 = 4 呼吸攒片 */
uint8_t rg_record_light(bool connected);

/* 低电故障恢复判定（纯谓词，不关心状态编码）：充电中，或电量达到
 * recover_soc 阈值即应恢复；阈值由调用方按 app_config.h 传入，唯一来源。 */
bool rg_should_recover_fault(uint8_t soc_percent, bool charging, uint8_t recover_soc);

/* 空分片判定：data_bytes == 0 视为没有有效音频，收尾时应删除文件 */
bool rg_chunk_is_empty(uint32_t data_bytes);
