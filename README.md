# Butler M35 可穿戴节点 · 35×35 硬件工程（V2.1）

家里那台电脑或服务器跑 [Butler](https://github.com/HelloEveryboby/Butler)（本地优先 AI 管家），这块 35×35 mm 的板子是它的“耳朵、嘴巴、眼睛、遥控器”：麦克风、扬声器、摄像头排线、红外收发、NFC，外加 32 GB eMMC 暂存和 Wi-Fi 上传。采到的数据回主机处理，处理结果再回传到板子。

本仓库是这个穿戴节点的**完整板级工程**：原理图、PCB、封装库、BOM、制造文件、外壳、固件、构建脚本全是真文件，可打开、可改、可重跑、可直接下单打样。

## V2.1 这一轮打磨做了什么

V2.0 把主控换成 **ESP32-S3-WROOM-1-N16R8 模组**（八线 PSRAM 占 IO33–IO37），新增红外与 PN532 NFC，器件从 82 涨到 117 —— 但交付物没跟上：**有 27 个网络没布通**、嘉立创 BOM/坐标还是 82 器件的老文件、文档数字停在 V1.3。V2.1 把这条线收干净：

| 方向 | 改了什么 |
| --- | --- |
| **布线** | 布线器重写：多趟 + 难网络优先 + 逐网络就地升档 + 搜索预算 + 每趟落盘；未布通从 27 降到 21（余项见 `交付清单.md` 手布清单） |
| **网表正确性** | 修掉 4 颗“假串联”电阻：R9/R10（USB D± 22 Ω）、R11/R12（摄像头 PCLK/XCLK）原来两端同网或一端悬空，等于没串；`EMMC_DS` 不再挂单焊盘网络 |
| **制造文件** | 嘉立创 BOM / 坐标改为 `export.py` 自动生成（52 组 / 111 个贴片位号），测试点与喇叭焊盘不进贴片单；不再有手写 CSV |
| **校验** | `verify.py` 新增 7 项制造性核对：BOM/坐标/CPL 位号一致、串联器件无隐性短接、无悬空网络、孔径工艺范围、Gerber 结束符等 |
| **固件** | 修 6 个真实缺陷（空分片残留、离线灯效不恢复、低电 FAULT 不退出、任务创建失败卡死状态机、IMU 延迟语义反了、I2S 读失败忙等），单测 126 → 197 项，新增 GitHub Actions |
| **外壳** | 导光条/LED/IR/NFC 位置改为从板模型推导（原来写死在 `case.py`，V2 换了 LED 位置后差 4 mm），灯带加宽到 2.2 mm 覆盖 D2 的偏移 |
| **文档** | 全部改到 V2 口径；设计说明 PDF 改为 `make pdf` 从 Markdown 重出，不再手工排版 |

## V2.2 这一轮（按键时长与链路分档）

| 方向 | 改了什么 |
| --- | --- |
| **电源键** | 语义重定：≥3 s 唤醒 Butler（AI 接收）、≥10 s 立即断电（不等松手）、短按不再关机只回报、<0.4 s 抖动过滤；判定抽成 `power_key_logic.c` 纯函数，主机可断言（新增 20 项） |
| **链路分档** | 新 `link_policy.h/.c`：同网直连 > 跨网中继 > 手机热点 > eSIM；设备与主机是否同网按 /24 比较；`link` 串口命令可查看与标记热点 |
| **eSIM 的实话** | V2 板上没有 modem/SIM，`link_tier_available(LINK_ESIM)` 恒为 false，选路永远跳过；V3 加模组后只改这张能力表 |
| **开机握手** | 联网后 `GET /bootstrap` 向主机要会话 id、语速倍率、上下文包规模，设备不必反复探测；对应接收端新增端点（未配对返回 403） |

详见 `V2.2_按键与链路.md`。

## 规格

| 项目 | 参数 |
| --- | --- |
| 板框 | 35.00 × 35.00 mm，四角 R1.5，1.6 mm 厚 |
| 层数 | 6 层（L1 信号+射频 / L2 GND / L3 内层信号 / L4 内层信号 / L5 +3V3 / L6 信号 + GND 铺铜） |
| 主控 | ESP32-S3-WROOM-1-N16R8，双核 LX7 240 MHz，16 MB QIO Flash，8 MB 八线 PSRAM，Wi-Fi + BLE5 |
| 存储 | 32 GB eMMC5.1（KLMBG1REWF-B04P，BGA-153，盘中孔扇出） |
| 音频 | ICS-43434 数字麦（I²S）+ MAX98357A 3.2 W 功放 + 8 Ω/1 W 喇叭焊盘 |
| 摄像 | 24 pin 0.5 mm FPC（OV2640 类 DVP 模组，8 bit 并口），PCLK/XCLK 各串 22 Ω/33 Ω |
| 电源 | USB-C 5 V → BQ25100 充电 → TPS62132 3 A 降压 3.3 V → MAX17048 电量计 |
| 传感器 | LIS2DW12 六轴 IMU（INT1 接 MCU，INT2 走扩展器）+ AW9523B IO 扩展 |
| 红外 | VSMY1850 940 nm 发射（IO43 RMT 38 kHz）+ TSOP75338 接收（IO44） |
| NFC | PN532（I²C 0x24，7-bit）+ 27.12 MHz 晶振 + 4P FPC 天线（28×28 + 铁氧体） |
| 器件/焊盘/网络 | 117 / 582 / 84 |
| 布线 | 自动布线 1279 段、174 个过孔，61 / 82 个非平面网络布通；另有 1 处同层重叠（CAM_D6 ↔ SW）待手布时修正；余 21 个网络在 KiCad 里手布（清单见 `交付清单.md`） |

## 目录

```
butler-m35/
├── Butler_M35_PCB.kicad_pro        KiCad 8 工程（双击这个打开）
├── Butler_M35_PCB.kicad_sch        原理图（A2 单页，117 器件 / 582 引脚）
├── Butler_M35_PCB.kicad_pcb        PCB（6 层）
├── Butler_M35.kicad_sym            符号库（自带）
├── Butler_M35.pretty/              封装库（26 个封装，自带）
├── BOM_物料清单.csv                按型号合并的采购 BOM（52 组）
├── BOM_逐位号.csv                  逐位号清单（117 行）
├── 嘉立创_BOM.csv / 嘉立创_坐标.csv  嘉立创 SMT 两件套（52 组 / 111 位号，自动生成）
├── 坐标文件_CPL.csv                全量贴片坐标 + 旋转（117 行）
├── 引脚映射表.csv                  582 行：位号/引脚/引脚名/网络/功能
├── 网表.csv                        84 网络的完整连接关系
├── gerber/                         9 个 Gerber + Excellon 钻孔
├── 原理图_预览.pdf                 A2 单页矢量预览（文字是矢量的，放大不糊）
├── Butler_M35_PCB设计说明.pdf       叠层/布局/布线/打样说明（V2.1）
├── PCB设计说明.md                  上面那份的 Markdown 源（`make pdf` 重出 PDF）
├── 校验报告.md                     原理图 ↔ PCB ↔ Gerber ↔ 制造文件核对结果
├── 嘉立创下单说明.md               下单参数、SMT 两件套、打样后验收
├── V2.1_打磨说明.md                V2.0 → V2.1 逐项改动、影响与打样注意
├── images/                         板面图、叠层剖面、原理图预览、装配图
├── enclosure/                      外壳：参数化模型、8 个 STL、工程图、对位图
├── firmware/                       板上固件（ESP-IDF，C）
├── tools/                          主机接收端、节点模拟器、结构自检、文档出 PDF
└── src/                            全部构建源码（Python）
```

`src/` 里的脚本就是这套板子的“编译器”，从器件模型一路算到 Gerber：

| 脚本 | 作用 |
| --- | --- |
| `model.py` | 117 个器件的封装、焊盘、网络定义（唯一数据源，版本号 `REV` 也在这里） |
| `board.py` | 几何工具：旋转、绝对坐标、本体矩形 |
| `place.py` | 0402 阻容自动摆放（天线匹配、灯带 LED 固定），输出 `placement.json` |
| `route.py` | 8 方向 A* 双层布线，三档间距松弛，多趟“失败优先”重排，输出 `routes.json` |
| `zones.py` | 用 shapely 生成 L2 GND / L3 +3V3 平面 + B.Cu GND 铺铜，输出 `zones.json` |
| `export.py` | 导出 `.kicad_pcb`、Gerber、钻孔、网表、CPL、嘉立创 BOM/坐标 |
| `render.py` | 板面渲染（顶层/底层/内电/装配图/叠层剖面） |
| `sch.py` | 生成 `.kicad_sch`、`.kicad_sym`、`.pretty` 封装库、BOM、引脚映射表 |
| `schview.py` | 解析自己生成的原理图并渲染 PNG 预览 |
| `schsvg.py` | 把原理图排成 SVG 再印成矢量 PDF |
| `gbrview.py` | Gerber 反读校验（把 Gerber 画回位图，看有没有画错） |
| `verify.py` | 交付前一致性核对，生成 `校验报告.md` |

## 用 KiCad 打开

1. 装 KiCad 8.x，双击 `Butler_M35_PCB.kicad_pro`。
2. 原理图和 PCB 在同一个工程里；符号库 `Butler_M35.kicad_sym` 和封装库 `Butler_M35.pretty/` 都是本工程自带，工程文件里已经 pin 住了。如果提示库缺失，在「管理符号库 / 管理封装库」里把这两个路径加进去即可。
3. 原理图是“标签连接式”：每个引脚拉一小段线 + 一个网络标签，靠标签同名连成网络。这是自动化生成原理图的常规做法，ERC 前请先跑一遍标注（Annotate）。
4. PCB 里 117 个封装全部内联（不依赖外部库也能打开），走线、过孔、两块内电平面、底层 GND 铺铜、天线净空区都在。

## 重跑

```bash
make schematic   # 原理图 + 符号库 + 封装库 + BOM + 引脚映射表（秒级）
make place       # 重摆 0402 阻容（可选；会换掉仓库里的 placement.json）
make route       # 多趟布线（10–40 分钟，取决于失败重排轮数）
make zones       # 重算内电平面
make pcb         # 渲染板面图 + 导出 Gerber / KiCad / 网表 / CPL / 嘉立创两件套
make preview     # 原理图预览 PNG + PDF
make verify      # 一致性核对，输出 校验报告.md
make fabric      # 打包 Butler_M35_Gerber.zip（*.zip 不进 git）
make case        # 外壳 8 个 STL + 渲染图
make drawing     # A3 工程图
make layout      # 器件与开孔 1:1 对位图
make pdf         # 设计说明 Markdown → PDF
make check       # verify + 固件结构自检 + 固件单测
make rebuild     # 从零重来一遍
```

依赖：Python 3.10+，`numpy`、`shapely`、`pillow`；外壳另需 `manifold3d`、`matplotlib`；出 PDF 需要 `pandoc` + `weasyprint`。不需要安装 KiCad 也能跑（所有几何都是自算的）。

## 三个决定这块板形态的设计点

1. **eMMC 必须盘中孔**。BGA-153 球距 0.5 mm，球与球之间只剩 0.2 mm，任何走线都放不进去。CLK/CMD/D0–D3 都在球心打 0.2/0.1 激光孔，直接下到底层扇出，L1 只留焊盘。代价是板厂必须做**树脂塞孔 + 电镀填平**，这一条写进了打样 EQ。
2. **天线净空是硬的**。V2 用官方模组，天线在模组左侧、**伸出板边 3.25 mm**；板内 3.5 × 18 mm 区域 L1–L6 六层全部挖空，路由层禁止任何新增网络进入，外壳左壁也只留 0.20 mm 薄壁空腔、不开孔。
3. **两层内电各司其职，底层补地**。L2 整片地是唯一完整参考面，USB 差分和 RF 只能走 L1；L3 整片 3.3 V，各器件脚通过过孔落平面，不走长线；B.Cu 补 GND 铺铜（自动避开其它网络走线/焊盘/过孔），降低回流阻抗。

阻抗：0.11 mm 半固化片，50 Ω 单端线宽 0.18–0.20 mm，90 Ω 差分 0.15/0.15 间距 0.10。

## 打样下单要点

- 6 层 1.6 mm、沉金 ENIG 1U″、绿油白字、0.10/0.10 mm、阻抗控制
- **0.10 mm 激光孔 + 树脂塞孔 + 电镀填平**（eMMC 盘中孔必需）
- R1.5 圆角，拼板 2×2 + 5 mm 工艺边
- 完整参数见 `Butler_M35_PCB设计说明.pdf` 第 6 节「下单参数速查」，SMT 见 `嘉立创下单说明.md`

## 已知项

- 本机没有 KiCad，**没有跑过 DRC**。拿到工程后第一件事：按 0.10/0.10 规则全板 DRC，重点看 BGA 区、QFN 出线、天线净空。
- 布线器最后一档只放松间距（不放松到铜箔重叠）；仍有网络落在 level 2，**打样前请用 KiCad DRC 复核这些细间距段**，清单见 `V2.1_打磨说明.md`。
- eMMC 等长、USB 差分等长需要交互微调，当前布线器结果误差在 ±1 mm 内。
- **eMMC 电源/地焊球是按索引规则分配的**（`model.py` 里没有逐球抄 KLMBG1REWF 数据手册），投板前必须按手册核对 VCC/VSS 球位。
- NFC 匹配（560 nH + 68/27 pF）是 VNA 调谐初值，必须打样后在整机状态实测再定值。
- 0402 丝印位号：小器件隐藏、装配图保留全部位号，不会出现位号压焊盘。

### 配对与固件相关的已知项

- **mDNS 只在主机侧**：`tools/butler_node_receiver.py` 会广播 `_butler._tcp`（需 `pip install zeroconf`，缺包自动降级为不广播），设备侧**不做**发现，所以设备里的主机地址仍然要手填一次（配对时 `--pair` 会自动填本机 IP）。
- **固件没有用 ESP-IDF 编译过**：本机无工具链，`firmware/` 的改动只过了主机纯逻辑单测（250 项）与结构自检。
- **局域网不加密**：上传用 HTTP + HMAC，防伪造、防重放，但不防窃听；要防窃听得换 HTTPS，本轮没做。

## 固件（C / ESP-IDF）

板载固件在 `firmware/`，用 ESP-IDF 5.1+ 编译（ESP32-S3R8）。它不是 Python——`src/` 里那套 Python 是**画板工具链**，在电脑上跑、产出 Gerber 和原理图；板子跑的是真正的实时 C 代码。

```bash
. $IDF_PATH/export.sh && cd firmware
idf.py set-target esp32s3 && idf.py build
idf.py -p /dev/ttyACM0 flash monitor
```

**配网靠配对，不是手填 IP 加裸奔**：首次启动设备生成 6 位配对码（串口日志里那段方框）并开一个密码随机的热点，
主机跑 `tools/butler_node_receiver.py --pair` 用配对码换 token；之后每个上传都带 HMAC 签名，主机按 token 校验并拒绝重放。
没有 token 的设备上传默认被 403 拒掉。协议、威胁模型与「挡不住什么」见 `配对协议.md`。

```bash
# 1. 电脑连设备热点 M35-XXXXXX（密码在串口）
python3 tools/butler_node_receiver.py --pair 192.168.4.1 --code 123456 \
    --ssid 家里的WiFi --wifi-pass 密码
# 2. 断开热点，正常起服务
python3 tools/butler_node_receiver.py --port 8421
```

串口仍然能直配（`wifi` / `host`）并管理配对：`pair code` 重看配对码、`pair reset` 清 token 重配。
`ota http://主机:8421/m35.bin` 走 A/B 双分区升级，`ir` / `nfc` 子命令管红外学习与 NFC 读写。

不接硬件也能验证：

```bash
make fw-test                                  # 291 项断言（WAV/位深转换/IR/NDEF/录音守卫/配对签名）
make fw-check                                 # 固件结构自检（include、声明实现、括号、CMake 覆盖）
python3 tools/butler_node_receiver.py --port 8421 &   # 主机接收端
python3 tools/node_sim.py --host 127.0.0.1:8421       # 模拟板子（未配对时需接收端 --allow-anonymous）
```

`.github/workflows/firmware.yml` 在 push/PR 时跑上面两项 + 纯逻辑文件的 `-Wall -Wextra -Werror` 语法检查。固件细节（V2 引脚表、数据流、上传协议、OTA/配网、状态机）见 `firmware/README.md`。

## 外壳（42×42×14.6，可与 PCB 对位）

参考“方形穿戴相机”的形态：圆角方壳 + 银圈分模线 + 左上镜头 + 波浪灯带 + 底边 USB-C + **右壁双键** + 顶部挂绳环 + 顶部红外窗 + 背面 NFC 槽。

- `enclosure/case.py` 参数化建模（manifold3d CSG），LED/IR/NFC 坐标从板模型读取，`make case` 重出 8 个零件 STL 和渲染图
- `enclosure/drawing.py` 出 A3 工程图（三视图 + A–A 剖面 + 零件表），`make drawing`
- `enclosure/layout.py` 出 117 个器件与开孔 1:1 对位图，`make layout`
- 与板子的逐项对位、工艺公差与打印验证顺序在 `enclosure/README.md`

## 与 Butler 主程序的关系

板子只负责采集与回传：麦克风/摄像头数据经 I²S、DVP 进 ESP32，本地压缩后走 Wi-Fi 上传到跑 Butler 的主机；eMMC 做断网缓存（32 GB 约十几小时音频）。主机侧在 Butler 的输入适配层加一个“M35 节点”数据源即可，报文格式见 `tools/butler_node_receiver.py` 的 `/ingest`、`/command`、`/speak` 三个端点。