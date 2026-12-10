# Butler M35 固件（ESP-IDF / C）

## 这是什么

35×35 mm 穿戴节点的板载固件。板子只做采集与回传：麦克风录音、摄像头抓拍、IMU 记姿态，数据经 Wi-Fi 送到跑 Butler 的主机；主机处理完的语音再推回板子，由功放放出来。

硬件口径来自同目录的 `引脚映射表.csv` / `网表.csv`，引脚定义写死在 `main/include/board_pins.h`，改板先改这个头文件。

## 目录

```
firmware/
├── CMakeLists.txt              ESP-IDF 工程入口
├── sdkconfig.defaults          ESP32-S3-WROOM-1-N16R8：16MB Flash + 8MB OCT PSRAM
├── partitions.csv              16MB flash 分区（A/B OTA + 128KiB ctrl 存红外记录）
├── main/
│   ├── CMakeLists.txt
│   ├── include/
│   │   ├── board_pins.h        所有引脚，与原理图一一对应
│   │   ├── app_config.h        采样率、分片时长、上传参数
│   │   ├── wav.h               便携 WAV 头（可在 PC 上单测）
│   │   ├── pcm.h               24→16bit 转换、峰值统计（可单测）
│   │   ├── audio.h             I2S 全双工：麦克风采集 + 功放播放
│   │   ├── storage.h           eMMC 挂载、分片轮转、容量回收
│   │   ├── uploader.h          HTTP 分片上传 + 重试 + 回放拉取
│   │   ├── i2c_bus.h           板内唯一 I²C 总线（含 PN532 长事务）
│   │   ├── ir.h ir_protocol.h  红外 RMT 收发 + NEC/raw 编解码（纯逻辑可单测）
│   │   ├── pn532.h ndef.h nfc.h  NFC 控制器 + NDEF 读写 + 只读标签模拟
│   │   ├── power.h             MAX17048 电量计 + BQ25100 充电状态
│   │   ├── imu.h               LIS2DW12 中断/轮询
│   │   └── camera.h            OV2640 DVP 抓拍
│   ├── main.c                  状态机：待机 / 录音 / 上传 / 播放
│   ├── wav.c  pcm.c  ir_protocol.c  ndef.c   纯逻辑，PC 可编译单测
│   ├── audio.c storage.c uploader.c ui.c power.c imu.c camera.c
│   ├── net.c i2c_bus.c console.c ota.c provision.c
│   ├── ir.c pn532.c nfc.c power_key.c
└── test/
    ├── host_test.c             纯逻辑单测（gcc 直接编译）
    └── Makefile
```

## 引脚（与 PCB 网表一致）

V2 主控换为 **ESP32-S3-WROOM-1-N16R8** 模组（16 MB Flash + 8 MB Octal PSRAM 内置），删除了外置 Flash、主晶振和分立天线。Octal PSRAM 占用 IO33–IO37，因此 V2 把原 V1.3 接到这些脚的信号全部改走 AW9523B IO 扩展器（P1 口），原 UART 调试口（IO43/IO44）改作红外 RMT，控制台统一走 USB Serial/JTAG。

**直接 MCU 引脚：**

| 功能 | 引脚 | 说明 |
| --- | --- | --- |
| I²C SDA / SCL | IO8 / IO9 | AW9523B、MAX17048、OV2640 SCCB、PN532 共用（PN532 7-bit 地址 0x24） |
| I²S BCLK / WS | IO16 / IO17 | 麦克风与功放共用一路时钟（全双工） |
| I²S DIN / DOUT | IO5 / IO18 | ICS-43434 进、MAX98357A 出 |
| 摄像头 D0–D7 | IO38,39,40,41,42,47,48,21 | DVP 8 bit |
| 摄像头 PCLK / VSYNC / HREF / XCLK | IO11 / IO7 / IO6 / IO10 | XCLK 由 LEDC 给 20 MHz |
| eMMC CLK / CMD / D0–D3 | IO14 / IO15 / IO2 / IO4 / IO12 / IO13 | SDMMC 4-bit |
| IMU INT1 | IO1 | LIS2DW12 数据就绪/唤醒中断 |
| PWR_HOLD | IO3 | P-MOS 自锁，低 = 保持供电 |
| IR TX / RX | IO43 / IO44 | RMT 38 kHz 载波发射 / 解调接收（原 UART 已删） |
| USB D− / D+ | IO19 / IO20 | 原生 USB，烧录 + 控制台 + 供电 |
| BOOT | IO0 | 下载模式（TP5 测试点） |

