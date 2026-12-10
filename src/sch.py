# -*- coding: utf-8 -*-
"""从器件模型生成 KiCad 8 原理图工程：符号、原理图、封装库、BOM、引脚映射

所有坐标单位 mm；原理图坐标系 y 向下，符号坐标系 y 向上（KiCad 约定）。
"""
import os, json, hashlib, collections
import board as B
from datetime import date

DATE = date.today().isoformat()

OUT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PROJECT = "Butler_M35_PCB"
LIB = "Butler_M35"
PITCH = 2.54
PLEN = 3.81
WIRE = 2.54
POWER_NETS = {"GND", "3V3", "VBAT", "VBUS", "VSYS"}


def uid(seed):
    h = hashlib.md5(("butler-m35/" + seed).encode()).hexdigest()
    return f"{h[:8]}-{h[8:12]}-{h[12:16]}-{h[16:20]}-{h[20:32]}"


def q(s):
    """S 表达式字符串：转义双引号与反斜杠"""
    return '"' + str(s).replace("\\", "\\\\").replace('"', '\\"') + '"'


def sanitize(s):
    out = "".join(ch if (ch.isalnum() or ch in "._-+") else "_" for ch in str(s))
    return out or "X"


# ---------------------------------------------------------------- 符号定义
def pin_bucket(pins):
    """信号脚放左边，电源脚（GND/3V3/VBAT/VBUS）和无网络脚放右边"""
    left, right = [], []
    for p in pins:
        if (p["net"] in POWER_NETS) or not p["net"]:
            right.append(p)
        else:
            left.append(p)
    return left, right


def sort_pins(pins):
    def key(p):
        n = str(p["n"])
        return (0, int(n), "") if n.isdigit() else (1, 0, n)
    return sorted(pins, key=key)


def symbol_spec(c):
    pads = sort_pins(c["pads"])
    pins = [dict(n=str(p["n"]), name=(p["name"] or (p["net"] if p["net"] else "NC")),
                 net=p["net"] or "") for p in pads]
    left, right = pin_bucket(pins)
    name_len = max([len(p["name"]) for p in pins] + [4])
    if len(pins) <= 4:
        bw = 14.0
    else:
        bw = 30.0 if name_len <= 8 else (36.0 if name_len <= 12 else 42.0)
    rows = max(len(left), len(right), 1)
    bh = round((rows + 1) * PITCH + 3.0, 2)
    bh = max(bh, 10.0 if len(pins) <= 4 else 14.0)
    placed = []
    top = bh / 2 - PITCH
    for i, p in enumerate(left):
        placed.append(dict(pin=p, x=-bw / 2 - PLEN, y=top - i * PITCH, rot=0))
    for i, p in enumerate(right):
        placed.append(dict(pin=p, x=bw / 2 + PLEN, y=top - i * PITCH, rot=180))
    return dict(c=c, name=f'{sanitize(c["ref"])}_{sanitize(c["value"])}', pins=placed,
                left=left, right=right, bw=bw, bh=bh)


def sym_sexpr(sp):
    c, nm, bw, bh = sp["c"], sp["name"], sp["bw"], sp["bh"]
    pkg = sanitize(c["pkg"])
    lines = []
    lines.append(f'    (symbol {q(LIB + ":" + nm)} (pin_names (offset 0.9)) (exclude_from_sim no) '
                 f'(in_bom yes) (on_board yes)')
    lines.append(f'      (property "Reference" "{"U" if c["ref"][0] == "U" else c["ref"][0]}" '
                 f'(at 0 {round(bh / 2 + 3.5, 2)} 0) (effects (font (size 1.27 1.27))))')
    lines.append(f'      (property "Value" {q(c["value"])} (at 0 {round(-bh / 2 - 2.0, 2)} 0) '
                 f'(effects (font (size 1.0 1.0))))')
    lines.append(f'      (property "Footprint" {q(f"{LIB}:{pkg}")} (at 0 0 0) '
                 f'(effects (font (size 1.27 1.27)) hide))')
    lines.append(f'      (property "Datasheet" "~" (at 0 0 0) (effects (font (size 1.27 1.27)) hide))')
    lines.append(f'      (property "Description" {q(c.get("desc", ""))} (at 0 0 0) '
                 f'(effects (font (size 1.0 1.0)) hide))')
    lines.append(f'      (symbol {q(nm + "_0_1")}')
    lines.append(f'        (rectangle (start {round(-bw / 2, 2)} {round(bh / 2, 2)}) '
                 f'(end {round(bw / 2, 2)} {round(-bh / 2, 2)}) (stroke (width 0.254) (type default)) '
                 f'(fill (type background)))')
    lines.append('      )')
    lines.append(f'      (symbol {q(nm + "_1_1")}')
    for pl in sp["pins"]:
        p = pl["pin"]
        etype = "power_in" if (p["net"] in POWER_NETS and p["name"] in ("VDD", "VCC", "VSS", "GND", "3V3", "EP")) \
            else ("power_in" if p["net"] in POWER_NETS else "bidirectional")
        if not p["net"]:
            etype = "passive"
        lines.append(f'        (pin {etype} line (at {round(pl["x"], 2)} {round(pl["y"], 2)} {pl["rot"]}) '
                     f'(length {PLEN}) (name {q(p["name"])} (effects (font (size 1.0 1.0)))) '
                     f'(number {q(p["n"])} (effects (font (size 1.0 1.0)))))')
    lines.append('      )')
    lines.append('    )')
    return "\n".join(lines)


