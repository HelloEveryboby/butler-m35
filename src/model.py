# -*- coding: utf-8 -*-
"""M35 主板的器件、封装与网表模型（mm，板左下角为原点，y 向上）"""
import math

BOARD = dict(w=35.0, h=35.0, r=1.5, t=0.8)
REV = "V2.1"          # 版本号唯一来源；Gerber/原理图/丝印都取这里

C = {}   # ref -> component


def comp(ref, value, pkg, body, cx, cy, rot=0, side="top", pads=None, silk=None, desc=""):
    C[ref] = dict(ref=ref, value=value, pkg=pkg, body=body, cx=cx, cy=cy, rot=rot,
                  side=side, pads=pads or [], silk=silk, desc=desc)
    return C[ref]


def P(n, x, y, w, h, net=None, name="", shape="rect"):
    return dict(n=str(n), x=x, y=y, w=w, h=h, net=net, name=name, shape=shape)


def perimeter(body, pitch, n_per_side, pad_long, pad_wide, start=1, names=None):
    """四边引脚，逆时针：底(左→右)、右(下→上)、顶(右→左)、左(上→下)"""
    out = []
    k = 0
    span = (n_per_side - 1) * pitch
    for side in range(4):
        for i in range(n_per_side):
            t = -span / 2 + i * pitch
            d = body / 2 - pad_long / 2 + 0.02
            if side == 0:      # bottom
                x, y, w, h = t, -d, pad_wide, pad_long
            elif side == 1:    # right
                x, y, w, h = d, t, pad_long, pad_wide
            elif side == 2:    # top
                x, y, w, h = -t, d, pad_wide, pad_long
            else:              # left
                x, y, w, h = -d, -t, pad_long, pad_wide
            nm = names[k] if names and k < len(names) else ""
            out.append(P(start + k, x, y, w, h, nm and nm[0], nm and nm[1], "rect"))
            k += 1
    return out


def grid_pads(nx, ny, pitch, dia, ball_names, skip=()):
    out = []
    ox = (nx - 1) * pitch / 2
    oy = (ny - 1) * pitch / 2
    k = 0
    for j in range(ny):
        for i in range(nx):
            if (i, j) in skip:
                continue
            name = ball_names[k] if k < len(ball_names) else ""
            out.append(P(ball_names[k][0] if ball_names else k + 1,
                         -ox + i * pitch, oy - j * pitch, dia, dia,
                         name[1] if name else None, name[2] if name else "", "circ"))
            k += 1
    return out


# ---------------------------------------------------------------- 主控 U1（官方模组及推荐焊盘）
# IO33/34 不引出；N16R8 的 IO35～37 已用于模组内 Octal PSRAM，严禁外用。
esp_pins = {
    1: ("GND", "GND"), 2: ("3V3", "3V3"), 3: ("CHIP_PU", "EN"),
    4: ("EMMC_D1", "IO4"), 5: ("I2S_SD_IN", "IO5"), 6: ("CAM_HREF", "IO6"),
    7: ("CAM_VSYNC", "IO7"), 8: ("EMMC_CMD", "IO15"), 9: ("I2S_BCLK", "IO16"),
    10: ("I2S_WS", "IO17"), 11: ("I2S_SD_OUT", "IO18"), 12: ("I2C_SDA", "IO8"),
    13: ("USB_DM", "IO19"), 14: ("USB_DP", "IO20"), 15: ("PWR_HOLD", "IO3"),
    16: (None, "IO46_NC"), 17: ("I2C_SCL", "IO9"), 18: ("CAM_XCLK", "IO10"),
    19: ("CAM_PCLK", "IO11"), 20: ("EMMC_D2", "IO12"), 21: ("EMMC_D3", "IO13"),
    22: ("EMMC_CLK", "IO14"), 23: ("CAM_D7", "IO21"), 24: ("CAM_D5", "IO47"),
    25: ("CAM_D6", "IO48"), 26: (None, "IO45_NC"), 27: ("BOOT_BTN", "IO0"),
    28: (None, "IO35_PSRAM_NC"), 29: (None, "IO36_PSRAM_NC"),
    30: (None, "IO37_PSRAM_NC"), 31: ("CAM_D0", "IO38"), 32: ("CAM_D1", "IO39"),
    33: ("CAM_D2", "IO40"), 34: ("CAM_D3", "IO41"), 35: ("CAM_D4", "IO42"),
    36: ("IR_RX", "IO44"), 37: ("IR_TX", "IO43"), 38: ("EMMC_D0", "IO2"),
    39: ("IMU_INT1", "IO1"), 40: ("GND", "GND"), 41: ("GND", "EPAD"),
}
pads = []
for n in range(1, 15):
    pads.append(P(n, -8.75, 5.26 - (n - 1) * 1.27, 1.5, 0.9))
for n in range(15, 27):
    pads.append(P(n, -6.985 + (n - 15) * 1.27, -12.5, 0.9, 1.5))
for n in range(27, 41):
    pads.append(P(n, 8.75, -11.25 + (n - 27) * 1.27, 1.5, 0.9))
pads.append(P(41, -1.5, -2.46, 3.9, 3.9))
for p in pads:
    net, nm = esp_pins[int(p["n"])]
    p["net"], p["name"] = net, nm
