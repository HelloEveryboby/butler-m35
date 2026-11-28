# Context

Butler M35 当前只有音频、摄像头、IMU、eMMC、Wi-Fi 等模块，没有红外或 NFC 电路与固件。本次目标是在下一版硬件（V2）中同时加入红外发射、接收/学习，以及 NFC 读卡、NDEF 读写、碰一碰配网和只读标签模拟；控制入口沿用 USB 控制台，不扩展主机 HTTP API，不改变现有按键功能定义。

现有 V1.3 不能直接叠加器件：U1 是教学符号且与真实 QFN-56 不一致；同时固件启用了 Octal PSRAM，官方文档不建议将 ESP32-S3R8 的 IO33～IO37 外用。因此必须先修正主控和引脚，再实现新功能。

## 1. V2 硬件与引脚重排

- 在 `src/model.py` 将主控改为官方 **ESP32-S3-WROOM-1-N16R8** 模组及真实封装，保持 16MB QIO Flash、8MB Octal PSRAM；删除外置 Flash、40MHz 晶振、分立 2.4GHz 天线及其匹配器件，按模组手册重设板边射频净空。同步更新 `src/sch.py` 的网络说明、BOM 和引脚映射。
- 最终新增/调整映射：
  - `IR_TX=IO43`、`IR_RX=IO44`，原 UART 调试口不再保留，烧录和控制台统一走 USB Serial/JTAG。
  - PN532 共享 `IO8/IO9` I²C，7-bit 地址 `0x24`。
  - AW9523B：`P1_3=eMMC_RST`、`P1_4=IMU_INT2`、`P1_5=PN532_RST`、`P1_6=PN532_IRQ`、`P1_7=PWR_KEY`；保留 `IMU_INT1=IO1`、`PWR_HOLD=IO3`。IOX_INT 不再接 MCU，继续采用现有 20ms 轮询。
  - 修正 `model.py` 将 AW9523B P1_3～P1_7 默认接地的问题；`ui.c` 将 P1_0/1/2/3/5 配为输出、P1_4/6/7 配为输入（CFG1=`0xD0`）。复位线按 AW9523B 电气模式输出低脉冲并释放，外加上拉；PWR_KEY 加外部上拉，不能依赖原 MCU 内部上拉。
- 红外发射采用 940nm LED、N-MOS 低边驱动、栅极串联电阻和下拉，按最高电池电压设计限流与峰值电流；RMT 输出 38kHz 载波。接收采用 3.3V、38kHz 解调接收头，增加电源 RC 滤波、必要上拉及收发遮光隔离。
- PN532 增加 27.12MHz 晶振、去耦、EMC/匹配/阻尼网络，使用约 25～30mm 外接 FPC 线圈和铁氧体隔磁片；匹配值须在整机、电池和外壳装配后用 VNA 调谐，不能把典型值当作量产值。
- 将主 3.3V Buck 升级为额定不低于 1.5A 的器件，并按 Wi-Fi、eMMC、NFC、红外最坏并发复核压降和温升。
- 更新 `src/place.py`、`src/route.py`、`src/zones.py` 的器件布局、网络优先级/线宽和四层天线禁铜区；更新 `enclosure/case.py` 的红外通光窗口、FPC 天线固定与隔磁位置。通过既有 `make schematic place route zones pcb preview verify` 重新生成原理图、PCB、网表、BOM、CPL/Gerber，再生成外壳和工程图，不手改生成物。

## 2. 红外驱动、学习与存储

- 新增 `firmware/main/ir.c/.h` 和纯逻辑 `ir_protocol.c/.h`：使用 ESP-IDF 5.1 新 RMT TX/RX 驱动，TX 施加 38kHz、约 33% 占空载波；RX 接收解调后的高低电平时长。
- 支持 NEC 识别/编码及通用原始波形学习、重发。单次学习限制为 2 秒、1024 个 symbol，统一时间单位并处理硬件时长上限；溢出、超长间隙和无效数据明确报错，不静默截断。发送与接收互斥，学习前清空残帧。
- 在 `firmware/partitions.csv` 增加独立 128KiB NVS 控制分区，保存最多 32 条命名记录；记录包含格式版本、38kHz 载波、symbol 数、时长数据和 CRC32。掉电后可列表、删除和重发。