# ---------------------------------------------------------------- 布局
def text_w(txt):
    """粗略估宽：1.0 号字每字符约 0.78mm"""
    return 1.02 * len(str(txt)) + 1.5


def need_sides(sp):
    lw = max([text_w(p["pin"]["name"] if False else p["pin"]["net"]) for p in sp["pins"] if p["rot"] == 0] + [0])
    rw = max([text_w(p["pin"]["net"]) for p in sp["pins"] if p["rot"] == 180] + [0])
    return (sp["bw"] / 2 + PLEN + WIRE + lw + 3.0, sp["bw"] / 2 + PLEN + WIRE + rw + 3.0)


def layout(specs, paper):
    """先按高度分列，再按两侧标签宽度定列宽"""
    pw, ph = paper[1], paper[2]
    y0, gap = 28.0, 8.0
    max_h = ph - y0 - 24.0
    cols, cur = [], []
    y = 0.0
    for sp in specs:
        h = sp["bh"] + gap
        if cur and y + h > max_h:
            cols.append(cur); cur, y = [], 0.0
        cur.append(sp)
        y += h
    if cur:
        cols.append(cur)

    x = 16.0
    placed = []
    for col in cols:
        needs = [need_sides(sp) for sp in col]
        lw = max(n[0] for n in needs)
        rw = max(n[1] for n in needs)
        if x + lw + rw > pw - 12.0 and placed:
            return None
        yy = y0
        for sp in col:
            sp["sx"] = round(x + lw, 2)
            sp["sy"] = round(yy + sp["bh"] / 2 + 4.0, 2)
            placed.append(sp)
            yy += sp["bh"] + gap
        x += lw + rw + 10.0
    return placed


PAPERS = [("A3", 420, 297), ("A2", 594, 420), ("A1", 841, 594), ("A0", 1189, 841)]


