idf_component_register(
    SRCS "main.c"
         "audio.c"
         "camera.c"
         "console.c"
         "i2c_bus.c"
         "imu.c"
         "ir.c"
         "ir_protocol.c"
         "net.c"
         "nfc.c"
         "ndef.c"
         "ota.c"
         "pairing.c"
         "pcm.c"
         "record_guard.c"
         "power.c"
         "power_key.c"
         "power_key_logic.c"
         "link_policy.c"
         "pn532.c"
         "provision.c"
         "storage.c"
         "ui.c"
         "uploader.c"
         "wav.c"
    INCLUDE_DIRS "include"
    REQUIRES driver esp_wifi esp_http_client esp_netif nvs_flash fatfs sdmmc console
             usb_serial_jtag esp_https_ota app_update esp_http_server
)

# 摄像头驱动走组件管理器（espressif/esp32-camera），见 idf_component.yml
