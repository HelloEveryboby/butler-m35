# Butler M35 可穿戴节点 · 35×35 硬件工程（V1.3）

家里那台电脑或服务器跑 [Butler](https://github.com/HelloEveryboby/Butler)（本地优先 AI 管家，Python 编排 + BHL 架构），这块 35×35 mm 的板子是它的“耳朵、嘴巴、眼睛”：麦克风、扬声器、摄像头排线 + 32 GB eMMC 暂存 + Wi-Fi 上传，采到的数据回主机处理，处理结果再回传到板子。

本仓库是这个穿戴节点的**完整板级工程**：原理图、PCB、封装库、BOM、制造文件、构建脚本全部是真文件，可打开、可改、可重跑、可直接下单打样。V1.3 在 V1.2 上完成一次全栈升级：中断/复位补齐、右侧侧按键、三灯灯带、天线移到左壁、底层 GND 铺铜、OTA 与 SoftAP 配网。

## 规格

| 项目 | 参数 |
| --- | --- |
| 板框 | 35.00 × 35.00 mm，四角 R1.5，1.6 mm 厚 |
| 层数 | 4 层（L1 信号 / L2 GND / L3 +3V3 / L4 信号 + GND 铺铜） |
| 主控 | ESP32-S3R8，双核 LX7 240 MHz，8 MB PSRAM，Wi-Fi + BLE5 |
| 存储 | 16 MB QSPI Flash（W25Q128）+ 32 GB eMMC5.1（KLMBG1REWF-B04P） |
| 音频 | ICS-43434 数字麦（I²S）+ MAX98357A 3.2 W 功放 |
| 摄像 | 24 pin 0.5 mm FPC（OV2640 类 DVP 模组，8 bit 并口） |
| 电源 | USB-C 5 V → BQ25100 充电 → TPS62840 降压 3.3 V → MAX17048 电量计 |
| 传感器 | LIS2DW12 六轴 IMU（INT1/INT2 已接 MCU）+ AW9523B IO 扩展（INTN 已接） |
| 天线 | 2.4 GHz 陶瓷天线，左壁中部净空 8.3 × 6 mm，紧邻 U1 射频脚 |
| 器件/焊盘/网络 | 82 / 480 / 75 |
| 布线 | 1157 段、60 过孔，全板布通（三档松弛，无铜箔重叠） |

## 目录

```
Butler_M35_PCB/
├── Butler_M35_PCB.kicad_pro        KiCad 8 工程（双击这个打开）
├── Butler_M35_PCB.kicad_sch        原理图（A2 单页，82 器件 / 480 引脚）
├── Butler_M35_PCB.kicad_pcb        PCB（4 层，已布通）
├── Butler_M35.kicad_sym            符号库（自带）
├── Butler_M35.pretty/              封装库（含新增侧按开关，自带）
├── BOM_物料清单.csv                按型号合并的采购 BOM（41 组）
├── BOM_逐位号.csv                  逐位号清单（82 行）
├── 引脚映射表.csv                  480 行：位号/引脚/引脚名/网络/功能
├── 网表.csv                        75 网络的完整连接关系
├── 坐标文件_CPL.csv                贴片坐标 + 旋转，可直接给 SMT
├── gerber/                         9 个 Gerber + Excellon 钻孔
├── Butler_M35_Gerber.zip           上面这些的压缩包，下单直接传
├── 原理图_预览.pdf                 A2 单页矢量预览（文字是矢量的，放大不糊）
├── Butler_M35_PCB设计说明.pdf       叠层/布局/布线/打样说明（V1.3 同步）
├── PCB设计说明.md                   上面那份的 Markdown 源
├── 校验报告.md                      原理图 ↔ PCB ↔ Gerber 一致性核对结果（19 项）
├── V1.3_升级改造说明.md             V1.2 → V1.3 改动、影响与打样注意事项
├── images/                         板面图、叠层剖面、原理图预览
└── src/                            全部构建源码（Python）
```

`src/` 里的脚本就是这套板子的“编译器”，从器件模型一路算到 Gerber：

| 脚本 | 作用 |
| --- | --- |
| `model.py` | 82 个器件的封装、焊盘、网络定义（唯一数据源） |
| `board.py` | 几何工具：旋转、绝对坐标、本体矩形 |
| `place.py` | 0402 阻容自动摆放（天线匹配、灯带 LED 固定），输出 `placement.json` |
| `route.py` | 8 方向 A* 双层布线，三档间距松弛（第三档也禁止铜箔重叠），输出 `routes.json`（约 5 分钟） |
| `zones.py` | 用 shapely 生成 L2 GND / L3 +3V3 平面 + B.Cu GND 铺铜，输出 `zones.json` |
| `export.py` | 导出 `.kicad_pcb`、Gerber、钻孔、网表、坐标文件 |
| `render.py` | 板面渲染（顶层/底层/内电/装配图/叠层剖面） |
| `sch.py` | 生成 `.kicad_sch`、`.kicad_sym`、`.pretty` 封装库、BOM、引脚映射表 |
| `schview.py` | 解析自己生成的原理图并渲染 PNG 预览 |
| `schsvg.py` | 把原理图排成 SVG 再印成矢量 PDF（A2 单页） |
| `gbrview.py` | Gerber 反读校验（把 Gerber 画回位图，看有没有画错） |
| `verify.py` | 交付前一致性核对，生成 `校验报告.md` |

## 用 KiCad 打开

1. 装 KiCad 8.x，双击 `Butler_M35_PCB.kicad_pro`。
2. 原理图和 PCB 在同一个工程里；符号库 `Butler_M35.kicad_sym` 和封装库 `Butler_M35.pretty/` 都是本工程自带，工程文件里已经 pin 住了。如果提示库缺失，在「管理符号库 / 管理封装库」里把这两个路径加进去即可。
3. 原理图是“标签连接式”：每个引脚拉一小段线 + 一个网络标签，靠标签同名连成网络。这是自动化生成原理图的常规做法，ERC 前请先跑一遍标注（Annotate）。
4. PCB 里 82 个封装全部内联（不依赖外部库也能打开），走线、过孔、两块内电平面、底层 GND 铺铜、天线净空区都在。

## 重跑

```bash
make schematic   # 重新生成原理图 + 符号库 + 封装库 + BOM + 引脚映射表（秒级）
make place       # 重摆 0402 阻容
make route       # 重新布线（约 5 分钟）
make zones       # 重算内电平面
make pcb         # 渲染板面图 + 导出 Gerber / KiCad / 网表 / 坐标
make preview     # 原理图预览 PNG + 4 页 PDF
make verify      # 一致性核对，输出 校验报告.md
make all         # schematic + pcb + verify
```

依赖：Python 3.10+，`pillow`、`numpy`、`shapely`。不需要安装 KiCad 也能跑（所有几何都是自算的）。

## 三个决定这块板形态的设计点

1. **eMMC 必须盘中孔**。BGA-153 球距 0.5 mm，球与球之间只剩 0.2 mm，任何走线都放不进去。CLK/CMD/D0–D3 都在球心打 0.2/0.1 激光孔，直接下到底层扇出，L1 只留焊盘。代价是板厂必须做**树脂塞孔 + 电镀填平**，这一条写进了打样 EQ。
2. **天线净空是硬的**。V1.3 把 A1 从右下角移到**左壁中部**，离 U1 射频脚只有约 7 mm；左壁 8.3×6 mm 内 L1–L4 四层全部挖空，只允许 RF_50 / RF_50_M / RF_ANT 三根射频网络进入。
3. **两层内电各司其职，底层补地**。L2 整片地是唯一完整参考面，USB 差分和 RF 只能走 L1；L3 整片 3.3 V，各器件脚通过过孔落平面，不走长线；V1.3 在 B.Cu 补 GND 铺铜（自动避开其它网络走线/焊盘/过孔），降低回流阻抗。

阻抗：0.11 mm 半固化片，50 Ω 单端线宽 0.18–0.20 mm，90 Ω 差分 0.15/0.15 间距 0.10。

## 打样下单要点

- 4 层 1.6 mm、沉金 ENIG 1U″、绿油白字、0.10/0.10 mm、阻抗控制
- **0.10 mm 激光孔 + 树脂塞孔 + 电镀填平**（eMMC 盘中孔必需）
- R1.5 圆角，拼板 2×2 + 5 mm 工艺边
- 完整参数见 `Butler_M35_PCB设计说明.pdf` 第 6 节的「下单参数速查」表

## 已知项

- 本机没有 KiCad，**没有跑过 DRC**。拿到工程后第一件事：按 0.10/0.10 规则全板 DRC，重点看 BGA 区、QFN 出线、天线净空。
- 布线器第三档只放松间距（不放松到铜箔重叠），仍有少量网络落在 level 2；**打样前请用 KiCad DRC 复核这些细间距段**，清单见 `V1.3_升级改造说明.md`。
- eMMC 等长、USB 差分等长需要交互微调，当前布线器结果误差在 ±1 mm 内。
- 0402 丝印位号在 V1.3 已改为**小器件隐藏、装配图保留全部位号**，不再出现位号压焊盘。
- 原理图是自动生成的（按器件模型逐脚出图），视觉效果不如手工画的原理图紧凑，但网络与 PCB 完全一致——这一点由 `校验报告.md` 里的 19 项核对保证。

## 与 Butler 主程序的关系

板子只负责采集与回传：麦克风/摄像头数据经 I²S、DVP 进 ESP32，本地压缩后走 Wi-Fi 上传到跑 Butler 的主机；eMMC 用来做断网缓存（32 GB 大约能存十几小时音频）。主机侧不需要改协议，只要在 Butler 的输入适配层加一个“M35 节点”的数据源即可，报文格式见上一位交付的《Butler_M35 硬件设计方案》。

## 外壳（42×42×14.6，可与 PCB 对位）

参考"方形穿戴相机"的形态：圆角方壳 + 银圈分模线 + 左上镜头 + 波浪灯带 + 底边 USB-C + **右壁双键** + 顶部挂绳环。

- `enclosure/case.py` 参数化建模（manifold3d CSG），`make case` 重出 7 个零件的 STL 和渲染图
- `enclosure/drawing.py` 出 A3 工程图（三视图 + A–A 剖面 + 零件表），`make drawing`
- `enclosure/外壳工程图.pdf`、`enclosure/images/装配渲染.png`
- 与板子的逐项对位、三处被布局逼出来的偏差（按键在右、麦克风偏右中、天线在左壁）、工艺公差与打印验证顺序，全在 `enclosure/README.md`

## V1.3 改动（本次已落地到 Gerber / 固件 / 外壳）

| 改动 | 内容 |
| --- | --- |
| 中断补齐 | IMU INT1→IO1、INT2→IO36、AW9523B INTN→IO33，固件改为中断/事件驱动，保留轮询兜底 |
| eMMC 复位 | RST_n→IO34，上电由固件给低脉冲；R36 100k 上拉 |
| 侧按键 | SW1/SW2 移到**右壁**，改用 3.5×2.7 侧按轻触开关；删掉推杆，按键直接顶开关，行程 0.25 mm |
| 灯带 | 新增 D2/D3/D4 三颗白光 0402，接 AW9523B P1_0..P1_2；连同 D1 双色灯，导光条用连续耦合条覆盖 4 颗 |
| 天线 | A1 + π 匹配从右下角移到**左壁中部**，紧邻 U1 射频脚；净空 8.3×6 mm，路由层禁止非 RF 网络进入 |
| 电源键检测 | R31 换成隔离二极管 D5，PWR_KEY 引到 IO35；固件用内部上拉区分“按住/松手”，不再读输出脚 |
| 底层铺铜 | B.Cu 增加 GND 铺铜，自动避开其它网络；天线区四层挖空 |
| 丝印 | 小器件隐藏位号，装配图保留全部位号 |
| 固件 | 新增 `ota <url>`（A/B 双分区 OTA）、`prov`（SoftAP 配网页）、三灯灯效、eMMC 复位 |
| 文档 | 校验项、BOM、嘉立创文件、外壳工程图全部同步 |

固件同步：SW1 保持单键三功能（短按录音、双击听回复、长按抓拍）；SW2 为电源键（短按 0.4–1.5 s 开/关机，按住 1.5 s = AI 接收）；串口命令新增 `ota` / `prov`，`info` 可查配置。

## 固件（C / ESP-IDF）

板载固件在 `firmware/`，用 ESP-IDF 5.1+ 编译（ESP32-S3R8）。它不是 Python——`src/` 里那套 Python 是**画板工具链**，在电脑上跑、产出 Gerber 和原理图；板子跑的是真正的实时 C 代码。

```bash
. $IDF_PATH/export.sh && cd firmware
idf.py set-target esp32s3 && idf.py build
idf.py -p /dev/ttyACM0 flash monitor
```

上电后 USB 串口里 `wifi <ssid> <pass>`、`host <ip:8421>` 配网，不用重烧；没有配置时自动开 `M35-xxxx` 热点，浏览器打开 `http://192.168.4.1/` 即可配网。`ota http://主机:8421/m35.bin` 走 A/B 双分区升级。

不接硬件也能验证的两件事：

```bash
cd firmware/test && make && ./host_test      # WAV 头 / 24→16bit / 分片完整性，25 项断言
python3 tools/check_firmware.py              # 固件结构自检（include、声明实现、括号、CMake 覆盖）
python3 tools/butler_node_receiver.py --port 8421 &   # 主机接收端
python3 tools/node_sim.py --host 127.0.0.1:8421       # 模拟板子跑通 POST/command/speak
```

固件细节（引脚表、数据流、上传协议、OTA/配网、状态机）见 `firmware/README.md`。