**走 AW9523B（I²C 0x58）扩展口，不占 MCU GPIO：**

| 功能 | 引脚 | 说明 |
| --- | --- | --- |
| KEY1 / KEY2 | P0_0 / P0_1 | 主键 / 电源键（60 ms 消抖） |
| LED_R / LED_G | P0_2 / P0_3 | 双色状态灯 |
| CAM_PWDN / CAM_RST | P0_4 / P0_5 | 摄像头上下电 |
| CHG_STAT / FUEL_ALRT | P0_6 / P0_7 | BQ25100 充电状态、MAX17048 电量报警 |
| LED_W1 / W2 / W3 | P1_0 / P1_1 / P1_2 | 三颗白光 0402 灯带 |
| EMMC_RST | P1_3 | eMMC 复位，上电低脉冲 2 ms（外加上拉） |
| IMU_INT2 | P1_4 | IMU 第二中断（敲击/自由落体），输入 |
| NFC_RST | P1_5 | PN532 复位，输出低脉冲后释放 |
| NFC_IRQ | P1_6 | PN532 IRQ，输入，5–10 ms 轮询（仅 NFC 操作期间） |
| PWR_KEY | P1_7 | 电源键检测，输入，外部上拉（按下 = 低） |

`EMMC_DS` 仍单端（4-bit 模式不用）。V2 删除了 AW9523B INTN 到 MCU 的直连，IO 扩展统一 20 ms 轮询；IMU 保留 INT1 中断 + 轮询兜底。

## 编译

```bash
# 需要 ESP-IDF v5.1 及以上
. $IDF_PATH/export.sh
cd firmware
idf.py set-target esp32s3
idf.py menuconfig      # Butler 节点 → Wi-Fi SSID / 密码 / 主机地址
idf.py build
idf.py -p /dev/ttyACM0 flash monitor   # USB 原生口即可烧录
```

第一次烧完是“没配网”状态：红灯慢闪，灯带流水。两种配网方式：

1. **SoftAP 网页（V1.3 新增）**：板子自动开热点 `M35-xxxx`（密码 `butler1234`），手机/电脑连上后打开 `http://192.168.4.1/`，填 SSID / 密码 / 主机地址，保存后自动重启。
2. **USB 串口**：插 USB 打开串口（115200，USB Serial/JTAG），直接敲命令，写进 NVS，不用重烧：

```
m35> wifi MyHomeWiFi mypassword
m35> host 192.168.1.10:8421
m35> prov                       # 手动再开一次 SoftAP 配网
m35> ota http://192.168.1.10:8421/m35.bin   # A/B 分区 OTA
m35> ir learn tv_power          # 学习红外（2s / 1024 symbol 上限），存 ctrl 分区
m35> ir send tv_power          # 重发；ir list / ir delete <name>
m35> nfc read                   # 读 NTAG/Type4A 的 UID 与 NDEF
m35> nfc write text 你好        # 写文本 NDEF；nfc write uri https://...
m35> nfc prov                   # 碰一碰配网：模拟只读 URI 标签 120s
m35> nfc stop                   # 关闭卡模拟
m35> info
m35> reboot
```

## OTA（A/B 双分区）

`partitions.csv` 里是 `ota_0` / `ota_1` 两个 1.75 MB app 分区 + `otadata`，另加独立 128 KiB `ctrl`（nvs）分区存放红外学习记录（最多 32 条，带格式版本与 CRC32）和 `coredump`。`ota.c` 用 `esp_https_ota` 下载并校验镜像，成功后自动重启到新分区；失败保持原分区，串口打印错误。升级期间灯带全亮、绿灯常亮，**不要断电**。`sdkconfig.defaults` 打开了 `CONFIG_ESP_HTTPS_OTA_ALLOW_HTTP`，局域网可直接用 HTTP，公网建议换成 HTTPS。