# ---------------------------------------------------------------- 原理图
def schematic(path):
    specs = [symbol_spec(c) for c in B.M.C.values()]
    # 大器件先排，小的填缝
    specs.sort(key=lambda s: -s["bh"])
    paper, placed = None, None
    for p in PAPERS:
        placed = layout([dict(s) for s in specs], p)
        if placed:
            paper = p
            break
    if not placed:
        raise RuntimeError("原理图放不下")

    s = []
    n_net = len({p["net"] for p in B.all_pads() if p["net"]})
    n_pad = sum(len(c["pads"]) for c in B.M.C.values())
    s.append('(kicad_sch (version 20231120) (generator "eeschema") (generator_version "8.0")')
    s.append(f'  (uuid "{uid("sheet-root")}")')
    s.append(f'  (paper "{paper[0]}")')
    s.append('  (title_block')
    s.append(f'    (title {q("Butler M35 可穿戴节点 · 35×35 主板")})')
    s.append(f'    (date "{DATE}") (rev "{B.M.REV}")')
    s.append(f'    (company {q("Butler / HelloEveryboby")})')
    s.append(f'    (comment 1 {q("ESP32-S3-WROOM-1-N16R8（16MB QIO Flash + 8MB Octal PSRAM）+ 32GB eMMC + USB-C + 音频/摄像头")})')
    s.append(f'    (comment 2 {q("IR_TX=IO43 / IR_RX=IO44；PN532 共享 IO8/IO9，7-bit 地址 0x24；USB Serial/JTAG 烧录和控制台")})')
    s.append(f'    (comment 3 {q("IO33～37 不外用；IOX_INT 不接 MCU；NFC C1/C2/RQ 为整机 VNA 调谐初值，非量产值")})')
    s.append(f'    (comment 4 {q(f"网络连接以标签形式给出，与 PCB 网表一一对应：{n_net} 网络 / {n_pad} 焊盘")})')
    s.append('  )')
    s.append('  (lib_symbols')
    for sp in specs:
        s.append(sym_sexpr(sp))
    s.append('  )')

    # 器件实例 + 引脚短线 + 网络标签
    for sp in placed:
        c = sp["c"]
        sx, sy = sp["sx"], sp["sy"]
        lib_id = f'{LIB}:{sp["name"]}'
        s.append(f'  (symbol (lib_id {q(lib_id)}) (at {sx} {sy} 0) (unit 1)')
        s.append('    (exclude_from_sim no) (in_bom yes) (on_board yes) (dnp no)')
        s.append(f'    (uuid "{uid("sym/" + c["ref"])}")')
        s.append(f'    (property "Reference" {q(c["ref"])} (at {round(sx - sp["bw"] / 2, 2)} '
                 f'{round(sy - sp["bh"] / 2 - 2.4, 2)} 0) (effects (font (size 1.27 1.27)) (justify left)))')
        s.append(f'    (property "Value" {q(c["value"])} (at {round(sx - sp["bw"] / 2, 2)} '
                 f'{round(sy + sp["bh"] / 2 + 2.4, 2)} 0) (effects (font (size 1.0 1.0)) (justify left)))')
        s.append(f'    (property "Footprint" {q(f"{LIB}:{sanitize(c['pkg'])}")} (at {sx} {sy} 0) '
                 f'(effects (font (size 1.27 1.27)) hide))')
        s.append(f'    (property "Datasheet" "~" (at {sx} {sy} 0) (effects (font (size 1.27 1.27)) hide))')
        for pl in sp["pins"]:
            s.append(f'    (pin {q(pl["pin"]["n"])} (uuid "{uid("pin/" + c["ref"] + "/" + pl["pin"]["n"])}"))')
        s.append(f'    (instances (project {q(PROJECT)} (path "/{uid("sheet-root")}" '
                 f'(reference {q(c["ref"])}) (unit 1))))')
        s.append('  )')

    # 连线与标签
    for sp in placed:
        sx, sy = sp["sx"], sp["sy"]
        for pl in sp["pins"]:
            wx, wy = sx + pl["x"], sy - pl["y"]
            net = pl["pin"]["net"]
            if not net:
                s.append(f'  (no_connect (at {round(wx, 2)} {round(wy, 2)}) '
                         f'(uuid "{uid("nc/" + sp["c"]["ref"] + "/" + pl["pin"]["n"])}"))')
                continue
            ex = wx - WIRE if pl["rot"] == 0 else wx + WIRE
            s.append(f'  (wire (pts (xy {round(wx, 2)} {round(wy, 2)}) (xy {round(ex, 2)} {round(wy, 2)}))')
            s.append('    (stroke (width 0) (type default)) (uuid '
                     f'"{uid("wire/" + sp["c"]["ref"] + "/" + pl["pin"]["n"])}"))')
            just = "right" if pl["rot"] == 0 else "left"
            s.append(f'  (label {q(net)} (at {round(ex, 2)} {round(wy, 2)} 0) '
                     f'(effects (font (size 1.0 1.0)) (justify {just} bottom)) '
                     f'(uuid "{uid("lbl/" + sp["c"]["ref"] + "/" + pl["pin"]["n"])}"))')

    s.append(f'  (sheet_instances (path "/" (page "1")))')
    s.append(')')
    os.makedirs(os.path.dirname(path), exist_ok=True)
    open(path, "w", encoding="utf-8").write("\n".join(s) + "\n")
    return dict(paper=paper[0], symbols=len(placed), pins=sum(len(sp["pins"]) for sp in placed))


