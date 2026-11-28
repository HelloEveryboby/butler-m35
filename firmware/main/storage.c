#include "storage.h"
#include "app_config.h"
#include "board_pins.h"

#include <esp_log.h>
#include <esp_vfs_fat.h>
#include <ff.h>
#include <driver/gpio.h>
#include <driver/sdmmc_host.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <sdmmc_cmd.h>
#include "pcm.h"

#include <dirent.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static const char *TAG = "storage";

static bool s_mounted = false;
static sdmmc_card_t *s_card = NULL;
static uint32_t s_seq = 0;

/* V1.3：eMMC RST_n 接 IO34，上电给一个低脉冲再释放，避免暖复位后卡在异常状态 */
static void emmc_reset_pulse(void)
{
    gpio_config_t io = {
        .pin_bit_mask = 1ULL << PIN_EMMC_RST,
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_config(&io);
    gpio_set_level(PIN_EMMC_RST, 0);
    vTaskDelay(pdMS_TO_TICKS(2));
    gpio_set_level(PIN_EMMC_RST, 1);
    vTaskDelay(pdMS_TO_TICKS(5));
}

int storage_init(void)
{
    emmc_reset_pulse();

    esp_vfs_fat_sdmmc_mount_config_t mount_cfg = {
        .format_if_mount_failed = true,     // 首板上电空片，格式化一次
        .max_files = 16,
        .allocation_unit_size = 16 * 1024,
    };

    sdmmc_host_t host = SDMMC_HOST_DEFAULT();
    host.slot = SDMMC_HOST_SLOT_1;          // S3 的 SDMMC 只有 slot1 可用
    host.max_freq_khz = SDMMC_FREQ_HIGHSPEED;

    sdmmc_slot_config_t slot = SDMMC_SLOT_CONFIG_DEFAULT();
    slot.width = 4;                          // eMMC 走 4-bit，CLK/CMD/D0-D3
    slot.clk = PIN_EMMC_CLK;
    slot.cmd = PIN_EMMC_CMD;
    slot.d0  = PIN_EMMC_D0;
    slot.d1  = PIN_EMMC_D1;
    slot.d2  = PIN_EMMC_D2;
    slot.d3  = PIN_EMMC_D3;
    slot.flags |= SDMMC_SLOT_FLAG_INTERNAL_PULLUP;

    esp_err_t err = esp_vfs_fat_sdmmc_mount(STORAGE_MOUNT_POINT, &host, &slot,
                                            &mount_cfg, &s_card);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "eMMC mount failed: %s", esp_err_to_name(err));
        s_mounted = false;
        return -1;
    }

    s_mounted = true;
    ESP_LOGI(TAG, "eMMC mounted: %s, %.0f MB", s_card->cid.name,
             (double)s_card->csd.capacity / 2048.0);
    return 0;
}

bool storage_ready(void)
{
    return s_mounted;
}

uint32_t storage_next_seq(void)
{
    if (s_seq == 0) {
        /* 上电第一次调用：扫一遍目录，接着最大序号继续，避免重名覆盖 */
        DIR *d = opendir(STORAGE_MOUNT_POINT);
        if (d) {
            struct dirent *e;
            while ((e = readdir(d)) != NULL) {
                uint32_t n = 0;
                if (sscanf(e->d_name, "audio_%u.", &n) == 1 && n > s_seq) s_seq = n;
            }
            closedir(d);
        }
    }
    return ++s_seq;
}

int storage_chunk_path(char *out, size_t len, uint32_t seq, const char *ext)
{
    return snprintf(out, len, "%s/audio_%05u.%s", STORAGE_MOUNT_POINT, seq, ext);
}

static uint32_t count_dir(uint32_t *total_bytes, uint32_t *pending)
{
    DIR *d = opendir(STORAGE_MOUNT_POINT);
    if (!d) return 0;

    uint32_t n = 0;
    *total_bytes = 0;
    *pending = 0;
    struct dirent *e;
    char path[300];
    while ((e = readdir(d)) != NULL) {
        if (strncmp(e->d_name, "audio_", 6) != 0) continue;
        snprintf(path, sizeof(path), "%s/%s", STORAGE_MOUNT_POINT, e->d_name);
        struct stat st;
        if (stat(path, &st) == 0) *total_bytes += (uint32_t)st.st_size;
        if (strstr(e->d_name, ".wav") != NULL) (*pending)++;
        n++;
    }
    closedir(d);
    return n;
}

