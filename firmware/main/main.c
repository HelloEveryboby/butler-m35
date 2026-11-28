// main.c —— Butler M35 状态机：待机 / 录音 / 上传 / 播放 / 故障
#include "app_config.h"
#include "audio.h"
#include "board_pins.h"
#include "camera.h"
#include "console.h"
#include "i2c_bus.h"
#include "imu.h"
#include "ir.h"
#include "net.h"
#include "nfc.h"
#include "pcm.h"
#include "power.h"
#include "power_key.h"
#include "provision.h"
#include "storage.h"
#include "ui.h"
#include "uploader.h"
#include "wav.h"

#include <driver/gpio.h>
#include <esp_log.h>
#include <esp_system.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <nvs_flash.h>

static const char *TAG = "main";

typedef enum { ST_IDLE, ST_RECORD, ST_PLAY, ST_FAULT } app_state_t;

static volatile app_state_t s_state = ST_IDLE;
static volatile bool s_record_req = false;
static volatile bool s_play_req = false;

/* 主键短按/双击判定 */
static bool s_short_armed = false;
static uint32_t s_short_ms = 0;

/* ---------------- 录音：一个分片一个文件，30 秒一换 ---------------- */
static int record_one_chunk(uint32_t *seq_out)
{
    uint32_t seq = storage_next_seq();
    char path[300];
    storage_chunk_path(path, sizeof(path), seq, "wav");

    FILE *fp = wav_open_for_write(path, APP_CHANNELS, APP_SAMPLE_RATE, 16);
    if (!fp) {
        ESP_LOGE(TAG, "open %s failed", path);
        return -1;
    }

    static int32_t raw[APP_FRAME_SAMPLES];
    static int16_t pcm[APP_FRAME_SAMPLES];
    uint32_t written = 0;
    uint32_t target = APP_CHUNK_SAMPLES;

    while (written < target) {
        if (!s_record_req) break;                  // 按键停止
        if (power_should_stop_recording()) {
            ESP_LOGW(TAG, "battery low, stop recording");
            break;
        }

        int frames = audio_read_raw(raw, APP_FRAME_SAMPLES, 100);
        if (frames <= 0) continue;

        pcm_s32x24_to_s16(raw, pcm, (size_t)frames);
        size_t n = fwrite(pcm, sizeof(int16_t), (size_t)frames, fp);
        written += (uint32_t)frames;

        if (n != (size_t)frames) {
            ESP_LOGW(TAG, "disk write short: %u/%d", (unsigned)n, frames);
            break;
        }
    }

    /* 收尾：回填头里的长度，不做的话主机那边只能按文件长度猜 */
    long data_bytes = ftell(fp) - sizeof(wav_header_t);
    wav_patch_size(fp, (uint32_t)(data_bytes > 0 ? data_bytes : 0));
    fclose(fp);

    *seq_out = seq;
    ESP_LOGI(TAG, "chunk %05lu closed, %ld B (%.1f s)", (unsigned long)seq,
             data_bytes, (double)written / APP_SAMPLE_RATE);
    return data_bytes > 0 ? 0 : -1;
}

static void record_task(void *arg)
{
    audio_rx_enable(true);
    ui_led_pattern(1);                            // 绿灯常亮 = 正在录
    ui_bar_pattern(1);                            // 三颗白光全亮

    while (s_record_req) {
        uint32_t seq = 0;
        if (record_one_chunk(&seq) != 0) break;
        storage_reclaim();
        if (!net_connected()) {
            /* 离线时灯换成慢闪，提示“在攒着” */
            ui_led_pattern(4);
        }
    }

    audio_rx_enable(false);
    ui_led_pattern(0);
    ui_bar_pattern(2);
    s_state = ST_IDLE;
    vTaskDelete(NULL);
}