# 模组旋转 90°，集成天线从左侧板边外伸；板内净空见 place/zones/export。
comp("U1", "ESP32-S3-WROOM-1-N16R8", "ESP32-S3-WROOM-1", (18.0, 25.5), 9.5, 25.5, 90,
     pads=pads, desc="官方模组：16MB QIO Flash + 8MB Octal PSRAM，集成 2.4GHz 天线")

# ---------------------------------------------------------------- eMMC U3（真实 153-Ball 窗口框球阵）
# 依据 SMARTsemi KTMxGY1ASI01 Rev0.1（KLMBG1REWF-B04P 同族）：
#   14 列 × 14 行（行 A..P，跳过 I/O），0.50 mm 球距，球径 0.30 mm，
#   阵列 6.50 × 6.50 mm 居中于 11.5 × 13.0 mm 本体，中央是大盘空腔（窗口框球阵）。
#   焊盘取 0.22 mm NSMD：球间通道净宽 0.28 mm，正好容纳 0.10 mm 线 + 0.09 mm 间距，
#   因此框内球可以沿通道扇出，不需要盘中孔/HDI（原 13×13 去中心 5×5 的 144 焊盘是错的）。
EMMC_ROWS = "ABCDEFGHJKLMNP"          # 14 行（数据手册无 I / O 行）
EMMC_PRESENT = {                      # 每行存在的列号；逐格核对数据手册球位图，合计 153 球
    "A": range(1, 15), "B": range(1, 15), "C": range(1, 15),
    "D": (1, 2, 3, 4, 12, 13, 14),
    "E": (1, 2, 3, 5, 6, 7, 8, 9, 10, 12, 13, 14),
    "F": (1, 2, 3, 5, 10, 12, 13, 14),
    "G": (1, 2, 3, 5, 10, 12, 13, 14),
    "H": (1, 2, 3, 5, 10, 12, 13, 14),
    "J": (1, 2, 3, 5, 10, 12, 13, 14),
    "K": (1, 2, 3, 5, 6, 7, 8, 9, 10, 12, 13, 14),
    "L": (1, 2, 3, 12, 13, 14),
    "M": range(1, 15), "N": range(1, 15), "P": range(1, 15),
}
# 数据手册 Table 6 的 33 个有名球位；其余球位数据手册未定义，按 NC 悬空处理。
EMMC_BALL = {
    "A3": ("EMMC_D0", "DAT0"), "A4": ("EMMC_D1", "DAT1"), "A5": ("EMMC_D2", "DAT2"),
    "A6": ("GND", "VSS"),
    "B2": ("EMMC_D3", "DAT3"), "B3": ("", "DAT4"), "B4": ("", "DAT5"),
    "B5": ("", "DAT6"), "B6": ("", "DAT7"),
    "C2": ("EMMC_VDDI", "VDDi"), "C4": ("GND", "VSSQ"), "C6": ("3V3", "VCCQ"),
    "E6": ("3V3", "VCC"), "E7": ("GND", "VSS"),
    "F5": ("3V3", "VCC"),
    "G5": ("GND", "VSS"),
    "H5": ("", "DS"), "H10": ("GND", "VSS"),
    "J5": ("GND", "VSS"), "J10": ("3V3", "VCC"),
    "K5": ("EMMC_RST", "RSTN"), "K8": ("GND", "VSS"), "K9": ("3V3", "VCC"),
    "M4": ("3V3", "VCCQ"), "M5": ("EMMC_CMD", "CMD"), "M6": ("EMMC_CLK", "CLK"),
    "N2": ("GND", "VSSQ"), "N4": ("3V3", "VCCQ"), "N5": ("GND", "VSSQ"),
    "P3": ("3V3", "VCCQ"), "P4": ("GND", "VSSQ"), "P5": ("3V3", "VCCQ"), "P6": ("GND", "VSSQ"),
}
u3 = []
for _r, _row in enumerate(EMMC_ROWS):
    for _c in EMMC_PRESENT[_row]:
        _net, _nm = EMMC_BALL.get(f"{_row}{_c}", ("", ""))
        u3.append(P(f"{_row}{_c}", (_c - 7.5) * 0.5, (7.5 - (_r + 1)) * 0.5, 0.22, 0.22,
                    _net or None, _nm, "circ"))
comp("U3", "KLMBG1REWF-B04P", "BGA-153 11.5x13", (11.5, 13.0), 28.5, 21.5, 0, pads=u3,
     desc="32GB eMMC5.1；14×14 窗口框球阵 0.50mm 球距，4-bit HS-DDR 52MHz（DS 悬空）")

# ---------------------------------------------------------------- 摄像头 FPC J1
cam = ["GND", "I2C_SCL", "I2C_SDA", "CAM_D7", "CAM_D6", "CAM_D5", "CAM_D4", "CAM_D3",
       "CAM_D2", "CAM_D1", "CAM_D0", "CAM_PCLK_J", "CAM_VSYNC", "CAM_HREF", "CAM_PWDN",
       "CAM_RST", "CAM_XCLK_J", "3V3", "3V3", "GND", "GND", "GND", "GND", "GND"]