> **V2 分区表变了**（新增 ctrl / coredump，地址重排），从 V1.3 升级必须 USB 整片烧录，不能直接 OTA；烧录前先 `idf.py size` 确认 app < 1.75 MB。

## 纯逻辑单测（不需要 ESP-IDF）

```bash
cd firmware/test && make && ./host_test
```

覆盖：WAV 头生成与回填、24→16 bit 转换的符号与饱和、分片命名与容量回收判定，以及 V2 新增的 NEC/raw 红外编解码（时长/数量上限、CRC32）和 NDEF TLV / Type 2 / Type 4A / APDU 截断与异常状态码。`make fw-test` 共 126 项断言全部通过；`python3 tools/check_firmware.py` 做 include / 声明实现 / 括号 / CMake 覆盖的结构自检。

## 数据流

```
ICS-43434 ──I²S──> 24bit PCM ──> 转 16bit ──> WAV 分片(30s) ──> eMMC /sdcard/audio_0001.wav
                                                     │
                                     上传线程扫描未上传分片 ──HTTP POST──> Butler 主机 :8421/ingest
                                                     │
主机处理结果 ──HTTP GET /speak──> 板子解码 ──I²S──> MAX98357A ──> 喇叭
```

断网时录音继续写 eMMC，联网后按序号补传；存储超过 2 GB 从最旧的分片开始删。

## 上传协议

`POST /ingest`，头：

```
X-Node-Id: <MAC 后 6 位>
X-Seq: 12                # 分片序号，用于去重和排序
X-Kind: audio|photo|imu
Content-Type: audio/wav
Content-Length: <字节数>
```

主机返回 200 视为成功，板子把 `.wav` 改名 `.done`；返回 409 视为已存在，同样改名；其他错误按 1s/5s/30s 退避重试。

主机侧的接收端见 `../tools/butler_node_receiver.py`，可以直接跑起来验证板子到主机的链路。

## 状态机

| 状态 | 触发 | 行为 |
| --- | --- | --- |
| IDLE | 上电 / 播放结束 | 绿灯呼吸，灯带呼吸；每 100 ms 等 IMU 事件，每 2 秒读一次电量 |
| RECORD | 短按主键 SW1 | 麦克风连续录，每 30 秒切一个分片；三颗白光全亮 |
| UPLOAD | 有未上传分片且 Wi-Fi 在线 | 后台线程，不阻塞录音 |
| PLAY | 主机推送语音 / 双击主键 | 从 HTTP 拉 WAV 流式播放；灯带只亮中段 |
| FAULT | 电量 < 5% 或 eMMC 挂载失败 | 红灯快闪，灯带熄灭，停录音，只保留上传 |

## 还没做的 / 待验证

- 摄像头只在“长按主键 3 秒”抓一张 JPEG，没有连续录像（连续录像要 4-bit SDIO 带宽和 PSRAM 帧缓冲配合，下一版再做）。
- SoftAP 页面是极简表单，没有做扫描周围 Wi-Fi 列表；SSID/密码仍需手输。
- V2 新增的红外 / NFC 已通过主机单测（126 项）和结构自检，但**尚未在 ESP-IDF 下实际编译**、也未上板验证；首次 `idf.py build` 重点看 `esp_https_ota` / `esp_http_server` / RMT 新驱动组件是否正确拉取，以及加了 IR/NFC 后 app 是否仍小于 1.75 MB OTA 分区。
- NFC 只读标签模拟（Type 4A）需用真机（Android/iPhone）验证读取与响应时限，未通过前不标记为验收通过；NFC 天线匹配值须整机 + 电池 + 外壳装配后用 VNA 调谐，不能拿典型值当量产值。
- 深睡下不做 NFC 唤醒（spec 明确不承诺）；空闲时关闭 PN532 RF 和 RMT 通道以降功耗。
