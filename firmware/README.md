# Butler M35 固件（ESP-IDF v5.1 / C）

## 这是什么

35×35 mm 穿戴节点的板载固件。板子只做采集与回传：麦克风录音、摄像头抓拍、IMU 记姿态，数据经 Wi-Fi 送到跑 Butler 的主机；主机处理完的语音再推回板子，由功放放出来。

主控为 **ESP32-S3-WROOM-1-N16R8**（16MB flash + 8MB 八线 PSRAM）。八线 PSRAM 占用 IO33–IO37，因此 eMMC 复位、IMU INT2、NFC 复位/中断、电源键都不直连 MCU，改走板载 AW9523B I²C 扩展器（0x58）。

硬件口径以 `main/include/board_pins.h` 为准，改板先改这个头文件；本 README 的引脚表与之一致。

## 目录

```
firmware/
├── CMakeLists.txt              ESP-IDF 工程入口
├── sdkconfig.defaults          ESP32-S3 N16R8，16MB QIO flash + 8MB OCT PSRAM
├── partitions.csv              16MB flash 分区
├── main/
│   ├── CMakeLists.txt
│   ├── include/
│   │   ├── board_pins.h        所有引脚，与原理图一一对应（V2 口径）
│   │   ├── app_config.h        采样率、分片时长、上传参数、故障阈值
│   │   ├── wav.h               便携 WAV 头（可在 PC 上单测）
│   │   ├── pcm.h               24→16bit 转换、峰值统计（可单测）
│   │   ├── record_guard.h      录音读失败退避、低电故障恢复决策（可单测）
│   │   ├── audio.h             I2S 全双工：麦克风采集 + 功放播放
│   │   ├── storage.h           eMMC 挂载、分片轮转、容量回收
│   │   ├── uploader.h          HTTP 分片上传 + 重试 + 回放拉取
│   │   ├── i2c_bus.h           板内唯一 I²C 总线
│   │   ├── ui.h                AW9523B：按键、双色灯、三灯灯带、摄像头上下电
│   │   ├── net.h                Wi-Fi STA 重连
│   │   ├── console.h           USB 串口配置命令
│   │   ├── ota.h                A/B 双分区 OTA
│   │   ├── pairing.h           配对/签名纯逻辑（可主机单测）
│   │   ├── provision.h          SoftAP 配对（配对码换 token）
│   │   ├── power.h             MAX17048 电量计 + BQ25100 充电状态
│   │   ├── imu.h               LIS2DW12 中断/轮询
│   │   ├── camera.h            OV2640 DVP 抓拍
│   │   ├── ir.h / ir_protocol.h  38kHz 红外收发、NEC 编解码、记录持久化
│   │   ├── nfc.h / pn532.h / ndef.h  PN532 NFC 与 NDEF 编解码（Type 2 / Type 4A）
│   ├── main.c                  状态机：待机 / 录音 / 上传 / 播放 / 故障
│   ├── wav.c  pcm.c  record_guard.c  ir_protocol.c  ndef.c   纯逻辑，PC 可编译
│   ├── audio.c storage.c uploader.c ui.c power.c imu.c camera.c
│   ├── net.c i2c_bus.c console.c ota.c provision.c
│   ├── ir.c nfc.c pn532.c power_key.c
└── test/
    ├── host_test.c             纯逻辑单测（gcc 直接编译）
    └── Makefile
```

## 引脚（与 PCB 网表一致，V2 口径）