int storage_stat(storage_stat_t *st)
{
    if (!st) return -1;
    uint32_t total = 0, pending = 0;
    count_dir(&total, &pending);

    FATFS *fs = NULL;
    DWORD fre_clust = 0;
    f_getfree(STORAGE_MOUNT_POINT, &fre_clust, &fs);
    if (fs) {
        uint32_t sec_per_clust = fs->csize;
        st->free_mb  = (uint32_t)((fre_clust * sec_per_clust) / 2048);   // 512B 扇区
        st->total_mb = (uint32_t)((fs->n_fatent - 2) * sec_per_clust / 2048);
    } else {
        st->free_mb = st->total_mb = 0;
    }
    st->chunks = pending;
    return 0;
}

/* 删最小序号的音频分片（连同 .done） */
static int delete_oldest(uint32_t *total_bytes)
{
    DIR *d = opendir(STORAGE_MOUNT_POINT);
    if (!d) return -1;

    uint32_t min_seq = 0xFFFFFFFF;
    struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        uint32_t n = 0;
        if (sscanf(e->d_name, "audio_%u.", &n) == 1 && n < min_seq) min_seq = n;
    }
    closedir(d);
    if (min_seq == 0xFFFFFFFF) return -1;

    char path[300];
    struct stat st;
    for (int ext = 0; ext < 2; ext++) {
        storage_chunk_path(path, sizeof(path), min_seq, ext ? "done" : "wav");
        if (stat(path, &st) == 0) {
            unlink(path);
            if (total_bytes) *total_bytes -= (uint32_t)st.st_size;
            ESP_LOGW(TAG, "reclaim: drop %s (%lu B)", path, (unsigned long)st.st_size);
        }
    }
    return 0;
}

int storage_reclaim(void)
{
    if (!s_mounted) return -1;

    uint32_t total = 0, pending = 0, cnt = 0;
    cnt = count_dir(&total, &pending);

    storage_stat_t st;
    storage_stat(&st);
    if (st.free_mb * 1024ULL * 1024ULL > STORAGE_MIN_FREE && total <= STORAGE_MAX_BYTES) {
        return 0;                            // 空间还够，不动
    }

    while (cnt > 1 && (total > STORAGE_MAX_BYTES ||
                       st.free_mb * 1024ULL * 1024ULL < STORAGE_MIN_FREE)) {
        if (delete_oldest(&total) != 0) break;
        cnt--;
        storage_stat(&st);
    }
    return 0;
}

int storage_pick_pending(uint32_t *seq, char *path, size_t len)
{
    if (!s_mounted) return 0;

    DIR *d = opendir(STORAGE_MOUNT_POINT);
    if (!d) return 0;

    uint32_t best = 0xFFFFFFFF;
    struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        uint32_t n = 0;
        if (sscanf(e->d_name, "audio_%u.wav", &n) == 1 && n < best) best = n;
    }
    closedir(d);

    if (best == 0xFFFFFFFF) return 0;

    storage_chunk_path(path, len, best, "wav");
    /* 只挑已经完整录完的（最后一片可能还在写，靠 data_size 判断不了，
     * 用“文件大小 30 秒左右”做闸门） */
    /* 只挑至少有 1 秒有效音频的（按键中断留下的半片也允许上传，
     * 30 秒完整分片用 APP_CHUNK_SECONDS 判断时会被卡住） */
    uint32_t min_bytes = (uint32_t)(APP_SAMPLE_RATE * 2);
    if (!wav_file_is_complete(path, min_bytes)) return 0;

    if (seq) *seq = best;
    return 1;
}

int storage_mark_done(uint32_t seq)
{
    char from[300], to[300];
    storage_chunk_path(from, sizeof(from), seq, "wav");
    storage_chunk_path(to, sizeof(to), seq, "done");
    return rename(from, to);
}
