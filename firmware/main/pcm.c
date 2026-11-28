#include "pcm.h"
#include "wav.h"

#include <stdio.h>
#include <stdlib.h>

void pcm_s32x24_to_s16(const int32_t *src, int16_t *dst, size_t frames)
{
    for (size_t i = 0; i < frames; i++) {
        int32_t v = src[i] >> 8;      // 丢掉低 8 位填充，得到 24bit
        v >>= 8;                      // 再降到 16bit
        if (v > 32767)  v = 32767;
        if (v < -32768) v = -32768;
        dst[i] = (int16_t)v;
    }
}

uint8_t pcm_peak_percent(const int16_t *buf, size_t frames)
{
    int32_t peak = 0;
    for (size_t i = 0; i < frames; i++) {
        int32_t v = buf[i];
        if (v < 0) v = -v;
        if (v > peak) peak = v;
    }
    return (uint8_t)((peak * 100) / 32767);
}

int wav_file_is_complete(const char *path, uint32_t min_bytes)
{
    FILE *fp = fopen(path, "rb");
    if (!fp) return 0;

    wav_header_t h;
    int ok = 0;
    if (fread(&h, sizeof(h), 1, fp) == 1) {
        if (h.data_size == 0) {                 /* data_size 还没回填，用文件长度估 */
            long end = ftell(fp);
            if (fseek(fp, 0, SEEK_END) == 0) end = ftell(fp);
            uint32_t sz = (uint32_t)(end > 44 ? end - 44 : 0);
            ok = (sz >= min_bytes && sz % 2 == 0);
        } else {
            ok = (h.data_size >= min_bytes && h.data_size % 2 == 0);
        }
    }
    fclose(fp);
    return ok;
}
