#include "wav.h"

#include <string.h>
#include <errno.h>
#include <unistd.h>

void wav_build_header(wav_header_t *h, uint16_t channels, uint32_t sample_rate,
                      uint16_t bits, uint32_t data_size)
{
    memset(h, 0, sizeof(*h));
    memcpy(h->riff, "RIFF", 4);
    memcpy(h->wave, "WAVE", 4);
    memcpy(h->fmt_id, "fmt ", 4);
    memcpy(h->data_id, "data", 4);
    h->fmt_size        = 16;
    h->audio_format    = 1;
    h->channels        = channels;
    h->sample_rate     = sample_rate;
    h->bits_per_sample = bits;
    h->block_align     = (uint16_t)(channels * bits / 8);
    h->byte_rate       = sample_rate * h->block_align;
    h->data_size       = data_size;
    h->riff_size       = 36 + data_size;
}

int wav_patch_size(FILE *fp, uint32_t data_size)
{
    if (!fp) return -1;

    wav_header_t h;
    if (fseek(fp, 0, SEEK_SET) != 0) return -2;
    size_t nr = fread(&h, sizeof(h), 1, fp);
    if (nr != 1) return -3;

    h.data_size = data_size;
    h.riff_size = 36 + data_size;

    if (fseek(fp, 0, SEEK_SET) != 0) return -4;
    if (fwrite(&h, sizeof(h), 1, fp) != 1) return -5;
    if (fflush(fp) != 0) return -6;
    return 0;
}

FILE *wav_open_for_write(const char *path, uint16_t channels,
                         uint32_t sample_rate, uint16_t bits)
{
    FILE *fp = fopen(path, "wb");
    if (!fp) return NULL;

    wav_header_t h;
    wav_build_header(&h, channels, sample_rate, bits, 0);
    if (fwrite(&h, sizeof(h), 1, fp) != 1) {
        fclose(fp);
        unlink(path);
        return NULL;
    }
    return fp;
}