# ---------------------------------------------------------------- 符号库
def symbol_lib(path):
    specs = [symbol_spec(c) for c in B.M.C.values()]
    specs.sort(key=lambda s: s["name"])
    s = ['(kicad_symbol_lib (version 20231120) (generator "butler_build")']
    for sp in specs:
        text = sym_sexpr(sp).replace("    (symbol", "(symbol", 1)
        text = text.replace(f'(symbol {q(LIB + ":" + sp["name"])}', f'(symbol {q(sp["name"])}', 1)
        s.append(text)
    s.append(')')
    open(path, "w", encoding="utf-8").write("\n".join(s) + "\n")
    return len(specs)


# ---------------------------------------------------------------- 封装库
def footprint_lib(dirpath):
    os.makedirs(dirpath, exist_ok=True)
    pkgs = collections.OrderedDict()
    for c in B.M.C.values():
        if c["pkg"] not in pkgs:
            pkgs[c["pkg"]] = c
    written = 0
    for pkg, c in pkgs.items():
        nm = sanitize(pkg)
        bw, bh = c["body"]
        lines = [f'(footprint {q(nm)} (version 20240108) (generator "butler_build") '
                 f'(generator_version "8.0")', '  (layer "F.Cu")', '  (descr ' + q(c.get("desc", "")) + ')',
                 '  (attr smd)', '  (solder_mask_margin 0.05)']
        lines.append(f'  (fp_rect (start {round(-bw / 2, 3)} {round(-bh / 2, 3)}) '
                     f'(end {round(bw / 2, 3)} {round(bh / 2, 3)}) '
                     f'(stroke (width 0.12) (type solid)) (fill none) (layer "F.SilkS"))')
        lines.append(f'  (fp_rect (start {round(-bw / 2, 3)} {round(-bh / 2, 3)}) '
                     f'(end {round(bw / 2, 3)} {round(bh / 2, 3)}) '
                     f'(stroke (width 0.1) (type solid)) (fill none) (layer "F.Fab"))')
        lines.append(f'  (fp_text reference "REF**" (at 0 {round(-bh / 2 - 1.0, 3)}) (layer "F.SilkS") '
                     f'(effects (font (size 0.42 0.42) (thickness 0.07))))')
        lines.append(f'  (fp_text value {q(c["value"])} (at 0 {round(bh / 2 + 1.0, 3)}) (layer "F.Fab") '
                     f'(effects (font (size 0.42 0.42) (thickness 0.07))))')
        for p in c["pads"]:
            px, py = round(p["x"], 3), round(-p["y"], 3)   # 封装局部坐标 y 向下
            size = f'(size {round(p["w"], 3)} {round(p["h"], 3)})'
            if p["shape"] == "circ":
                lines.append(f'  (pad {q(p["n"])} smd circle (at {px} {py}) {size} '
                             f'(layers "F.Cu" "F.Paste" "F.Mask"))')
            else:
                rr = 0.25 if min(p["w"], p["h"]) > 0.5 else 0.2
                lines.append(f'  (pad {q(p["n"])} smd roundrect (at {px} {py}) {size} '
                             f'(roundrect_rratio {rr}) (layers "F.Cu" "F.Paste" "F.Mask"))')
        lines.append(')')
        open(os.path.join(dirpath, nm + ".kicad_mod"), "w", encoding="utf-8").write("\n".join(lines) + "\n")
        written += 1
    return written