## 3. PN532、NDEF 与标签模拟

- 扩展 `i2c_bus.c/.h`，在保留现有寄存器封装的同时支持 PN532 所需的任意长度写、写后读和可调超时，并保证共享 I²C 事务互斥。
- 新增 `pn532.c/.h`：复位、固件探测、ACK/超时/校验、ISO14443A 轮询、Type 2 页读写、Type 4A APDU，以及 `TgInitTarget/TgGetData/TgSetData` target mode。PN532_IRQ 通过 AW9523B 以 5～10ms 轮询，仅在 NFC 操作期间启用。
- 新增纯逻辑 `ndef.c/.h` 和任务模块 `nfc.c/.h`：
  - 读取卡片/标签 UID、ATQA/SAK；读写 Type 2 与 Type 4A 的文本、URI NDEF，检查容量、锁位、TLV/APDU 边界。
  - 卡模拟仅实现非支付类、只读 ISO14443-4A NDEF Type 4 Tag：NDEF AID、CC/NDEF 文件选择和 READ BINARY；不复制已读卡 UID，不响应 PPSE 等未知应用，不做银行卡或门禁卡克隆。
  - `碰一碰配网` 复用 `provision_start()`，模拟包含 `http://192.168.4.1/` 的 URI，限时 120 秒；手机仍需手动连接 `M35-xxxx` 热点，不宣称自动配网。
- 先用 PN532 开发板验证 target mode 与 Android/iPhone 实际兼容性，再冻结 V2 天线与发布功能；未通过响应时限或手机读取测试时，不将模拟功能标记为验收通过。

## 4. 初始化、控制台与功耗

- 更新 `board_pins.h`、`main.c`、`ui.c/.h`、`storage.c`、`power_key.c`：由 UI 模块统一维护扩展器输入/输出快照，向 eMMC 复位、NFC IRQ/复位和电源键检测提供接口。
- `power_key_init()` 仍最先完成 IO3 电源自锁；I²C/UI 成功后启动读取 P1_7 的电源键任务，I²C 失败时保持上一按键状态，避免误判松键。将 UI/电源事件任务移到联网等待之前，保证断网时仍可关机。
- 在 `app_main()` 的 I²C/UI 初始化后初始化 IR/NFC，任一模块失败只降级对应功能，不影响录音主链路。空闲关闭 PN532 RF 和 RMT 通道；OTA 前停止外设操作，不承诺深睡 NFC 唤醒。
- 在 `console.c` 注册 `ir learn/send/list/delete`、`nfc read/write/prov/stop`，适当增大 REPL 命令行长度。更新 `main/CMakeLists.txt`；V2 首次必须 USB 整片烧录，禁止从 V1.3 直接 OTA。

## 5. 验证

1. 扩充 `firmware/test/host_test.c` 和 `firmware/test/Makefile`，覆盖 NEC/raw 编解码、时长/数量上限、CRC，以及 NDEF TLV、Type 2/Type 4A、APDU 截断和异常状态码；运行 `make fw-test fw-check`。
2. 在具备 ESP-IDF 5.1 的环境执行 `idf.py build size`，确认应用小于现有 1.75MB OTA 分区；执行硬件生成、`make case drawing` 和一致性检查，并补跑 KiCad ERC/DRC。
3. 首板验证冷启动自锁、短按/长按/松手、断网关机、eMMC 暖复位；用示波器/逻辑分析仪确认 38kHz 波形、启动无误发射，完成学习→掉电→重发。
4. 验证 NTAG/Type 4A 读写、只读模拟、场丢失恢复及 Android/iPhone URI 读取和 SoftAP 保存；完成 VNA 调谐、读卡距离、Wi-Fi 并发欠压/温升、待机功耗与 OTA 中断回滚测试。

## 参考资料

- Espressif GPIO/PSRAM 引脚限制：https://docs.espressif.com/projects/esp-idf/zh_CN/v5.4/esp32s3/api-reference/peripherals/gpio.html
- NXP PN532 User Manual：https://www.nxp.com/docs/en/user-guide/141520.pdf
