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
#include "record_guard.h"
#include "storage.h"
#include "ui.h"
#include "uploader.h"
#include "wav.h"

#include <driver/gpio.h>
#include <esp_log.h>
#include <esp_system.h>
#include <stdint.h>
#include <stddef.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <nvs_flash.h>
#include <unistd.h>

static const char *TAG = "main";

typedef enum { ST_IDLE, ST_RECORD, ST_PLAY, ST_FAULT } app_state_t;

static volatile app_state_t s_state = ST_IDLE;
static volatile bool s_record_req = false;
static volatile bool s_play_req = false;

/* 任务存活标记：防止重复创建录音/播放任务，也用于创建失败回滚状态 */
static volatile bool s_record_active = false;
static volatile bool s_play_active = false;
/* 录音任务代次：每起一轮 +1，收尾时只清自己这一轮的请求，不误杀下一轮 */
static volatile uint32_t s_record_gen = 0;
/* 仅“低电”进入的 FAULT 可自动恢复；存储挂载失败等故障保持 FAULT */
static volatile bool s_low_power_fault = false;

static void record_task(void *arg);
static void play_task(void *arg);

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
    rg_read_guard_t guard;
    rg_read_guard_init(&guard, APP_AUDIO_READ_MAX_FAILS);

    while (written < target) {
        if (!s_record_req) break;                  // 按键停止
        if (power_should_stop_recording()) {
            ESP_LOGW(TAG, "battery low, stop recording");
            break;
        }

        int frames = audio_read_raw(raw, APP_FRAME_SAMPLES, 100);
        if (!rg_read_guard_note(&guard, frames)) {
            ESP_LOGW(TAG, "audio read stalled %d times, abort chunk",
                     APP_AUDIO_READ_MAX_FAILS);
            break;
        }
        if (frames <= 0) {
            /* 读不到数据：退避一小段，避免忙等占满 CPU */
            vTaskDelay(pdMS_TO_TICKS(10));
            continue;
        }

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

    if (rg_chunk_is_empty((uint32_t)(data_bytes > 0 ? data_bytes : 0))) {
        /* 空分片：删掉文件，免得上传线程一直把它当成待传分片 */
        unlink(path);
        ESP_LOGW(TAG, "chunk %05lu empty, removed", (unsigned long)seq);
        *seq_out = seq;
        return -1;
    }

    *seq_out = seq;
    ESP_LOGI(TAG, "chunk %05lu closed, %ld B (%.1f s)", (unsigned long)seq,
             data_bytes, (double)written / APP_SAMPLE_RATE);
    return 0;
}

static void record_task(void *arg)
{
    uint32_t my_gen = (uint32_t)(uintptr_t)arg;
    s_record_active = true;
    audio_rx_enable(true);
    ui_led_pattern(1);                            // 绿灯常亮 = 正在录
    ui_bar_pattern(1);                            // 三颗白光全亮

    while (s_record_req) {
        uint32_t seq = 0;
        if (record_one_chunk(&seq) != 0) break;
        storage_reclaim();
        /* 离线切呼吸攒片；恢复联网后切回录音常亮，不能一直挂在离线灯效上 */
        ui_led_pattern(rg_record_light(net_connected()));
        if (net_connected()) ui_bar_pattern(1);
    }

    audio_rx_enable(false);
    ui_led_pattern(0);
    ui_bar_pattern(2);
    /* 只有仍是最新一轮时才清请求/回 IDLE；已有新一轮则留给它收尾 */
    if (s_record_gen == my_gen) {
        s_record_req = false;
        s_state = ST_IDLE;
    }
    s_record_active = false;
    vTaskDelete(NULL);
}

/* 起录音任务：重复调用时直接返回 false；创建失败回滚状态，避免状态机卡死 */
static bool spawn_record_task(void)
{
    if (s_record_active) return false;
    s_record_active = true;
    s_record_req = true;
    s_state = ST_RECORD;
    s_record_gen++;
    if (xTaskCreate(record_task, "record", 4096, (void *)(uintptr_t)s_record_gen,
                    5, NULL) != pdPASS) {
        ESP_LOGE(TAG, "record task create failed");
        s_record_active = false;
        s_record_req = false;
        s_state = ST_IDLE;
        ui_led_pattern(0);
        ui_bar_pattern(2);
        return false;
    }
    return true;
}