j1 = [P(i + 1, -5.75 + i * 0.5, 0, 0.30, 1.0, cam[i]) for i in range(24)]
j1 += [P("MP1", -6.9, 0, 0.9, 1.6, "GND"), P("MP2", 6.9, 0, 0.9, 1.6, "GND")]
comp("J1", "FH12-24S-0.5SH", "FPC-24P 0.5mm", (13.5, 4.5), 3.0, 8.0, 90, pads=j1,
     desc="OV2640 模组排线")

# ---------------------------------------------------------------- 麦克风 U4
comp("U4", "ICS-43434", "LGA 3.5x2.65", (3.5, 2.65), 32.3, 13.4, 0,
     pads=[P(1, -1.25, -0.85, 0.4, 0.4, "3V3", "VDD", "circ"),
           P(2, -0.75, -0.85, 0.4, 0.4, "GND", "GND", "circ"),
           P(3, 0, -0.85, 0.4, 0.4, "I2S_BCLK", "SCK", "circ"),
           P(4, 0.75, -0.85, 0.4, 0.4, "I2S_WS", "WS", "circ"),
           P(5, 1.25, -0.85, 0.4, 0.4, "I2S_SD_IN", "SD", "circ"),
           P(6, -1.25, 0.85, 0.4, 0.4, "GND", "GND", "circ"),
           P(7, 0, 0.85, 0.4, 0.4, "GND", "L/R", "circ"),
           P(8, 1.25, 0.85, 0.4, 0.4, "GND", "GND", "circ")],
     desc="I2S 24bit 数字麦克风")

# ---------------------------------------------------------------- 功放 U5
amp_pins = {1: ("GND", "GND"), 2: ("GND", "SD_MODE"), 3: ("GND", "GAIN"),
            4: ("I2S_WS", "LRC"), 5: ("I2S_BCLK", "BCLK"), 6: ("I2S_SD_OUT", "DIN"),
            7: ("VBAT", "VDD"), 8: ("GND", "GND"), 9: ("SPK_P", "OUTP"),
            10: ("SPK_N", "OUTN"), 11: ("GND", "GND"), 12: ("GND", "GND"),
            13: ("GND", "GND"), 14: ("GND", "GND"), 15: ("GND", "GND"), 16: ("GND", "GND")}
u5 = perimeter(3.0, 0.5, 4, 0.45, 0.22, start=1)
for p in u5:
    net, nm = amp_pins.get(int(p["n"]), ("GND", ""))
    p["net"], p["name"] = net, nm
u5.append(P(17, 0, 0, 1.7, 1.7, "GND", "EP"))
comp("U5", "MAX98357AETE+T", "TQFN-16 3x3", (3.0, 3.0), 26.2, 13.2, 0, pads=u5,
     desc="I2S 3.2W 数字功放")

# ---------------------------------------------------------------- IO 扩展 U6
aw = {1: ("I2C_SDA", "SDA"), 2: ("I2C_SCL", "SCL"), 3: (None, "INTN_NC"),
      4: ("3V3", "RSTN"), 5: ("GND", "ADDR"), 6: ("3V3", "VCC"),
      7: ("KEY1", "P0_0"), 8: ("GND", "P0_1"), 9: ("LED_R", "P0_2"),
      10: ("LED_G", "P0_3"), 11: ("CAM_PWDN", "P0_4"), 12: ("CAM_RST", "P0_5"),
      13: ("CHG_STAT", "P0_6"), 14: ("FUEL_ALRT", "P0_7"),
      15: ("LED_W1", "P1_0"), 16: ("LED_W2", "P1_1"), 17: ("LED_W3", "P1_2"),
      18: ("EMMC_RST", "P1_3"), 19: ("IMU_INT2", "P1_4"),
      20: ("PN532_RST", "P1_5"), 21: ("PN532_IRQ", "P1_6"),
      22: ("PWR_KEY", "P1_7"), 23: ("GND", "GND"), 24: ("GND", "GND")}
u6 = perimeter(4.0, 0.5, 6, 0.5, 0.25, start=1)
for p in u6:
    net, nm = aw.get(int(p["n"]), ("GND", "P1_x"))
    p["net"], p["name"] = net, nm
u6.append(P(25, 0, 0, 2.6, 2.6, "GND", "EP"))
comp("U6", "AW9523B", "QFN-24 4x4", (4.0, 4.0), 19.0, 13.5, 0, pads=u6,
     desc="16 路 PWM/GPIO，I2C")

# ---------------------------------------------------------------- IMU U7
comp("U7", "LIS2DW12", "LGA-12 2x2", (2.0, 2.0), 22.2, 12.0, 0,
     pads=[P(1, -0.75, -0.5, 0.35, 0.5, "GND"),
           P(2, -0.25, -0.5, 0.35, 0.5, "I2C_SDA"),
           P(3, 0.25, -0.5, 0.35, 0.5, "I2C_SCL"),
           P(4, 0.75, -0.5, 0.35, 0.5, "3V3"),
           P(5, 0.75, 0.5, 0.35, 0.5, "IMU_INT1"),
           P(6, 0.25, 0.5, 0.35, 0.5, "IMU_INT2"),
           P(7, -0.25, 0.5, 0.35, 0.5, "3V3"),
           P(8, -0.75, 0.5, 0.35, 0.5, "GND")],
     desc="3 轴加速度计 1.6µA")

