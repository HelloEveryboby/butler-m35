#include "console.h"
#include "app_config.h"
#include "ota.h"
#include "provision.h"

#include <esp_console.h>
#include <esp_log.h>
#include <driver/usb_serial_jtag.h>
#include <driver/usb_serial_jtag_vfs.h>
#include <nvs.h>

#include <stdio.h>
#include <string.h>

static const char *TAG = "console";

/* 用法：wifi mySSID myPass   /  host 192.168.1.10:8421  /  info  /  reboot */
static int cmd_wifi(int argc, char **argv)
{
    if (argc < 3) {
        printf("用法: wifi <ssid> <password>\n");
        return 1;
    }

    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) != ESP_OK) return 1;
    nvs_set_str(h, NVS_KEY_SSID, argv[1]);
    nvs_set_str(h, NVS_KEY_PASS, argv[2]);
    nvs_commit(h);
    nvs_close(h);

    printf("已保存 ssid=%s，重启生效: reboot\n", argv[1]);
    return 0;
}

static int cmd_host(int argc, char **argv)
{
    if (argc < 2) {
        printf("用法: host <ip:port> 例如 host 192.168.1.10:8421\n");
        return 1;
    }
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) != ESP_OK) return 1;
    nvs_set_str(h, NVS_KEY_HOST, argv[1]);
    nvs_commit(h);
    nvs_close(h);
    printf("主机地址已保存: %s\n", argv[1]);
    return 0;
}

static int cmd_name(int argc, char **argv)
{
    if (argc < 2) {
        printf("用法: name <设备名>   例如 name 小豆\n");
        return 1;
    }
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) != ESP_OK) return 1;
    nvs_set_str(h, NVS_KEY_NAME, argv[1]);
    nvs_commit(h);
    nvs_close(h);
    printf("设备名已保存: %s\n", argv[1]);
    return 0;
}

static int cmd_info(int argc, char **argv)
{
    (void)argc; (void)argv;
    char ssid[33] = { 0 }, host[64] = { 0 }, name[48] = { 0 };
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) == ESP_OK) {
        size_t l = sizeof(ssid); nvs_get_str(h, NVS_KEY_SSID, ssid, &l);
        l = sizeof(host);        nvs_get_str(h, NVS_KEY_HOST, host, &l);
        l = sizeof(name);        nvs_get_str(h, NVS_KEY_NAME, name, &l);
        nvs_close(h);
    }
    printf("name=%s ssid=%s host=%s\n", name[0] ? name : "(未命名)", ssid[0] ? ssid : "(未配置)",
           host[0] ? host : "(未配置)");
    return 0;
}

static int cmd_ota(int argc, char **argv)
{
    if (argc < 2) {
        printf("用法: ota <url>   例如 ota http://192.168.1.10:8421/m35.bin\n");
        return 1;
    }
    if (ota_start(argv[1]) != 0) {
        printf("OTA 启动失败（是否已在升级？）\n");
        return 1;
    }
    printf("OTA 已开始，成功后自动重启\n");
    return 0;
}

static int cmd_prov(int argc, char **argv)
{
    (void)argc; (void)argv;
    if (provision_start() != 0) {
        printf("配网热点启动失败\n");
        return 1;
    }
    printf("热点 M35-xxxx 已开启，密码 %s，浏览器打开 http://192.168.4.1/\n", "butler1234");
    return 0;
}

int console_start(void)
{
    /* 用 USB Serial/JTAG 而不是 UART0：板上 USB-C 直连，插上就能用 */
    usb_serial_jtag_driver_config_t cfg = USB_SERIAL_JTAG_DRIVER_CONFIG_DEFAULT();
    usb_serial_jtag_driver_install(&cfg);
    esp_vfs_usb_serial_jtag_use_driver();

    esp_console_repl_t *repl = NULL;
    esp_console_repl_config_t repl_cfg = ESP_CONSOLE_REPL_CONFIG_DEFAULT();
    repl_cfg.max_cmdline_length = 64;
    repl_cfg.prompt = "m35>";

    esp_console_dev_usb_serial_jtag_config_t hw_cfg =
        ESP_CONSOLE_DEV_USB_SERIAL_JTAG_CONFIG_DEFAULT();

    ESP_ERROR_CHECK(esp_console_new_repl_usb_serial_jtag(&hw_cfg, &repl_cfg, &repl));

    esp_console_register_help_command();
    const esp_console_cmd_t wifi_cmd = { .command = "wifi", .help = "设置 Wi-Fi",
                                         .func = &cmd_wifi };
    const esp_console_cmd_t host_cmd = { .command = "host", .help = "设置主机地址",
                                         .func = &cmd_host };
    const esp_console_cmd_t name_cmd = { .command = "name", .help = "给设备命名",
                                         .func = &cmd_name };
    const esp_console_cmd_t info_cmd = { .command = "info", .help = "查看配置",
                                         .func = &cmd_info };
    const esp_console_cmd_t ota_cmd = { .command = "ota", .help = "HTTP(S) OTA 升级",
                                        .func = &cmd_ota };
    const esp_console_cmd_t prov_cmd = { .command = "prov", .help = "开启 SoftAP 配网",
                                         .func = &cmd_prov };
    esp_console_cmd_register(&wifi_cmd);
    esp_console_cmd_register(&host_cmd);
    esp_console_cmd_register(&name_cmd);
    esp_console_cmd_register(&info_cmd);
    esp_console_cmd_register(&ota_cmd);
    esp_console_cmd_register(&prov_cmd);

    ESP_ERROR_CHECK(esp_console_start_repl(repl));
    ESP_LOGI(TAG, "console on USB Serial/JTAG");
    return 0;
}
