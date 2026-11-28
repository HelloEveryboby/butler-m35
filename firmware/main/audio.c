#include "audio.h"
#include "app_config.h"
#include "board_pins.h"
#include "pcm.h"

#include <driver/i2s_std.h>
#include <esp_log.h>

static const char *TAG = "audio";

static i2s_chan_handle_t s_tx = NULL;
static i2s_chan_handle_t s_rx = NULL;

static volatile uint8_t s_level = 0;

int audio_init(void)
{
    /* 一对通道：RX 与 TX 共享 BCLK/WS，硬件上麦克风和功放也确实并在一根线上，
     * 所以必须用一个 I2S 外设的全双工模式，不能开两个口（会抢同一组引脚）。 */
    i2s_chan_config_t chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    chan_cfg.dma_desc_num  = 6;
    chan_cfg.dma_frame_num = APP_FRAME_SAMPLES;
    chan_cfg.auto_clear    = true;          // 播放没数据时输出静音，功放不会啸叫

    ESP_ERROR_CHECK(i2s_new_channel(&chan_cfg, &s_tx, &s_rx));

    i2s_std_config_t std_cfg = {
        .clk_cfg  = I2S_STD_CLK_DEFAULT_CONFIG(APP_SAMPLE_RATE),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_32BIT,
                                                        I2S_SLOT_MODE_MONO),
        .gpio_cfg = {
            .mclk = I2S_GPIO_UNUSED,           // 板上没引 MCLK，麦克风和功放都不需要
            .bclk = PIN_I2S_BCLK,
            .ws   = PIN_I2S_WS,
            .dout = PIN_I2S_DOUT,
            .din  = PIN_I2S_DIN,
            .invert_flags = {
                .mclk_inv = false,
                .bclk_inv = false,
                .ws_inv   = false,
            },
        },
    };
    /* 单声道模式默认取左声道；麦克风 L/R 接地即左声道，正好对齐 */
    std_cfg.slot_cfg.slot_mask = I2S_STD_SLOT_LEFT;

    ESP_ERROR_CHECK(i2s_channel_init_std_mode(s_tx, &std_cfg));
    ESP_ERROR_CHECK(i2s_channel_init_std_mode(s_rx, &std_cfg));

    ESP_LOGI(TAG, "I2S full-duplex @ %d Hz, 32bit slot, mono", APP_SAMPLE_RATE);
    return 0;
}

int audio_rx_enable(bool on)
{
    if (!s_rx) return -1;
    return on ? i2s_channel_enable(s_rx) : i2s_channel_disable(s_rx);
}

int audio_tx_enable(bool on)
{
    if (!s_tx) return -1;
    return on ? i2s_channel_enable(s_tx) : i2s_channel_disable(s_tx);
}

int audio_read_raw(int32_t *buf, size_t frames, int timeout_ms)
{
    size_t want = frames * sizeof(int32_t);
    size_t got  = 0;
    esp_err_t err = i2s_channel_read(s_rx, buf, want, &got, pdMS_TO_TICKS(timeout_ms));
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "read failed: %s", esp_err_to_name(err));
        return -1;
    }

    /* 顺手算峰值，省一次遍历 */
    int32_t peak = 0;
    size_t n = got / sizeof(int32_t);
    for (size_t i = 0; i < n; i++) {
        int32_t v = buf[i] >> 16;             // 24bit -> 大致 16bit 幅度
        if (v < 0) v = -v;
        if (v > peak) peak = v;
    }
    int pct = (int)((peak * 100) / 32767);
    s_level = (uint8_t)(pct > 100 ? 100 : pct);

    return (int)n;
}

int audio_write_s16(const int16_t *buf, size_t frames)
{
    /* 功放吃 32bit 槽，直接把 16bit 左移 16 位塞进去；MAX98357A 会自动识别位宽 */
    static int32_t tmp[APP_FRAME_SAMPLES];
    size_t done = 0;

    while (done < frames) {
        size_t n = frames - done;
        if (n > APP_FRAME_SAMPLES) n = APP_FRAME_SAMPLES;
        for (size_t i = 0; i < n; i++) {
            tmp[i] = ((int32_t)buf[done + i]) << 16;
        }
        size_t written = 0;
        esp_err_t err = i2s_channel_write(s_tx, tmp, n * sizeof(int32_t),
                                         &written, pdMS_TO_TICKS(200));
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "write failed: %s", esp_err_to_name(err));
            return -1;
        }
        done += n;
    }
    return 0;
}

uint8_t audio_level(void)
{
    return s_level;
}