# ---------------------------------------------------------------- 充电 U8
comp("U8", "BQ25100", "WCSP-9 1.6x2.1", (1.6, 2.1), 9.5, 8.0, 0,
     pads=[P(1, -0.5, 0.6, 0.28, 0.28, "VBUS", "IN", "circ"),
           P(2, 0.5, 0.6, 0.28, 0.28, "VBAT", "OUT", "circ"),
           P(3, -0.5, 0, 0.28, 0.28, "ISET", "ISET", "circ"),
           P(4, 0.5, 0, 0.28, 0.28, "NTC", "TS", "circ"),
           P(5, -0.5, -0.6, 0.28, 0.28, "CHG_STAT", "PG", "circ"),
           P(6, 0.5, -0.6, 0.28, 0.28, "GND", "VSS", "circ"),
           P(7, 0, 0.9, 0.28, 0.28, "VBUS", "CE", "circ"),
           P(8, 0, -0.9, 0.28, 0.28, "ILIM", "ILIM", "circ"),
           P(9, 0, 0.3, 0.28, 0.28, "GND", "VSS", "circ")],
     desc="250mA 线性充电（ISET 2.2k），带 NTC；原标注 500mA 超出器件上限")

# ---------------------------------------------------------------- 3A 主降压 U10
buck = {1: ("SW", "SW"), 2: ("SW", "SW"), 3: ("SW", "SW"), 4: (None, "PG_NC"),
        5: ("GND", "FB_FIXED"), 6: ("GND", "AGND"), 7: ("3V3", "FSW_1P25M"),
        8: ("GND", "DEF_NOM"), 9: ("BUCK_SS", "SS/TR"), 10: ("VSYS", "AVIN"),
        11: ("VSYS", "PVIN"), 12: ("VSYS", "PVIN"), 13: ("VSYS", "EN"),
        14: ("3V3", "VOS"), 15: ("GND", "PGND"), 16: ("GND", "PGND")}
u10 = perimeter(3.0, 0.5, 4, 0.45, 0.22, start=1)
for p in u10:
    net, nm = buck[int(p["n"])]
    p["net"], p["name"] = net, nm
u10.append(P(17, 0, 0, 1.7, 1.7, "GND", "EP"))
comp("U10", "TPS62132RGTR", "VQFN-16 3x3", (3.0, 3.0), 6.9, 10.8, 0, pads=u10,
     desc="固定 3.3V/3A 同步 Buck，满足 Wi-Fi+eMMC+NFC+IR 并发")

# ---------------------------------------------------------------- 电量计 U9
comp("U9", "MAX17048", "TDFN-8 2x2", (2.0, 2.0), 17.0, 10.2, 0,
     pads=[P(1, -0.6, 0.4, 0.4, 0.35, "3V3", "VDD"),
           P(2, 0, 0.4, 0.4, 0.35, "GND", "GND"),
           P(3, 0.6, 0.4, 0.4, 0.35, "I2C_SDA", "SDA"),
           P(4, 0.6, -0.4, 0.4, 0.35, "I2C_SCL", "SCL"),
           P(5, 0, -0.4, 0.4, 0.35, "FUEL_ALRT", "ALRT"),
           P(6, -0.6, -0.4, 0.4, 0.35, "VBAT", "CELL"),
           P(7, -0.35, 0, 0.3, 0.3, "GND"), P(8, 0.35, 0, 0.3, 0.3, "GND")],
     desc="I2C 电量计")

# ---------------------------------------------------------------- ESD U11
comp("U11", "USBLC6-2SC6", "SOT-23-6", (3.0, 1.75), 6.8, 2.6, 0,
     pads=[P(1, -1.0, -0.65, 0.6, 0.4, "USB_DM_S"), P(2, 0, -0.65, 0.6, 0.4, "GND"),
           P(3, 1.0, -0.65, 0.6, 0.4, "USB_DP_S"),
           P(4, 1.0, 0.65, 0.6, 0.4, "USB_DP_S"), P(5, 0, 0.65, 0.6, 0.4, "VBUS"),
           P(6, -1.0, 0.65, 0.6, 0.4, "USB_DM_S")],
     desc="USB D± ESD")

# ---------------------------------------------------------------- USB-C J2
j2 = []
usbc_map = ["GND", "VBUS", "VBUS", "GND", "CC1", "USB_DP_S", "USB_DM_S", "GND",
            "USB_DM_S", "USB_DP_S", "CC2", "GND", "VBUS", "VBUS", "GND", "GND"]
for i in range(16):
    j2.append(P(i + 1, -3.75 + i * 0.5, -1.9, 0.30, 1.2, usbc_map[i]))
j2 += [P("SH1", -4.2, 2.2, 1.0, 2.0, "GND"), P("SH2", 4.2, 2.2, 1.0, 2.0, "GND")]
comp("J2", "USB-C 16P", "USB-C 母座", (8.94, 7.35), 19.0, 5.2, 0, pads=j2,
     desc="充电 + USB2.0 + 烧录")

