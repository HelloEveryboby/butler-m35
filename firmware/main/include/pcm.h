// pcm.h —— 采样格式转换与电平统计，纯 C，可在 PC 上编译
#pragma once

#include <stddef.h>
#include <stdint.h>

/* ICS-43434 输出 24bit 有效数据，装在 32bit 槽里（左对齐，低 8 位为 0）。
 * 转成 16bit：右移 8 位，并做饱和保护（麦克风过载时不会绕回反向尖刺）。 */
void pcm_s32x24_to_s16(const int32_t *src, int16_t *dst, size_t frames);

/* 峰值电平 0..100，用于给 LED 做“录音中”提示 */
uint8_t pcm_peak_percent(const int16_t *buf, size_t frames);

/* 判断一个 WAV 文件是否达到可上传的完整分片：
 * 数据区 >= min_bytes 且文件头合法。返回 1/0 */
int wav_file_is_complete(const char *path, uint32_t min_bytes);