/* ---------------- 上传：一直挂着，有分片就发 ---------------- */
static void upload_task(void *arg)
{
    while (true) {
        if (net_connected() && s_state != ST_PLAY) {
            uploader_push_pending();
            /* 顺手看主机有没有话要说 */
            if (!s_play_req) {
                bool speak = false;
                if (uploader_poll_command(&speak) == 0 && speak) s_play_req = true;
            }
        }
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}

/* ---------------- 播放 ---------------- */
static void play_task(void *arg)
{
    s_state = ST_PLAY;
    ui_led_pattern(1);
    ui_bar_pattern(4);                            // 只亮中段 = 正在说话
    uploader_fetch_speech();
    ui_led_pattern(0);
    ui_bar_pattern(2);
    s_play_req = false;
    s_state = ST_IDLE;
    vTaskDelete(NULL);
}

/* ---------------- 传感器：IMU 100ms，电量 10s ---------------- */
static void sensor_task(void *arg)
{
    imu_sample_t s;
    power_info_t p;
    uint32_t tick = 0;

    while (true) {
        /* V1.3：优先等 INT1 数据就绪；没有中断线时按 100 ms 轮询 */
        int ev = imu_wait_event(IMU_POLL_MS);
        imu_read(&s);
        if (imu_shaken()) {
            ESP_LOGI(TAG, "shake: x=%d y=%d z=%d", s.x, s.y, s.z);
        }
        if (ev != 0) vTaskDelay(pdMS_TO_TICKS(IMU_POLL_MS));
        else vTaskDelay(pdMS_TO_TICKS(IMU_POLL_MS - 10));

        tick += IMU_POLL_MS;
        if (tick >= POWER_POLL_MS) {
            tick = 0;
            power_read(&p);
            if (p.soc_percent && p.soc_percent < 5 && !p.charging) {
                s_state = ST_FAULT;
                ui_led_pattern(3);
                ui_bar_pattern(0);
            }
        }
    }
}

/* ---------------- UI：按键 ---------------- */
static void ui_task(void *arg)
{
    ui_events_t ev;
    while (true) {
        ui_poll(&ev);

        if (ev.key1_short) {
            uint32_t now = (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS);
            if (s_short_armed && (now - s_short_ms) <= 600) {   // 双击 = 听主机回复
                s_short_armed = false;
                if (s_state == ST_IDLE) {
                    s_state = ST_PLAY;
                    xTaskCreate(play_task, "play", 4096, NULL, 4, NULL);
                    ESP_LOGI(TAG, "play reply");
                }
            } else {                                            // 单按 → 600ms 后执行录音切换
                s_short_armed = true;
                s_short_ms = now;
            }
        }
        if (s_short_armed) {                                    // 600ms 内没有第二击 → 认作单按
            uint32_t now = (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS);
            if (now - s_short_ms > 600) {
                s_short_armed = false;
                if (s_state == ST_RECORD || s_record_req) {
                    s_record_req = false;
                    ESP_LOGI(TAG, "record stop");
                } else if (s_state != ST_FAULT) {
                    s_record_req = true;
                    s_state = ST_RECORD;
                    xTaskCreate(record_task, "record", 4096, NULL, 5, NULL);
                    ESP_LOGI(TAG, "record start");
                }
            }
        }

        if (ev.key1_long) {                           // 长按 = 抓拍
            char path[300];
            snprintf(path, sizeof(path), "%s/photo_%lu.jpg", STORAGE_MOUNT_POINT,
                     (unsigned long)(xTaskGetTickCount() / 1000));
            if (!camera_ready() && camera_init() != 0) {
                ESP_LOGW(TAG, "camera not available");
            } else if (camera_capture_jpeg(path, sizeof(path)) == 0) {
                ESP_LOGI(TAG, "photo saved");
                ui_led_pattern(1);
                vTaskDelay(pdMS_TO_TICKS(300));
                ui_led_pattern(s_state == ST_RECORD ? 1 : 0);
            }
        }

        switch (power_key_take_event()) {
        case PWR_KEY_SHORT:                         // 点一下 = 关机（开机是同一下）
            if (s_record_req) s_record_req = false;
            ESP_LOGI(TAG, "power key: shutdown");
            power_key_power_off();
            break;
        case PWR_KEY_LONG:                          // 按住 1.5 s = 打开 AI 接收
            if (s_state == ST_IDLE) {
                s_record_req = true;
                s_state = ST_RECORD;
                xTaskCreate(record_task, "record", 4096, NULL, 5, NULL);
                ESP_LOGI(TAG, "AI receive start");
            }
            break;
        case PWR_KEY_RELEASE:                       // 松手 = 停止录音并上传
            if (s_record_req) {
                s_record_req = false;
                ESP_LOGI(TAG, "AI receive stop -> upload");
            }
            break;
        default:
            break;
        }

        vTaskDelay(pdMS_TO_TICKS(UI_TASK_PERIOD_MS));
    }
}

void app_main(void)
{
    ESP_LOGI(TAG, "Butler M35 node booting");

    power_key_init();                              // 最先：抢在松键前锁住电源

    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        nvs_flash_erase();
        nvs_flash_init();
    }

    gpio_install_isr_service(0);                   // V2：IMU INT1 使用

    if (i2c_bus_init() != 0) {
        ESP_LOGE(TAG, "I2C bus init failed");
    }

    if (ui_init() != 0) {                          // 先有灯，后面出错能看见
        ESP_LOGW(TAG, "expander missing, 无按键/灯，仅 USB 调试");
    } else {
        power_key_task_start();                     // V2：AW9523B P1_7 轮询
    }

    power_init();
    imu_init();
    if (ir_init() != 0) {
        ESP_LOGW(TAG, "IR unavailable, continuing without infrared");
    }
    if (nfc_init() != 0) {
        ESP_LOGW(TAG, "NFC unavailable, continuing without NFC");
    }

    if (storage_init() != 0) {
        s_state = ST_FAULT;
        ui_led_pattern(3);
        ui_bar_pattern(0);
    }

    if (audio_init() != 0) {
        ESP_LOGE(TAG, "audio init failed");
    }

    uploader_init();
    console_start();                               // USB：wifi/host/prov/ota/ir/nfc/info
    xTaskCreate(ui_task, "ui", 4096, NULL, 3, NULL); // 联网等待期间也响应电源键
    bool prov_mode = false;
    if (net_start() != 0) {
        ESP_LOGW(TAG, "no Wi-Fi config, starting SoftAP provisioning");
        if (provision_start() == 0) prov_mode = true;
    }

    ui_led_pattern(2);                             // 红灯慢闪 = 启动中，等 IP
    ui_bar_pattern(3);                             // 灯带流水 = 正在联网
    while (!net_connected() && !prov_mode && s_state != ST_FAULT) {
        vTaskDelay(pdMS_TO_TICKS(200));
    }
    ui_led_pattern(net_connected() ? 0 : 2);
    ui_bar_pattern(net_connected() ? 2 : 1);
    ESP_LOGI(TAG, "ip=%s prov=%d state=%d free heap=%lu", net_ip(), (int)prov_mode,
             (int)s_state, (unsigned long)esp_get_free_heap_size());

    xTaskCreate(upload_task, "upload", 6144, NULL, 4, NULL);
    xTaskCreate(sensor_task, "sensor", 3072, NULL, 2, NULL);

    ESP_LOGI(TAG, "ready: SW1(右侧) 短按=录音开关，双击=听回复，长按=抓拍；SW2(右侧)=电源键；灯带 3 灯");
}
