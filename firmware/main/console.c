#include "console.h"
#include "app_config.h"
#include "ir.h"
#include "net.h"
#include "nfc.h"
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

    char token_hex[65] = "";
    if (provision_token_hex(token_hex) == 0) {
        /* 只露前 8 位，够对上主机记录，泄露也推不出 token */
        char prefix[9] = { 0 };
        memcpy(prefix, token_hex, 8);
        printf("配对状态: 已配对  token=%s…\n", prefix);
        memset(token_hex, 0, sizeof(token_hex));
    } else {
        printf("配对状态: 未配对\n");
        printf("配对码: %s\n", provision_pair_code()[0] ? provision_pair_code()
                                                      : "(尚未生成，重启后生成)");
    }
    if (provision_active() && provision_ap_pass()[0]) {
        printf("配网热点密码: %s\n", provision_ap_pass());
    }
    return 0;
}

/* pair code / pair reset —— 配对码与重配都只走物理串口 */
static int cmd_pair(int argc, char **argv)
{
    if (argc == 2 && strcmp(argv[1], "code") == 0) {
        const char *code = provision_pair_code();
        printf("配对码: %s\n", code[0] ? code : "(尚未生成，重启后生成)");
        if (provision_active() && provision_ap_pass()[0]) {
            printf("热点密码: %s\n", provision_ap_pass());
            printf("配对地址: http://192.168.4.1/pair\n");
        } else {
            printf("当前没开热点：输入 prov 开启，或 `pair reset` 后重启
");
        }
        return 0;
    }
    if (argc == 2 && strcmp(argv[1], "reset") == 0) {
        if (provision_pair_reset() != 0) {
            printf("清除 token 失败\n");
            return 1;
        }
        printf("token 已清除，重启后进入待配网（reboot）\n");
        return 0;
    }
    printf("用法: pair code | pair reset\n");
    return 1;
}

/* 链路：link 查看档位 / link hotspot 0|1 标记当前是否连的是手机热点 */
static int cmd_link(int argc, char **argv)
{
    if (argc == 3 && strcmp(argv[1], "hotspot") == 0) {
        bool on = (strcmp(argv[2], "1") == 0) || (strcmp(argv[2], "on") == 0);
        net_set_hotspot(on);
        printf("hotspot=%d，档位=%s\n", (int)on, net_tier_name());
        return 0;
    }
    printf("档位   : %s\n", net_tier_name());
    printf("设备 IP: %s\n", net_ip());
    printf("主机 IP: %s\n", net_host_ip());
    printf("优先级 : lan_direct > lan_relay > hotspot > esim\n");
    printf("esim   : %s\n", link_tier_available(LINK_ESIM) ? "可用" : "不可用（V2 无 modem）");
    printf("用法   : link hotspot 0|1  标记当前是否连手机热点\n");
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
    printf("热点 M35-xxxx 已开启，一次性密码 %s\n配对码 %s，浏览器打开 http://192.168.4.1/\n",
           provision_ap_pass(), provision_pair_code());
    return 0;
}

static int cmd_ir(int argc, char **argv)
{
    if (argc == 2 && strcmp(argv[1], "list") == 0) return ir_list();
    if (argc == 3 && strcmp(argv[1], "learn") == 0) {
        return ir_learn(argv[2]) == 0 ? 0 : 1;
    }
    if (argc == 3 && strcmp(argv[1], "send") == 0) {
        if (ir_send(argv[2]) == 0) return 0;
        printf("用法: ir learn/send/delete <名称>，名称限 15 位字母数字/_/-\n");
        return 1;
    }
    if (argc == 3 && strcmp(argv[1], "delete") == 0) {
        if (ir_delete(argv[2]) == 0) {
            printf("已删除: %s\n", argv[2]);
            return 0;
        }
        printf("删除失败或记录不存在: %s\n", argv[2]);
        return 1;
    }
    printf("用法: ir learn <名称> | ir send <名称> | ir list | ir delete <名称>\n");
    return 1;
}

static int cmd_nfc(int argc, char **argv)
{
    if (argc == 2 && strcmp(argv[1], "read") == 0) return nfc_read() == 0 ? 0 : 1;
    if (argc == 2 && strcmp(argv[1], "prov") == 0) {
        if (nfc_provision() == 0) return 0;
        printf("NFC 忙、PN532 不可用或配网启动失败\n");
        return 1;
    }
    if (argc == 2 && strcmp(argv[1], "stop") == 0) {
        nfc_stop();
        printf("NFC 操作已停止\n");
        return 0;
    }
    if (argc >= 4 && strcmp(argv[1], "write") == 0 &&
        (strcmp(argv[2], "text") == 0 || strcmp(argv[2], "uri") == 0)) {
        char value[224];
        size_t used = 0;
        value[0] = '\0';
        for (int i = 3; i < argc; i++) {
            size_t len = strlen(argv[i]);
            if (used + len + (i > 3 ? 1u : 0u) >= sizeof(value)) {
                printf("NDEF 内容过长\n");
                return 1;
            }
            if (i > 3) value[used++] = ' ';
            memcpy(value + used, argv[i], len);
            used += len;
            value[used] = '\0';
        }
        return nfc_write(argv[2], value) == 0 ? 0 : 1;
    }
    printf("用法: nfc read | nfc write text <内容> | nfc write uri <URI> | nfc prov | nfc stop\n");
    return 1;
}

int console_start(void)
{
    /* 用 USB Serial/JTAG 而不是 UART0：板上 USB-C 直连，插上就能用 */
    usb_serial_jtag_driver_config_t cfg = USB_SERIAL_JTAG_DRIVER_CONFIG_DEFAULT();
    usb_serial_jtag_driver_install(&cfg);
    esp_vfs_usb_serial_jtag_use_driver();

    esp_console_repl_t *repl = NULL;
    esp_console_repl_config_t repl_cfg = ESP_CONSOLE_REPL_CONFIG_DEFAULT();
    repl_cfg.max_cmdline_length = 256;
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
    const esp_console_cmd_t link_cmd = { .command = "link", .help = "链路档位 / link hotspot 0|1",
                                         .func = &cmd_link };
    const esp_console_cmd_t ota_cmd = { .command = "ota", .help = "HTTP(S) OTA 升级",
                                        .func = &cmd_ota };
    const esp_console_cmd_t prov_cmd = { .command = "prov", .help = "开启 SoftAP 配网",
                                         .func = &cmd_prov };
    const esp_console_cmd_t ir_cmd = { .command = "ir", .help = "红外 learn/send/list/delete",
                                       .func = &cmd_ir };
    const esp_console_cmd_t nfc_cmd = { .command = "nfc", .help = "NFC read/write/prov/stop",
                                        .func = &cmd_nfc };
    const esp_console_cmd_t pair_cmd = { .command = "pair", .help = "pair code / pair reset",
                                         .func = &cmd_pair };
    esp_console_cmd_register(&wifi_cmd);
    esp_console_cmd_register(&host_cmd);
    esp_console_cmd_register(&name_cmd);
    esp_console_cmd_register(&info_cmd);
    esp_console_cmd_register(&link_cmd);
    esp_console_cmd_register(&ota_cmd);
    esp_console_cmd_register(&prov_cmd);
    esp_console_cmd_register(&ir_cmd);
    esp_console_cmd_register(&nfc_cmd);
    esp_console_cmd_register(&pair_cmd);

    ESP_ERROR_CHECK(esp_console_start_repl(repl));
    ESP_LOGI(TAG, "console on USB Serial/JTAG");
    return 0;
}
