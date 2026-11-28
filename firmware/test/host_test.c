// host_test.c —— 纯逻辑单测：WAV 头、24→16bit 转换、分片完整性
#include "../main/include/wav.h"
#include "../main/include/pcm.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_fail = 0;

#define CHECK(cond, msg) do { \
    if (cond) { printf("  ok   %s\n", msg); } \
    else { printf("  FAIL %s  (%s:%d)\n", msg, __FILE__, __LINE__); g_fail++; } \
} while (0)

static void test_header(void)
{
    printf("[wav header]\n");
    wav_header_t h;
    wav_build_header(&h, 1, 16000, 16, 32000);

    CHECK(memcmp(h.riff, "RIFF", 4) == 0, "RIFF 标识");
    CHECK(memcmp(h.wave, "WAVE", 4) == 0, "WAVE 标识");
    CHECK(h.audio_format == 1, "PCM 格式号");
    CHECK(h.channels == 1, "单声道");
    CHECK(h.sample_rate == 16000, "采样率 16k");
    CHECK(h.block_align == 2, "block_align=2");
    CHECK(h.byte_rate == 32000, "byte_rate=32000");
    CHECK(h.data_size == 32000, "data_size 写入");
    CHECK(h.riff_size == 36 + 32000, "riff_size = 36 + data");
    CHECK(sizeof(wav_header_t) == 44, "头长度 44 字节");
}

static void test_patch(void)
{
    printf("[wav patch size]\n");
    const char *path = "/tmp/m35_test.wav";
    FILE *fp = fopen(path, "wb");
    wav_header_t h;
    wav_build_header(&h, 1, 16000, 16, 0);
    fwrite(&h, sizeof(h), 1, fp);

    int16_t pcm[1600];
    memset(pcm, 0x11, sizeof(pcm));
    fwrite(pcm, sizeof(int16_t), 1600, fp);
    fclose(fp);

    fp = fopen(path, "r+b");
    int rc = wav_patch_size(fp, 3200);
    fclose(fp);
    CHECK(rc == 0, "回填返回 0");

    fp = fopen(path, "rb");
    wav_header_t r;
    size_t nr = fread(&r, sizeof(r), 1, fp);
    fclose(fp);
    CHECK(nr == 1, "回读头成功");
    CHECK(r.data_size == 3200, "data_size 回填正确");
    CHECK(r.riff_size == 36 + 3200, "riff_size 随之更新");
    remove(path);
}

static void test_convert(void)
{
    printf("[24 -> 16 bit]\n");
    int32_t in[6] = {
        0x7FFFFF00,      // 满幅正
        0x7FFFFF80,      // 超幅正，应饱和到 32767
        0x80000000,      // 满幅负
        0x00000000,      // 零
        0x00010000,      // 极小正
        0xFFFF0000,      // 极小负
    };
    int16_t out[6];
    pcm_s32x24_to_s16(in, out, 6);
    CHECK(out[0] == 32767, "满幅正 → 32767");
    CHECK(out[1] == 32767, "超幅正被截到 32767");
    CHECK(out[2] == -32768, "满幅负 → -32768");
    CHECK(out[3] == 0, "零保持零");
    CHECK(out[4] == 1, "1 LSB 不失真");
    CHECK(out[5] == -1, "负 1 LSB 不失真");

    int16_t sig[4] = { 100, -32768, 20000, 0 };
    CHECK(pcm_peak_percent(sig, 4) == 100, "峰值取绝对值");
    int16_t quiet[4] = { 0, 0, 0, 0 };
    CHECK(pcm_peak_percent(quiet, 4) == 0, "静音峰值为 0");
}

static void test_complete(void)
{
    printf("[chunk completeness]\n");
    const char *path = "/tmp/m35_c1.wav";
    FILE *fp = wav_open_for_write(path, 1, 16000, 16);
    CHECK(fp != NULL, "新建 WAV 文件");

    int16_t buf[8000];
    memset(buf, 0, sizeof(buf));
    fwrite(buf, 2, 8000, fp);         // 16000 字节 = 0.5 秒
    fclose(fp);

    CHECK(wav_file_is_complete(path, 32000) == 0, "0.5 秒不算完整分片");
    CHECK(wav_file_is_complete(path, 16000) == 1, "1 秒算完整分片");

    /* 追加到 2 秒 */
    fp = fopen(path, "ab");
    fwrite(buf, 2, 16000, fp);
    fclose(fp);
    CHECK(wav_file_is_complete(path, 32000) == 1, "2 秒算完整分片");

    remove(path);
}

int main(void)
{
    printf("Butler M35 host tests\n");
    test_header();
    test_patch();
    test_convert();
    test_complete();

    printf("\n%s (%d 个失败)\n", g_fail ? "FAILED" : "ALL PASSED", g_fail);
    return g_fail ? 1 : 0;
}