# ---------------------------------------------------------------- 电池 J3
comp("J3", "JST-SH 1.25 2P", "SMD 4.2x2.8", (4.2, 2.8), 11.5, 3.0, 0,
     pads=[P(1, -0.62, -0.7, 0.7, 1.2, "VBAT"), P(2, 0.62, -0.7, 0.7, 1.2, "GND"),
           P("MP1", -1.9, 0.3, 1.0, 2.0, "GND"), P("MP2", 1.9, 0.3, 1.0, 2.0, "GND")],
     desc="电池座，带 NTC")

# ---------------------------------------------------------------- 按键 / LED / 电感 / 喇叭
comp("SW1", "TACT-SIDE 3.5x2.7", "TACT-SIDE 3.5x2.7", (3.5, 2.7), 32.9, 33.0, 0,
     pads=[P(1, -1.0, 0, 1.0, 1.2, "KEY1"), P(2, 1.0, 0, 1.0, 1.2, "GND")],
     desc="主按键（右侧按，贴右壁）")
comp("SW2", "TACT-SIDE 3.5x2.7", "TACT-SIDE 3.5x2.7", (3.5, 2.7), 32.9, 30.0, 0,
     pads=[P(1, -1.0, 0, 1.0, 1.2, "PWR_KEY"), P(2, 1.0, 0, 1.0, 1.2, "GND")],
     desc="电源键（P-MOS 自锁 + AW9523B P1_7 外部上拉检测）")
comp("D1", "双色 LED 0402", "0402-4P", (1.0, 1.0), 21.0, 10.2, 0,
     pads=[P(1, -0.55, -0.35, 0.5, 0.45, "LED_R"), P(2, -0.55, 0.35, 0.5, 0.45, "GND"),
           P(3, 0.55, 0.35, 0.5, 0.45, "LED_G"), P(4, 0.55, -0.35, 0.5, 0.45, "GND")],
     desc="红/绿 状态灯（灯带中段）")
for _ref, _x, _y, _rot, _net in (("D2", 9.0, 11.0, 90, "LED_W1"),
                                 ("D3", 19.0, 10.2, 0, "LED_W2"),
                                 ("D4", 27.0, 10.2, 0, "LED_W3")):
    comp(_ref, "白光 LED 0402", "0402", (1.0, 0.5), _x, _y, _rot,
         pads=[P(1, -0.45, 0, 0.5, 0.6, "3V3"), P(2, 0.45, 0, 0.5, 0.6, _net)],
         desc="灯带白光 LED（AW9523B P1 恒流下沉）")
comp("L1", "XFL4020-222MEB", "4x4 功率电感", (4.0, 4.0), 7.3, 14.4, 0,
     pads=[P(1, -1.4, 0, 1.2, 2.6, "SW"), P(2, 1.4, 0, 1.2, 2.6, "3V3")],
     desc="2.2uH/3.8A 屏蔽功率电感")
comp("SPK", "8Ω/1W", "PAD 2P", (4.0, 2.0), 32.2, 9.4, 0,
     pads=[P(1, -1.2, 0, 1.2, 1.2, "SPK_P"), P(2, 1.2, 0, 1.2, 1.2, "SPK_N")], desc="扬声器焊盘")

# ---------------------------------------------------------------- 阻容
def R0402(ref, val, x, y, rot, n1, n2, kind="R"):
    comp(ref, val, "0402", (1.0, 0.5), x, y, rot,
         pads=[P(1, -0.45, 0, 0.5, 0.6, n1), P(2, 0.45, 0, 0.5, 0.6, n2)])


def C0402(ref, val, x, y, rot, n1, n2):
    R0402(ref, val, x, y, rot, n1, n2, "C")


