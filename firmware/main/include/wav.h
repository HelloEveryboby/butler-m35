// wav.h —— 最小 WAV 头读写，纯 C，不依赖 ESP-IDF，可在 PC 上单测
#pragma once

#include <stdint.h>
#include <stdint.h>
#include <stdio.h>
#include <stdbool.h>

/* 44 字节标准 RIFF/WAVE 头，PCM 16bit */
typedef struct __attribute__((packed)) {
    char     riff[4];        // "RIFF"
    uint32_t riff_size;      // 36 + data_size
    char     wave[4];        // "WAVE"
    char     fmt_id[4];      // "fmt "
    uint32_t fmt_size;       // 16
    uint16_t audio_format;   // 1 = PCM
    uint16_t channels;
    uint32_t sample_rate;
    uint32_t byte_rate;      // sample_rate * channels * bits/8
    uint16_t block_align;    // channels * bits/8
    uint16_t bits_per_sample;
    char     data_id[4];     // "data"
    uint32_t data_size;
} wav_header_t;

/* 拼一个头（data_size 可先给 0，收尾时用 wav_patch_size 回填） */
void wav_build_header(wav_header_t *h, uint16_t channels, uint32_t sample_rate,
                      uint16_t bits, uint32_t data_size);

/* 文件尾回填：data_size 与 riff_size。成功返回 0 */
int wav_patch_size(FILE *fp, uint32_t data_size);

/* 打开一个待录音的 WAV 文件：先写头（data_size=0），后续 append 采样 */
FILE *wav_open_for_write(const char *path, uint16_t channels,
                         uint32_t sample_rate, uint16_t bits);