# ---------------------------------------------------------------- BOM / 引脚映射
FUNC = {
    "3V3": "3.3V 主电源（L3 平面供给）", "GND": "地", "VBAT": "电池正极", "VBUS": "USB 5V 输入",
    "CHIP_PU": "芯片使能 / 上电复位", "BOOT_BTN": "BOOT 按键，下载模式", "KEY1": "按键 1", "KEY2": "按键 2",
    "USB_DM": "USB D−（MCU 侧）", "USB_DP": "USB D+（MCU 侧）",
    "USB_DM_S": "USB D−（插座侧，经 ESD）", "USB_DP_S": "USB D+（插座侧，经 ESD）",
    "CC1": "USB-C CC1 配置", "CC2": "USB-C CC2 配置",
    "IR_TX": "940nm 红外发射 RMT 输出（IO43，38kHz 载波）",
    "IR_RX": "38kHz 解调红外接收输入（IO44）",
    "IR_GATE": "AO3400A 栅极（100Ω 串联 + 100kΩ 下拉）",
    "IR_LED_A": "红外 LED 阳极，经 30Ω/0.5W 限流至 VBAT",
    "IR_LED_K": "红外 LED 阴极 / AO3400A 漏极",
    "IR_RX_VCC": "接收头 3.3V RC 滤波电源（100Ω + 4.7µF/100nF）",
    "I2C_SDA": "I²C 数据（IOX / 电量计 / IMU / PN532 0x24）", "I2C_SCL": "I²C 时钟（IO9，PN532 共享）",
    "I2S_BCLK": "I²S 位时钟", "I2S_WS": "I²S 声道选择（WS）",
    "I2S_SD_IN": "I²S 麦克风数据输入", "I2S_SD_OUT": "I²S 功放数据输出",
    "CAM_XCLK": "摄像头主时钟", "CAM_PCLK": "摄像头像素时钟", "CAM_HREF": "摄像头行同步",
    "CAM_VSYNC": "摄像头场同步", "CAM_PWDN": "摄像头掉电控制", "CAM_RST": "摄像头复位",
    "EMMC_CLK": "eMMC 时钟", "EMMC_CMD": "eMMC 命令", "EMMC_DS": "eMMC 数据选通",
    "EMMC_RST": "eMMC 复位（AW9523B P1_3，100kΩ 上拉）",
    "NFC_TX1": "PN532 TX1 至 EMC 低通", "NFC_TX2": "PN532 TX2 至 EMC 低通",
    "NFC_EMC1": "NFC EMC/匹配支路 1", "NFC_EMC2": "NFC EMC/匹配支路 2",
    "NFC_M1": "NFC 匹配/阻尼节点 1（整机 VNA 调谐）", "NFC_M2": "NFC 匹配/阻尼节点 2（整机 VNA 调谐）",
    "NFC_ANT_P": "外接 FPC 线圈馈点 1", "NFC_ANT_N": "外接 FPC 线圈馈点 2",
    "NFC_RX": "PN532 接收输入偏置网络", "NFC_VMID": "PN532 VMID 基准（100nF 去耦）",
    "NFC_DVDD": "PN532 内部 DVDD 稳压输出，仅接去耦", "NFC_SVDD": "PN532 Secure IC 电源输出，仅接去耦",
    "NFC_XTAL_IN": "PN532 27.12MHz 晶振输入", "NFC_XTAL_OUT": "PN532 27.12MHz 晶振输出",
    "PN532_RST": "PN532 复位（AW9523B P1_5，100kΩ 上拉）",
    "PN532_IRQ": "PN532 中断输入（AW9523B P1_6，10kΩ 上拉，轮询）",
    "SPK_P": "喇叭 +", "SPK_N": "喇叭 −", "MIC_P": "麦克风 +", "MIC_N": "麦克风 −",
    "CHG_STAT": "充电状态指示", "FUEL_ALRT": "电量计中断", "IMU_INT1": "IMU 中断 1（IO1）",
    "IMU_INT2": "IMU 中断 2（AW9523B P1_4 输入）", "NTC": "电池温度检测",
    "ILIM": "充电限流设定", "ISET": "充电电流设定", "VOS": "Buck 输出电压检测",
    "SW": "3A Buck 开关节点", "VSYS": "电源键自锁后的电池电源 / Buck 输入",
    "BUCK_SS": "TPS62132 软启动定时电容",
    "LED_R": "红色 LED", "LED_G": "绿色 LED",
    "LED_W1": "灯带白光 LED 1（AW9523B 恒流）", "LED_W2": "灯带白光 LED 2",
    "LED_W3": "灯带白光 LED 3",
    "PWR_KEY": "电源键检测（AW9523B P1_7，100kΩ 外部上拉）/ P-MOS 隔离控制",
    "PWR_HOLD": "电源自锁保持（IO3）", "PWR_GATE": "电源 P-MOS 栅极",
}
for i in range(8):
    FUNC[f"CAM_D{i}"] = f"摄像头 DVP 数据 D{i}"