/* 起播放任务：同上，防止重复创建与失败后卡在 PLAY */
static bool spawn_play_task(void)
{
    if (s_play_active) return false;
    s_play_active = true;
    s_state = ST_PLAY;
    if (xTaskCreate(play_task, "play", 4096, NULL, 4, NULL) != pdPASS) {
        ESP_LOGE(TAG, "play task create failed");
        s_play_active = false;
        s_state = ST_IDLE;
        return false;
    }
    return true;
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
    s_play_active = true;
    s_state = ST_PLAY;
    ui_led_pattern(1);
    ui_bar_pattern(4);                            // 只亮中段 = 正在说话
    uploader_fetch_speech();
    ui_led_pattern(0);
    ui_bar_pattern(2);
    s_play_req = false;
    s_play_active = false;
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
        /* imu_wait_event：返回 0 = 就绪事件，1 = 超时，-1 = 中断不可用 */
        int ev = imu_wait_event(IMU_POLL_MS);
        imu_read(&s);
        if (imu_shaken()) {
            ESP_LOGI(TAG, "shake: x=%d y=%d z=%d", s.x, s.y, s.z);
        }
        /* 就绪事件：尽快再读一帧；超时/无中断：按整周期轮询兜底 */
        if (ev == 0) {
            vTaskDelay(pdMS_TO_TICKS(IMU_POLL_MS - 10));
        } else {
            vTaskDelay(pdMS_TO_TICKS(IMU_POLL_MS));
        }

        tick += IMU_POLL_MS;
        if (tick >= POWER_POLL_MS) {
            tick = 0;
            power_read(&p);

            if (s_low_power_fault &&
                rg_should_recover_fault(p.soc_percent, p.charging,
                                        APP_FAULT_RECOVER_SOC)) {
                s_low_power_fault = false;
                s_state = ST_IDLE;
                ESP_LOGI(TAG, "power restored, back to idle");
                ui_led_pattern(0);
                ui_bar_pattern(2);
            }
            if (p.soc_percent && p.soc_percent < 5 && !p.charging) {
                s_low_power_fault = true;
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
                    if (spawn_play_task()) ESP_LOGI(TAG, "play reply");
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
                    if (spawn_record_task()) ESP_LOGI(TAG, "record start");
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
        case PWR_KEY_POWER_OFF:                     // 按住 10 s = 直接断电
            if (s_record_req) s_record_req = false;
            ESP_LOGI(TAG, "power key: hold 10s -> shutdown");
            power_key_power_off();
            break;
        case PWR_KEY_SHORT:                         // 短按不再关机，只提示
            ESP_LOGI(TAG, "power key: short press ignored (3s wake / 10s off)");
            ui_bar_pattern(4);
            break;
        case PWR_KEY_WAKE:                          // 按住 3 s = 唤醒 Butler / 打开 AI 接收
            if (s_state == ST_IDLE) {
                if (spawn_record_task()) ESP_LOGI(TAG, "AI receive start");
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
    console_start();                               // USB：wifi/host/prov/ota/ir/nfc/pair/info
    provision_pair_init();                         // 首启生成 dev_secret + 配对码，串口打印
    if (xTaskCreate(ui_task, "ui", 4096, NULL, 3, NULL) != pdPASS) {
        ESP_LOGE(TAG, "ui task create failed");
    }
    bool prov_mode = false;
    if (!provision_paired()) {
        /* 没配对过：先配对，配对成功才写 ssid/pass 并重启 */
        ESP_LOGW(TAG, "未配对：进入 SoftAP 配对模式");
        if (provision_start() == 0) prov_mode = true;
    } else if (net_start() != 0) {
        ESP_LOGW(TAG, "Wi-Fi 配置缺失，回到 SoftAP 配对模式");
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

    if (xTaskCreate(upload_task, "upload", 6144, NULL, 4, NULL) != pdPASS) {
        ESP_LOGE(TAG, "upload task create failed");
    }
    if (xTaskCreate(sensor_task, "sensor", 3072, NULL, 2, NULL) != pdPASS) {
        ESP_LOGE(TAG, "sensor task create failed");
    }

    if (net_connected()) {
        static char boot[768];
        if (uploader_fetch_bootstrap(boot, sizeof(boot)) == 0) {
            ESP_LOGI(TAG, "bootstrap: %s", boot);
        }
        ESP_LOGI(TAG, "link tier=%s mask=0x%02x host=%s", net_tier_name(),
                 (unsigned)net_present_mask(), net_host_ip());
    }

    ESP_LOGI(TAG, "ready: SW1(右侧) 短按=录音开关，双击=听回复，长按=抓拍；"
                  "SW2(右侧)=电源键（3 s 唤醒 Butler / 10 s 断电 / 短按无动作）；灯带 3 灯");
}
