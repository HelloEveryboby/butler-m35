# Butler M35 固件（ESP-IDF / C）

## 这是什么

35×35 mm 穿戴节点的板载固件。板子只做采集与回传：麦克风录音、摄像头抓拍、IMU 记姿态，数据经 Wi-Fi 送到跑 Butler 的主机；主机处理完的语音再推回板子，由功放放出来。

硬件口径来自同目录的 `引脚映射表.csv` / `网表.csv`，引脚定义写死在 `main/include/board_pins.h`，改板先改这个头文件。

## 目录

```
firmware/
├── CMakeLists.txt              ESP-IDF 工程入口
├── sdkconfig.defaults          ESP32-S3R8 + 16MB QSPI + 8MB OCT PSRAM
├── partitions.csv              16MB flash 分区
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
│   │   ├── i2c_bus.h           板内唯一 I²C 总线
│   ├── ui.h                AW9523B：按键、双色灯、三灯灯带、摄像头上下电
│   ├── net.h               Wi-Fi STA 重连
│   ├── console.h           USB 串口配置命令
│   ├── ota.h               A/B 双分区 OTA
│   ├── provision.h         SoftAP 配网页
│   │   ├── power.h             MAX17048 电量计 + BQ25100 充电状态
│   │   ├── imu.h               LIS2DW12 中断/轮询
│   │   └── camera.h            OV2640 DVP 抓拍
│   ├── main.c                  状态机：待机 / 录音 / 上传 / 播放
│   ├── wav.c  pcm.c            纯逻辑，PC 可编译
│   ├── audio.c storage.c uploader.c ui.c power.c imu.c camera.c
│   ├── net.c i2c_bus.c console.c ota.c provision.c
└── test/
    ├── host_test.c             纯逻辑单测（gcc 直接编译）
    └── Makefile
```

## 引脚（与 PCB 网表一致）

| 功能 | 引脚 | 说明 |
| --- | --- | --- |
| I²C SDA / SCL | IO8 / IO9 | AW9523B、MAX17048、OV2640 SCCB 共用 |
| I²S BCLK / WS | IO16 / IO17 | 麦克风与功放共用一路时钟（全双工） |
| I²S DIN / DOUT | IO5 / IO18 | ICS-43434 进、MAX98357A 出 |
| 摄像头 D0–D7 | IO38,39,40,41,42,47,48,21 | DVP 8 bit |
| 摄像头 PCLK / VSYNC / HREF / XCLK | IO11 / IO7 / IO6 / IO10 | XCLK 由 LEDC 给 20 MHz |
| eMMC CLK / CMD / D0–D3 | IO14 / IO15 / IO2 / IO4 / IO12 / IO13 | SDMMC 4-bit |
| eMMC RST_n | IO34 | V1.3：上电低脉冲 2 ms，R36 100k 上拉 |
| IMU INT1 / INT2 | IO1 / IO36 | V1.3：INT1 数据就绪中断，INT2 备用 |
| AW9523B INTN | IO33 | V1.3：开漏，内部上拉，下降沿中断 |
| 电源键检测 | IO35 | V1.3：经 D5 隔离，内部上拉拉高；按下 = 低 |
| USB D− / D+ | IO19 / IO20 | 原生 USB，烧录 + 供电 |
| UART TX / RX | IO43 / IO44 | 调试串口（TP3/TP4 测试点） |
| BOOT 按键 | IO0 | 下载模式（TP5） |
| 摄像头 PWDN / RST、按键、双色灯、灯带、充电状态、电量报警 | **不在 MCU 上** | 全部走 AW9523B（I²C 0x58），P1_0..P1_2 驱动三颗白光 |

V1.3 已把 `IMU_INT1/2`、`IOX_INT`、`EMMC_RST` 接到 MCU，`PWR_KEY` 单独引到 IO35；只剩 `EMMC_DS` 单端（4-bit 模式不用）。固件里 IMU 走 INT1 事件、IO 扩展走 INTN 中断，同时保留轮询兜底，中断线没接好也能跑。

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
m35> info
m35> reboot
```

## OTA（A/B 双分区）

`partitions.csv` 里是 `ota_0` / `ota_1` 两个 1.75 MB app 分区 + `otadata`。`ota.c` 用 `esp_https_ota` 下载并校验镜像，成功后自动重启到新分区；失败保持原分区，串口打印错误。升级期间灯带全亮、绿灯常亮，**不要断电**。`sdkconfig.defaults` 打开了 `CONFIG_ESP_HTTPS_OTA_ALLOW_HTTP`，局域网可直接用 HTTP，公网建议换成 HTTPS。

## 纯逻辑单测（不需要 ESP-IDF）

```bash
cd firmware/test && make && ./host_test
```

覆盖：WAV 头生成与回填、24→16 bit 转换的符号与饱和、分片命名与容量回收判定。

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

## 还没做的

- 摄像头只在“长按主键 3 秒”抓一张 JPEG，没有连续录像（连续录像要 4-bit SDIO 带宽和 PSRAM 帧缓冲配合，下一版再做）。
- SoftAP 页面是极简表单，没有做扫描周围 Wi-Fi 列表；SSID/密码仍需手输。