| 功能 | 引脚 | 说明 |
| --- | --- | --- |
| I²C SDA / SCL | IO8 / IO9 | AW9523B(0x58)、MAX17048(0x6D)、OV2640 SCCB(0x30)、PN532(0x24) 共用 |
| I²S BCLK / WS | IO16 / IO17 | 麦克风与功放共用一路时钟（全双工） |
| I²S DIN / DOUT | IO5 / IO18 | ICS-43434 进、MAX98357A 出 |
| 摄像头 D0–D7 | IO38,39,40,41,42,47,48,21 | DVP 8 bit |
| 摄像头 PCLK / VSYNC / HREF / XCLK | IO11 / IO7 / IO6 / IO10 | XCLK 由 LEDC 给 20 MHz |
| eMMC CLK / CMD / D0–D3 | IO14 / IO15 / IO2 / IO4 / IO12 / IO13 | SDMMC 4-bit |
| eMMC RST_n | AW9523B P1_3 | 八线 PSRAM 占用 IO33–37，复位走扩展器 |
| IMU INT1 / INT2 | IO1 / P1_4 | INT1 数据就绪中断；INT2 走扩展器 |
| NFC RST / IRQ | P1_5 / P1_6 | PN532 复位与中断，走扩展器 |
| 电源键检测 | P1_7 | AW9523B 扩展输入，按下 = 低 |
| PWR_HOLD | IO3 | P-MOS 自锁，低 = 保持供电 |
| 红外 TX / RX | IO43 / IO44 | RMT 38 kHz 收发 |
| USB D− / D+ | IO19 / IO20 | 原生 USB，烧录 + 供电 |
| BOOT 按键 | IO0 | 下载模式 |
| 摄像头 PWDN / RST、按键、双色灯、灯带、充电状态、电量报警 | **不在 MCU 上** | 全部走 AW9523B（I²C 0x58），P1_0..P1_2 驱动三颗白光 |

> V1.3 曾把 EMMC_RST、IMU_INT2、AW 中断、PWR_KEY 直连到 IO34/36/33/35；V2 因八线 PSRAM 占用 IO33–IO37，这些信号全部改走 AW9523B P1_3..P1_7。固件里 IMU 走 INT1 事件、保留轮询兜底，中断线没接好也能跑。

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

第一次烧完是“没配对”状态：红灯慢闪。配对是**一次性**的，配完设备拿一个 token，
之后每次上传都用它签名（协议与威胁模型见仓库根目录 `配对协议.md`）。

**配对流程（推荐，三步）：**

1. 烧完固件，看串口日志里那段方框：
   ```
   ========================================
     Butler M35 M35-AABBCC
     配对码: 123456
     （串口输入 pair code 可再次显示）
   ========================================
   ```
   紧接着会打印热点名和**一次性密码**：`热点 M35-AABBCC  密码 K7QM2PX9`。
2. 电脑连这个热点（密码同上），在 `tools/` 下执行：
   ```bash
   python3 butler_node_receiver.py --pair 192.168.4.1 --code 123456 \
       --ssid 家里的WiFi --wifi-pass 家里的WiFi密码
   ```
   成功会打印 `node=M35-AABBCC` 并把 token 写进 `tools/nodes.json`（0600）。设备 1.2 s 后重启、连家里 Wi-Fi。
3. 断开热点，正常起服务：`python3 butler_node_receiver.py --port 8421`。

**备用方式：手机浏览器**。连上热点后打开 `http://192.168.4.1/`，填配对码 / SSID / 密码 / 主机地址，同样走 `/pair`。

**重新配对**：串口 `pair reset` → `reboot`。只走物理串口，不做二次认证——插着 USB 的人就是机主。

**串口直配（不走配对码，调试用）**：`wifi` / `host` 仍然可用，但设备没有 token 时主机会 403；
要么配对，要么主机端临时加 `--allow-anonymous`。

```
m35> pair code                       # 再显示一次配对码和热点密码
m35> info                            # 含配对状态（token 只露前 8 位）
m35> wifi MyHomeWiFi mypassword      # 直配 Wi-Fi（不产生 token）
m35> host 192.168.1.10:8421
m35> name 小豆
m35> prov                            # 手动再开一次热点
m35> pair reset                      # 清 token，回到待配网
m35> ota http://192.168.1.10:8421/m35.bin
```

## 串口命令

| 命令 | 作用 |
| --- | --- |
| `wifi <ssid> <password>` | 保存 Wi-Fi 凭证，重启生效 |
| `host <ip:port>` | 保存主机地址，例如 `host 192.168.1.10:8421` |
| `name <设备名>` | 给设备命名 |
| `info` | 查看设备名 / SSID / 主机地址 / 配对状态（token 只显示前 8 位）/ 配对码 |
| `pair code` | 再显示一次配对码（热点开着时连带热点密码与 `http://192.168.4.1/pair`） |
| `pair reset` | 清除 token，重启后回到待配网；不动 ssid/pass/host |
| `prov` | 手动再开一次 SoftAP 热点（**每次密码随机**，串口打印） |
| `link` | 查看当前链路档位（同网直连 / 跨网中继 / 热点 / eSIM）与主机 IP |
| `link hotspot 0\|1` | 标记"当前连的是手机热点"，写 NVS，重启仍生效 |
| `ota <url>` | A/B 分区 OTA 升级 |
| `ir list` / `ir learn <名称>` / `ir send <名称>` / `ir delete <名称>` | 红外遥控学习、发送、列举、删除 |
| `nfc read` / `nfc write text <内容>` / `nfc write uri <URI>` / `nfc prov` / `nfc stop` | NFC 标签读取、写 NDEF、进入配网模拟、停止 |