R0402("R1", "4.7k", 21.0, 20.2, 0, "3V3", "I2C_SDA")
R0402("R2", "4.7k", 21.0, 19.0, 0, "3V3", "I2C_SCL")
R0402("R3", "10k", 16.6, 18.4, 90, "3V3", "EMMC_CMD")
R0402("R4", "10k", 16.6, 17.4, 90, "3V3", "EMMC_D0")
R0402("R5", "10k", 16.6, 16.4, 90, "3V3", "EMMC_D1")
R0402("R6", "10k", 22.0, 15.4, 0, "3V3", "BOOT_BTN")
R0402("R7", "1k", 16.4, 14.6, 0, "LED_R", "3V3")
R0402("R8", "1k", 18.4, 14.6, 0, "LED_G", "3V3")
R0402("R9", "22R", 13.6, 8.6, 90, "USB_DP_S", "USB_DP")
R0402("R10", "22R", 12.4, 8.6, 90, "USB_DM_S", "USB_DM")
R0402("R11", "33R", 17.6, 29.6, 0, "CAM_XCLK_J", "CAM_XCLK")
R0402("R12", "22R", 18.6, 30.4, 0, "CAM_PCLK_J", "CAM_PCLK")
R0402("R13", "2.2k", 3.2, 17.6, 90, "ISET", "GND")
R0402("R14", "10k", 3.2, 12.0, 90, "ILIM", "GND")
R0402("R15", "10k", 6.6, 18.4, 0, "3V3", "NTC")
R0402("R16", "10k", 6.6, 17.0, 0, "NTC", "GND")
R0402("R17", "5.1k", 8.6, 8.6, 0, "CC1", "GND")   # UFP 侧 CC1 必须 5.1k 下拉，原 100k 接 VBUS 是错的
R0402("R18", "5.1k", 11.4, 7.2, 0, "CC2", "GND")
R0402("R19", "10k", 2.4, 26.4, 0, "CHIP_PU", "3V3")
C0402("C1", "1uF", 4.9, 18.4, 0, "VBAT", "GND")
C0402("C2", "1uF", 3.6, 15.0, 0, "VBUS", "GND")
C0402("C3", "22uF", 6.2, 15.4, 0, "VBAT", "GND")
C0402("C4", "22uF", 6.2, 12.8, 0, "3V3", "GND")
C0402("C5", "100nF", 6.2, 11.4, 0, "3V3", "GND")
C0402("C6", "100nF", 10.4, 25.6, 0, "3V3", "GND")
C0402("C7", "100nF", 10.4, 24.4, 0, "3V3", "GND")
C0402("C8", "1uF", 16.4, 25.6, 0, "3V3", "GND")
C0402("C9", "100nF", 18.2, 25.6, 0, "3V3", "GND")
C0402("C10", "100nF", 20.6, 26.4, 0, "3V3", "GND")
C0402("C11", "1uF", 20.6, 25.2, 0, "3V3", "GND")
C0402("C12", "2.2uF", 26.2, 16.2, 0, "VBAT", "GND")
C0402("C13", "100nF", 28.2, 16.2, 0, "VBAT", "GND")
C0402("C14", "1uF", 32.3, 15.6, 0, "3V3", "GND")
C0402("C15", "100nF", 30.0, 15.6, 0, "3V3", "GND")
C0402("C16", "1uF", 20.4, 15.4, 0, "3V3", "GND")
C0402("C17", "100nF", 19.0, 15.4, 0, "3V3", "GND")
C0402("C18", "10uF", 34.0, 12.2, 90, "3V3", "GND")
C0402("C19", "1uF", 26.2, 10.6, 0, "3V3", "GND")
C0402("C20", "100nF", 26.2, 9.2, 0, "3V3", "GND")
C0402("C21", "1uF", 23.2, 26.2, 0, "3V3", "GND")
C0402("C22", "100nF", 23.2, 27.4, 0, "3V3", "GND")
C0402("C48", "1uF", 24.2, 18.0, 0, "EMMC_VDDI", "GND")   # VDDi 内部稳压输出退耦，必须独立成网

# 测试点
for i, (nm, x, y) in enumerate([("TP1", 24.0, 1.1), ("TP2", 25.4, 1.1), ("TP3", 14.0, 1.1),
                                ("TP4", 28.2, 1.1)]):
    comp(nm, "TP", "TP 1.0", (1.0, 1.0), x, y, 0,
         pads=[P(1, 0, 0, 1.0, 1.0, ["3V3", "GND", "VBAT", "IR_TX"][i], "", "circ")],
         desc="测试点")


# ---------------------------------------------------------------- 电源键补丁（V1.2）
comp("Q1", "AO3401A", "SOT-23", (2.9, 1.3), 7.5, 5.5, 0,
     pads=[P(1, -0.95, -0.6, 0.6, 0.7, "PWR_GATE", "G"),
           P(2, 0.95, -0.6, 0.6, 0.7, "VBAT", "S"),
           P(3, 0, 0.6, 0.6, 0.7, "VSYS", "D")], desc="P-MOS 高侧开关（电源键）")
R0402("R30", "100k", 6.4, 2.0, 0, "VBAT", "PWR_GATE")
# R31 在 V1.3 换成隔离二极管 D5：阳极栅极、阴极 PWR_KEY，内部上拉可检测按键
comp("D5", "开关二极管 0402", "0402", (1.0, 0.5), 6.4, 4.0, 0,
     pads=[P(1, -0.45, 0, 0.5, 0.6, "PWR_GATE", "A"), P(2, 0.45, 0, 0.5, 0.6, "PWR_KEY", "K")],
     desc="电源键隔离二极管（阳极栅极 / 阴极 PWR_KEY）")
# 自锁回路修正：GPIO3 只能到 3.3V，直接接栅极时 Vgs 永远到不了 0（关不断），
# 且栅极 4.2V 会反灌到 IO。串一颗二极管：GPIO 拉低时把栅极拉下来自锁，
# GPIO 置高/高阻时二极管截止，栅极由 R30 拉回 VBAT 真正断电。
R0402("R32", "10k", 6.4, 5.0, 0, "PWR_GATE", "PWR_B")
comp("D7", "开关二极管 0402", "0402", (1.0, 0.5), 6.4, 6.4, 0,
     pads=[P(1, -0.45, 0, 0.5, 0.6, "PWR_B", "A"),
           P(2, 0.45, 0, 0.5, 0.6, "PWR_HOLD", "K")],
     desc="自锁二极管：阳极栅极侧，阴极 GPIO3")
