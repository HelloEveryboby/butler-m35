#include "camera.h"
#include "app_config.h"
#include "board_pins.h"
#include "storage.h"
#include "ui.h"

#include <esp_camera.h>
#include <sensor.h>
#include <esp_log.h>

#include <stdio.h>
#include <string.h>

static const char *TAG = "cam";
static bool s_ready = false;
static uint32_t s_count = 0;

int camera_init(void)
{
    camera_config_t cfg = {
        .pin_pwdn     = -1,                 // 在 AW9523B P0_4 上，这里不交给驱动
        .pin_reset    = -1,                 // 在 AW9523B P0_5 上
        .pin_xclk     = PIN_CAM_XCLK,
        .pin_sccb_sda = PIN_I2C_SDA,
        .pin_sccb_scl = PIN_I2C_SCL,
        .pin_d7       = PIN_CAM_D7,
        .pin_d6       = PIN_CAM_D6,
        .pin_d5       = PIN_CAM_D5,
        .pin_d4       = PIN_CAM_D4,
        .pin_d3       = PIN_CAM_D3,
        .pin_d2       = PIN_CAM_D2,
        .pin_d1       = PIN_CAM_D1,
        .pin_d0       = PIN_CAM_D0,
        .pin_vsync    = PIN_CAM_VSYNC,
        .pin_href     = PIN_CAM_HREF,
        .pin_pclk     = PIN_CAM_PCLK,
        .xclk_freq_hz = 20000000,
        .ledc_timer   = LEDC_TIMER_0,
        .ledc_channel = LEDC_CHANNEL_0,
        .pixel_format = PIXFORMAT_JPEG,
        .frame_size   = FRAMESIZE_SVGA,     // 800×600，单张约 60 KB，够人脸
        .jpeg_quality = 12,
        .fb_count     = 2,                  // 8MB OCT PSRAM 里放两帧
        .fb_location  = CAMERA_FB_IN_PSRAM,
        .grab_mode    = CAMERA_GRAB_LATEST,
        .sccb_i2c_port = 1,                 // 0 号口被传感器/扩展器占了，另开一个
    };

    ui_camera_power(true);                  // 先上电再初始化

    esp_err_t err = esp_camera_init(&cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "camera init failed: %s", esp_err_to_name(err));
        ui_camera_power(false);
        return -1;
    }

    sensor_t *s = esp_camera_sensor_get();
    if (s) {
        s->set_brightness(s, 0);
        s->set_saturation(s, -1);           // 人像别太艳
        s->set_vflip(s, 1);                 // 按外壳装配方向，镜头朝上装
        s->set_hmirror(s, 0);
    }

    s_ready = true;
    ESP_LOGI(TAG, "OV2640 ready, SVGA JPEG q12");
    return 0;
}

bool camera_ready(void)
{
    return s_ready;
}

int camera_capture_jpeg(char *path, size_t len)
{
    if (!s_ready) return -1;

    char local[300];
    if (!path || len == 0) {
        snprintf(local, sizeof(local), "%s/photo_%05u.jpg",
                 STORAGE_MOUNT_POINT, ++s_count);
        path = local;
    }

    camera_fb_t *fb = esp_camera_fb_get();
    if (!fb) {
        ESP_LOGW(TAG, "no frame");
        return -1;
    }

    FILE *fp = fopen(path, "wb");
    if (!fp) {
        ESP_LOGE(TAG, "open %s failed", path);
        esp_camera_fb_return(fb);
        return -1;
    }
    size_t n = fb->len;
    size_t w = fwrite(fb->buf, 1, n, fp);
    fclose(fp);
    esp_camera_fb_return(fb);

    if (w != n) {
        ESP_LOGW(TAG, "short write %u/%u", (unsigned)w, (unsigned)n);
        return -1;
    }
    ESP_LOGI(TAG, "captured %s (%u B)", path, (unsigned)w);
    return 0;
}

void camera_powerdown(void)
{
    if (s_ready) {
        esp_camera_deinit();
        s_ready = false;
    }
    ui_camera_power(false);                 // PWDN 拉高，模组进 2µA 待机
    ESP_LOGI(TAG, "camera powered down");
}
