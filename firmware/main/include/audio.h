// audio.h —— 一路 I2S 全双工：麦克风录音 + 功放播放
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* 初始化 I2S0 通道对（TX 给 MAX98357A，RX 给 ICS-43434），同一条 BCLK/WS */
int audio_init(void);

/* 阻塞读一段 24bit 采样（32bit 槽），len = frames*4 字节 */
int audio_read_raw(int32_t *buf, size_t frames, int timeout_ms);

/* 送一段 16bit PCM 给功放，内部做 16→32 位槽扩展，阻塞写完 */
int audio_write_s16(const int16_t *buf, size_t frames);

/* 录/放显式开关；不录时释放 DMA，省 20 mA */
int audio_rx_enable(bool on);
int audio_tx_enable(bool on);

/* 当前录音峰值 0..100（UI 用来点灯） */
uint8_t audio_level(void);