## 板载外设

### 红外（IR）

`ir.c` 走 RMT 外设（TX IO43 / RX IO44），38 kHz 载波，支持 NEC 标准帧、重复帧与原始波形学习；学到的遥控码存在 NVS，按名字发送/删除。编码、解码、CRC 与波形长度上限都在 `ir_protocol.c` 里，纯 C，PC 可单测。

### NFC（PN532）

`nfc.c` + `pn532.c` 经 I²C（0x24）对接 PN532，读写 NDEF 文本/URI 记录，支持 Type 2 标签 TLV 与只读 Type 4A 文件模拟；`ndef.c` 负责 NDEF 编解码、TLV 打包、锁位校验与 APDU 应答。配网时可把主机地址写成 NFC URI 供手机触碰读取。

## OTA（A/B 双分区）

`partitions.csv` 里是 `ota_0` / `ota_1` 两个 1.75 MB app 分区 + `otadata`。`ota.c` 用 `esp_https_ota` 下载并校验镜像，成功后自动重启到新分区；失败保持原分区，串口打印错误。升级期间灯带全亮、绿灯常亮，**不要断电**。`sdkconfig.defaults` 打开了 `CONFIG_ESP_HTTPS_OTA_ALLOW_HTTP`，局域网可直接用 HTTP，公网建议换成 HTTPS。

## 纯逻辑单测（不需要 ESP-IDF）

```bash
cd firmware/test && make && ./host_test
```

覆盖：WAV 头生成与回填、24→16 bit 转换的符号与饱和、NEC 编解码与波形上限、红外记录 CRC、NDEF 文本/URI/Type 2/Type 4A、录音分片守卫（读失败退避、空分片判定、低电故障恢复）。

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

## 电源键（SW2）

| 动作 | 时长 | 行为 |
| --- | --- | --- |
| 短按 | 0.4–3 s | 不动作（旧版是短按关机，误触太多，V2.2 取消），串口打一行提示 |
| 长按 | ≥ 3 s | 唤醒 Butler：进 AI 接收（绿灯常亮），松手结束并上传 |
| 长按 | ≥ 10 s | 直接断电，**不等松手**（阈值在 `power_key_logic.c`，主机单测覆盖 0/2.999/3/9.999/10 s） |
| 抖动 | < 0.4 s | 过滤，不产生任何事件 |

开机那一次按压全程不动作，松手之后才认按键——否则"按住开机的 10 秒"会被自己判成关机。

## 状态机

| 状态 | 触发 | 行为 |
| --- | --- | --- |
| IDLE | 上电 / 播放结束 / 低电故障恢复 | 绿灯呼吸，灯带呼吸；每 100 ms 等 IMU 事件，每 10 秒读一次电量 |
| RECORD | 短按主键 SW1 | 麦克风连续录，每 30 秒切一个分片；三颗白光全亮；离线切呼吸攒片，联网自动恢复常亮 |
| UPLOAD | 有未上传分片且 Wi-Fi 在线 | 后台线程，不阻塞录音 |
| PLAY | 主机推送语音 / 双击主键 | 从 HTTP 拉 WAV 流式播放；灯带只亮中段 |
| FAULT | 电量 < 5% 或 eMMC 挂载失败 | 红灯快闪，灯带熄灭，停录音，只保留上传；低电导致的故障在充电或电量回到 15% 后自动回 IDLE |

## 还没做的

- 摄像头只在“长按主键 3 秒”抓一张 JPEG，没有连续录像（连续录像要 4-bit SDIO 带宽和 PSRAM 帧缓冲配合，下一版再做）。
- SoftAP 页面是极简表单，没有做扫描周围 Wi-Fi 列表；SSID/密码仍需手输。