R0402("R36", "100k", 22.8, 18.4, 0, "3V3", "EMMC_RST")
R0402("R37", "100k", 22.8, 17.2, 0, "3V3", "PWR_KEY")
C0402("C25", "10uF", 6.0, 8.5, 0, "VSYS", "GND")
C0402("C26", "1uF", 2.4, 28.6, 0, "CHIP_PU", "GND")
comp("TP5", "TP", "TP 1.0", (1.0, 1.0), 2.0, 16.0, 0,
     pads=[P(1, 0, 0, 1.0, 1.0, "BOOT_BTN", "", "circ")], desc="BOOT 测试点（IO0，位于模组净空外）")


# ---------------------------------------------------------------- PN532 NFC 前端（I2C 7-bit 地址 0x24）
pn = {
    1: ("GND", "DVSS"), 2: (None, "LOADMOD_NC"), 3: ("GND", "TVSS1"),
    4: ("NFC_TX1", "TX1"), 5: ("3V3", "TVDD"), 6: ("NFC_TX2", "TX2"),
    7: ("GND", "TVSS2"), 8: ("3V3", "AVDD"), 9: ("NFC_VMID", "VMID"),
    10: ("NFC_RX", "RX"), 11: ("GND", "AVSS"), 12: (None, "AUX1_NC"),
    13: (None, "AUX2_NC"), 14: ("NFC_XTAL_IN", "OSCIN"),
    15: ("NFC_XTAL_OUT", "OSCOUT"), 16: ("3V3", "I0_I2C"), 17: ("GND", "I1_I2C"),
    18: ("GND", "TESTEN"), 19: (None, "P35_NC"), 20: (None, "NC"),
    21: (None, "NC"), 22: (None, "NC"), 23: ("3V3", "PVDD"),
    24: (None, "P30_NC"), 25: ("PN532_IRQ", "P70_IRQ"), 26: (None, "RSTOUT_NC"),
    27: ("I2C_SCL", "P50_SCL"), 28: ("I2C_SDA", "SDA"), 29: (None, "MISO_NC"),
    30: (None, "SCK_NC"), 31: (None, "P31_NC"), 32: (None, "P32_INT0_NC"),
    33: (None, "P33_INT1_NC"), 34: (None, "P34_NC"), 35: (None, "SIGOUT_NC"),
    36: ("GND", "SIGIN"), 37: ("NFC_SVDD", "SVDD"), 38: ("PN532_RST", "RSTPD_N"),
    39: ("NFC_DVDD", "DVDD"), 40: ("3V3", "VBAT"),
}
u12 = perimeter(6.0, 0.5, 10, 0.5, 0.25, start=1)
for p in u12:
    net, nm = pn[int(p["n"])]
    p["net"], p["name"] = net, nm
u12.append(P(41, 0, 0, 4.4, 4.4, "GND", "EP"))
comp("U12", "PN5321A3HN/C106", "HVQFN-40 6x6", (6.0, 6.0), 12.5, 12.3, 0, pads=u12,
     desc="NFC 控制器，I2C=IO8/IO9，7-bit 地址 0x24")
comp("Y2", "27.12MHz ±10ppm", "3225", (3.2, 2.5), 12.5, 7.5, 0,
     pads=[P(1, -1.1, 0, 0.9, 1.0, "NFC_XTAL_IN"), P(2, 1.1, 0, 0.9, 1.0, "NFC_XTAL_OUT"),
           P(3, 0, -0.85, 0.8, 0.9, "GND"), P(4, 0, 0.85, 0.8, 0.9, "GND")],
     desc="PN532 27.12MHz 晶振")
C0402("C23", "22pF C0G", 16.25, 11.55, 0, "NFC_XTAL_IN", "GND")
C0402("C24", "22pF C0G", 16.25, 12.45, 0, "NFC_XTAL_OUT", "GND")

# 560nH + 220pF EMC 低通；C1/C2/RQ 仅为整机、电池、外壳装配后的 VNA 调谐初值。
for _ref, _x, _net1, _net2 in (("L3", 25.0, "NFC_TX1", "NFC_EMC1"),
                               ("L4", 27.0, "NFC_TX2", "NFC_EMC2")):
    comp(_ref, "560nH", "0402", (1.0, 0.5), _x, 7.2, 0,
         pads=[P(1, -0.45, 0, 0.5, 0.6, _net1), P(2, 0.45, 0, 0.5, 0.6, _net2)],
         desc="PN532 13.56MHz EMC 低通电感")
C0402("C29", "220pF C0G", 25.0, 6.0, 90, "NFC_EMC1", "GND")
C0402("C30", "220pF C0G", 27.0, 6.0, 90, "NFC_EMC2", "GND")
C0402("C31", "68pF VNA初值", 29.0, 7.2, 0, "NFC_EMC1", "NFC_M1")
C0402("C32", "68pF VNA初值", 31.0, 7.2, 0, "NFC_EMC2", "NFC_M2")
C0402("C33", "27pF VNA初值", 29.0, 6.0, 90, "NFC_M1", "GND")
C0402("C34", "27pF VNA初值", 31.0, 6.0, 90, "NFC_M2", "GND")
R0402("R47", "2.2R VNA初值", 33.0, 7.2, 90, "NFC_M1", "NFC_ANT_P")
R0402("R48", "2.2R VNA初值", 33.0, 5.5, 90, "NFC_M2", "NFC_ANT_N")
comp("J4", "NFC-FPC 28x28+铁氧体", "FPC-4P 1.0mm", (6.0, 3.0), 27.0, 4.0, 0,
     pads=[P(1, -1.5, 0, 0.6, 1.4, "NFC_ANT_P"), P(2, -0.5, 0, 0.6, 1.4, "NFC_ANT_N"),
           P(3, 0.5, 0, 0.6, 1.4, "GND"), P(4, 1.5, 0, 0.6, 1.4, "GND")],
     desc="外接约 28×28mm FPC 线圈及 0.1mm 铁氧体；匹配值须整机 VNA 调谐")