def bom(path, per_ref_path):
    groups = collections.OrderedDict()
    rows = []
    for c in B.M.C.values():
        rows.append(dict(ref=c["ref"], value=c["value"], pkg=c["pkg"], side=c["side"],
                         desc=c.get("desc", ""), npins=len(c["pads"])))
        key = (c["value"], c["pkg"], c["side"])
        groups.setdefault(key, []).append(c["ref"])
    pkg_by_ref = {c["ref"]: c["pkg"] for c in B.M.C.values()}
    with open(path, "w", encoding="utf-8-sig") as f:
        f.write("序号,数量,型号/规格,封装,面,位号,备注\n")
        for i, ((val, pkg, side), refs) in enumerate(groups.items(), 1):
            note = next((c.get("desc", "") for c in B.M.C.values() if c["ref"] == refs[0]), "")
            f.write(f'{i},{len(refs)},{val},{pkg},{side},"{" ".join(refs)}",{note}\n')
    with open(per_ref_path, "w", encoding="utf-8-sig") as f:
        f.write("位号,型号/规格,封装,面,焊盘数,说明\n")
        for r in rows:
            f.write(f'{r["ref"]},{r["value"]},{r["pkg"]},{r["side"]},{r["npins"]},{r["desc"]}\n')
    return len(groups), len(rows)


def pinmap(path):
    with open(path, "w", encoding="utf-8-sig") as f:
        f.write("位号,型号,封装,引脚号,引脚名,网络,功能说明\n")
        n = 0
        for c in B.M.C.values():
            for p in c["pads"]:
                net = p["net"] or ""
                nm = p["name"] or (net if net else "NC")
                f.write(f'{c["ref"]},{c["value"]},{c["pkg"]},{p["n"]},{nm},{net},'
                        f'{FUNC.get(net, "")}\n')
                n += 1
    return n


# ---------------------------------------------------------------- 工程文件
def project_file(path, sheet_path, pcb_path):
    data = {
        "meta": {"filename": PROJECT + ".kicad_pro", "version": 1},
        "boards": [], "sheets": [[uid("sheet-root"), "Root"]],
        "libraries": {"pinned_footprint_libs": [LIB], "pinned_symbol_libs": [LIB]},
        "schematic": {"annotate_start_num": 0, "legacy": False},
        "pcb": {"page_layout_descr_file": ""},
        "net_settings": {
            "classes": [
                {"name": "Default", "clearance": 0.1, "track_width": 0.1, "via_diameter": 0.3,
                 "via_drill": 0.15, "microvia_diameter": 0.2, "microvia_drill": 0.1,
                 "wire_width": 6, "bus_width": 12, "diff_pair_width": 0.15,
                 "diff_pair_gap": 0.1, "dp_gap": 0.1},
                {"name": "RF50", "clearance": 0.1, "track_width": 0.2, "via_diameter": 0.3,
                 "via_drill": 0.15, "wire_width": 6, "bus_width": 12},
                {"name": "PWR", "clearance": 0.1, "track_width": 0.4, "via_diameter": 0.3,
                 "via_drill": 0.15, "wire_width": 6, "bus_width": 12},
            ],
            "meta": {"version": 3},
        },
        "text_variables": {},
    }
    open(path, "w", encoding="utf-8").write(json.dumps(data, ensure_ascii=False, indent=2) + "\n")


def main():
    pro_dir = OUT
    os.makedirs(pro_dir, exist_ok=True)
    sch_path = os.path.join(pro_dir, PROJECT + ".kicad_sch")
    info = schematic(sch_path)
    syms = symbol_lib(os.path.join(pro_dir, LIB + ".kicad_sym"))
    fps = footprint_lib(os.path.join(pro_dir, LIB + ".pretty"))
    project_file(os.path.join(pro_dir, PROJECT + ".kicad_pro"), sch_path, None)
    g1, g2 = bom(os.path.join(pro_dir, "BOM_物料清单.csv"), os.path.join(pro_dir, "BOM_逐位号.csv"))
    pn = pinmap(os.path.join(pro_dir, "引脚映射表.csv"))
    print(f"原理图 {info['paper']}：{info['symbols']} 器件 / {info['pins']} 引脚")
    print(f"符号库 {syms} 个符号，封装库 {fps} 个封装")
    print(f"BOM {g2} 行 / {g1} 组，引脚映射 {pn} 行")


if __name__ == "__main__":
    main()