C0402("C28", "1nF C0G", 17.0, 8.0, 0, "NFC_ANT_P", "NFC_RX")
R0402("R45", "1k", 18.2, 8.0, 0, "NFC_RX", "GND")
R0402("R46", "2.7k", 19.4, 8.0, 0, "NFC_RX", "NFC_VMID")
C0402("C27", "100nF", 20.6, 8.0, 0, "NFC_VMID", "GND")

# PN532 各电源域就地退耦；DVDD 是内部稳压输出，不与 3V3 短接。
C0402("C35", "4.7uF", 12.0, 15.65, 0, "NFC_DVDD", "GND")
C0402("C36", "100nF", 13.5, 15.65, 0, "NFC_DVDD", "GND")
C0402("C37", "100nF", 10.0, 15.4, 0, "3V3", "GND")
C0402("C38", "4.7uF", 11.4, 17.0, 0, "3V3", "GND")
C0402("C39", "100nF", 12.6, 17.0, 0, "3V3", "GND")
C0402("C40", "100nF", 13.8, 17.0, 0, "3V3", "GND")
C0402("C41", "100nF", 10.5, 15.65, 0, "NFC_SVDD", "GND")
C0402("C46", "4.7uF", 16.2, 17.0, 0, "3V3", "GND")
C0402("C47", "100nF", 17.4, 17.0, 0, "3V3", "GND")
R0402("R38", "100k", 21.0, 16.4, 0, "3V3", "PN532_RST")
R0402("R39", "10k", 22.2, 16.4, 0, "3V3", "PN532_IRQ")

# ---------------------------------------------------------------- 940nm 红外发射与 38kHz 接收
comp("D6", "VSMY1850 940nm", "0805", (2.0, 1.25), 29.5, 32.5, 0,
     pads=[P(1, -0.85, 0, 0.9, 1.1, "IR_LED_A"), P(2, 0.85, 0, 0.9, 1.1, "IR_LED_K")],
     desc="940nm 红外发射管，峰值约 100mA")
comp("Q2", "AO3400A", "SOT-23", (2.9, 1.3), 29.1, 12.5, 90,
     pads=[P(1, -0.95, -0.6, 0.6, 0.7, "IR_GATE", "G"),
           P(2, 0.95, -0.6, 0.6, 0.7, "GND", "S"),
           P(3, 0, 0.6, 0.6, 0.7, "IR_LED_K", "D")], desc="IR LED N-MOS 低边驱动")
R0402("R40", "100R", 27.0, 12.0, 0, "IR_TX", "IR_GATE")
R0402("R41", "100k", 27.0, 13.2, 0, "IR_GATE", "GND")
comp("R42", "30R 0.5W", "1206", (3.2, 1.6), 28.8, 34.1, 0,
     pads=[P(1, -1.4, 0, 0.9, 1.4, "VBAT"), P(2, 1.4, 0, 0.9, 1.4, "IR_LED_A")],
     desc="按 4.35V 最高电池、Vf≈1.35V 设计，限制 IR 峰值约 100mA")
comp("U13", "TSOP75338WTR", "SMD IR 5x4", (5.0, 4.0), 25.5, 30.5, 0,
     pads=[P(1, -1.5, -1.4, 0.8, 1.0, "IR_RX", "OUT"),
           P(2, 0, -1.4, 0.8, 1.0, "GND", "GND"),
           P(3, 1.5, -1.4, 0.8, 1.0, "IR_RX_VCC", "VS")],
     desc="3.3V、38kHz 解调接收头，顶视 SMD")
R0402("R43", "100R", 22.0, 28.6, 0, "3V3", "IR_RX_VCC")
R0402("R44", "10k", 23.4, 28.6, 0, "3V3", "IR_RX")
C0402("C42", "4.7uF", 24.8, 28.0, 0, "IR_RX_VCC", "GND")
C0402("C43", "100nF", 26.2, 28.0, 0, "IR_RX_VCC", "GND")

# TPS62132 固定 3.3V 版本的补偿与输入退耦。
C0402("C44", "3.3nF", 6.8, 7.4, 0, "BUCK_SS", "GND")
C0402("C45", "100nF", 7.6, 8.5, 0, "VSYS", "GND")


def netlist():
    nets = {}
    for c in C.values():
        for p in c["pads"]:
            if p["net"]:
                nets.setdefault(p["net"], []).append((c["ref"], p["n"]))
    return nets


if __name__ == "__main__":
    nets = netlist()
    print("器件", len(C), "焊盘", sum(len(c["pads"]) for c in C.values()), "网络", len(nets))
    big = sorted(nets.items(), key=lambda kv: -len(kv[1]))[:8]
    for k, v in big:
        print(k, len(v))
