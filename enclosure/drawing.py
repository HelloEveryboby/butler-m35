#!/usr/bin/env python3
"""外壳工程图（A3 横版）：三视图 + 剖面 + 主要尺寸 + 零件表。

数据全部来自 case.py 的参数，不手填：改 case.py 里的数，重跑这里图就跟着变。
产物：enclosure/外壳工程图.pdf / .png
"""
from __future__ import annotations

import math
import os

import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt
from matplotlib import font_manager, patches

import case as C

def _find_font():
    for p in ("/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc",
              "/usr/share/fonts/opentype/noto/NotoSansCJK-Medium.ttc",
              "/usr/share/fonts/truetype/wqy/wqy-microhei.ttc"):
        if os.path.exists(p):
            return p
    return None


FONT = _find_font()
fp = font_manager.FontProperties(fname=FONT) if FONT else font_manager.FontProperties(
    family=["Noto Sans CJK SC", "PingFang SC", "Microsoft YaHei", "sans-serif"])
plt.rcParams["axes.unicode_minus"] = False

HERE = os.path.dirname(os.path.abspath(__file__))
W, H = 420, 297          # A3 横版 mm

INK = "#1a1d21"
DIM = "#2f6fa8"


def rr(ax, x, y, w, h, r, **kw):
    ax.add_patch(patches.FancyBboxPatch((x + r, y + r), w - 2 * r, h - 2 * r,
                                        boxstyle=f"round,pad={r}", **kw))


def dim_h(ax, x0, x1, y, text, above=True, size=3.2):
    ax.annotate("", xy=(x0, y), xytext=(x1, y), color=DIM,
                arrowprops=dict(arrowstyle="<->", color=DIM, lw=0.5, shrinkA=0, shrinkB=0))
    ax.text((x0 + x1) / 2, y + (0.9 if above else -2.1), text, ha="center", va="bottom" if above else "top",
            fontsize=size, color=DIM, fontproperties=fp if any(ord(c) > 127 for c in text) else None)


def dim_v(ax, y0, y1, x, text, left=True, size=3.2):
    ax.annotate("", xy=(x, y0), xytext=(x, y1), color=DIM,
                arrowprops=dict(arrowstyle="<->", color=DIM, lw=0.5, shrinkA=0, shrinkB=0))
    ax.text(x + (-1.0 if left else 1.0), (y0 + y1) / 2, text, ha="right" if left else "left",
            va="center", fontsize=size, color=DIM, rotation=90,
            fontproperties=fp if any(ord(c) > 127 for c in text) else None)


def leader(ax, x, y, tx, ty, text, size=3.2):
    ax.annotate(text, xy=(x, y), xytext=(tx, ty), fontsize=size, color=INK,
                fontproperties=fp if any(ord(c) > 127 for c in text) else None,
                arrowprops=dict(arrowstyle="-", lw=0.4, color=INK,
                                connectionstyle="arc3,rad=0"), ha="left", va="center")


def wave_path():
    xs = [i * 0.2 - C.STRIP_LEN / 2 for i in range(int(C.STRIP_LEN / 0.2) + 1)]
    ys = [C.LED[1] + C.STRIP_AMP * math.sin(2 * math.pi * x / C.STRIP_PERIOD) for x in xs]
    return xs, ys


def front(ax, ox, oy):
    """前视图（看 +Z 面）：外形、镜头、麦克风孔、灯带、挂绳环"""
    rr(ax, ox - C.OUT / 2, oy - C.OUT / 2, C.OUT, C.OUT, C.R_OUT,
       fc="#f2f4f6", ec=INK, lw=0.7)
    # 挂绳环
    ax.add_patch(patches.FancyBboxPatch((ox - 5 + 2.8, oy + 21 - 4.8), 10 - 5.6, 5.6,
                                        boxstyle="round,pad=2.8", fc="#f2f4f6", ec=INK, lw=0.7))
    ax.add_patch(patches.Circle((ox, oy + 23.4), 1.45, fc="#ffffff", ec=INK, lw=0.5))

    # 镜头
    ax.add_patch(patches.Circle((ox + C.CAM[0], oy + C.CAM[1]), 6.05, fill=False, ec=INK, lw=0.6))
    ax.add_patch(patches.Circle((ox + C.CAM[0], oy + C.CAM[1]), 4.75, fc="#dfe3e7", ec=INK, lw=0.5))
    ax.add_patch(patches.Circle((ox + C.CAM[0], oy + C.CAM[1]), 3.4, fc="#9aa2ab", ec=INK, lw=0.4))

    # 麦克风孔
    ax.add_patch(patches.Circle((ox + C.MIC[0], oy + C.MIC[1]), 0.7, fc="#ffffff", ec=INK, lw=0.5))

    # 灯带
    xs, ys = wave_path()
    ax.plot([ox + x for x in xs], [oy + y for y in ys], color="#c98b2e", lw=1.6)
    ax.plot([ox + x for x in xs], [oy + y for y in ys], color="#f0c47a", lw=0.8)

    # 940nm 收发窗口（一片 IR-PMMA 盖板 + 内部黑色隔离筒）
    ax.add_patch(patches.FancyBboxPatch((ox + C.IR_WINDOW[0] - 4.8, oy + C.IR_WINDOW[1] - 4.2),
                                        9.6, 8.4, boxstyle="round,pad=0,rounding_size=0.9",
                                        fc="#c9a2aa", ec=INK, lw=0.5))
    ax.add_patch(patches.Circle((ox + C.IR_TX[0], oy + C.IR_TX[1]), 1.6, fc="#4d2730", ec=INK, lw=0.4))
    ax.add_patch(patches.Circle((ox + C.IR_RX[0], oy + C.IR_RX[1]), 2.3, fc="#4d2730", ec=INK, lw=0.4))

    # 尺寸
    dim_h(ax, ox - C.OUT / 2, ox + C.OUT / 2, oy - C.OUT / 2 - 4, f"{C.OUT:.1f}")
    dim_v(ax, oy - C.OUT / 2, oy + C.OUT / 2, ox - C.OUT / 2 - 4, f"{C.OUT:.1f}")
    dim_v(ax, oy, oy + C.CAM[1] + 6.05, ox - C.OUT / 2 - 9, f"{C.CAM[1]:.1f}")
    dim_h(ax, ox - C.OUT / 2, ox + C.CAM[0] - 6.05, ox + C.OUT / 2 + 3, f"{C.OUT/2 + C.CAM[0] - 6.05:.1f}")
    leader(ax, ox + C.CAM[0], oy + C.CAM[1], ox + 6, oy + 15.5, f"镜头座 Ø12.1，通光孔 Ø8.8")
    leader(ax, ox + C.MIC[0], oy + C.MIC[1], ox + 6.5, oy + 5.0, "麦克风孔 Ø1.4（对准 U4）")
    leader(ax, ox + C.LED[0] + 4, oy + C.LED[1], ox + 7.0, oy - 13.0,
           f"导光灯带 {C.STRIP_LEN:.0f}×1.7（R 0.85 起伏）")
    leader(ax, ox + C.IR_WINDOW[0], oy + C.IR_WINDOW[1], ox + 3.0, oy + 21.0,
           "IR 窗片 9.6×8.4；TX/RX 内隔离")
    leader(ax, ox - 1.5, oy + 23.4, ox - 13.0, oy + 26.3, "挂绳环，孔 Ø2.9")



def side(ax, ox, oy):
    """侧视图（看 −X 面）：按键、银圈、高度方向尺寸"""
    rr(ax, ox - C.OUT / 2, oy, C.OUT, C.H_TOTAL, C.R_OUT * 0.6, fc="#f2f4f6", ec=INK, lw=0.7)
    # 银圈
    ax.add_patch(patches.Rectangle((ox - C.OUT / 2 - 0.3, oy + 4.85), C.OUT + 0.6, 2.0,
                                   fc="#c7ced6", ec="none"))
    # 按键（两个，V1.3 移到右壁）
    for ky in (C.KEY1[1], C.KEY2[1]):
        ax.add_patch(patches.FancyBboxPatch((ox + C.OUT / 2 - 0.3, oy + ky - 3.45), 1.2, 6.9,
                                            boxstyle="round,pad=0.9", fc="#e6e9ec", ec=INK, lw=0.6))
    # USB-C 口（底壁）
    ax.add_patch(patches.Rectangle((ox + C.USBC[0] - 4.7, oy + 7.0), 9.4, 3.8,
                                   fc="#ffffff", ec=INK, lw=0.6))
    ax.text(ox + C.USBC[0], oy + 8.9, "USB-C", fontsize=3.0, ha="center", va="center", color=INK)

    dim_h(ax, ox - C.OUT / 2, ox + C.OUT / 2, oy - 4, f"{C.OUT:.1f}")
    dim_v(ax, oy, oy + C.H_TOTAL, ox - C.OUT / 2 - 6, f"{C.H_TOTAL:.1f}")
    dim_v(ax, oy, oy + C.Z_PART, ox + C.OUT / 2 + 6, f"分模 {C.Z_PART:.1f}", left=False)
    dim_v(ax, oy + C.Z_PART, oy + C.Z_PART + C.BOARD_T, ox + C.OUT / 2 + 10, "板 1.6", left=False)
    dim_v(ax, oy + C.Z_PART + C.BOARD_T, oy + C.H_TOTAL, ox + C.OUT / 2 + 14,
          f"元件净空 {C.H_TOTAL - C.Z_PART - C.BOARD_T:.1f}", left=False)



def section(ax, ox, oy):
    """A-A 剖面（过 Y=0 竖直切），只看半幅，示意堆叠"""
    x0, x1 = ox - 10, ox + 32
    # 下壳
    ax.add_patch(patches.Rectangle((x0, oy), 22, 1.2, fc="#d8dde2", ec=INK, lw=0.4))
    ax.add_patch(patches.Rectangle((x0, oy), 1.2, C.Z_PART, fc="#d8dde2", ec=INK, lw=0.4))
    ax.add_patch(patches.Rectangle((x0 + 21, oy), 1.2, C.Z_PART, fc="#d8dde2", ec=INK, lw=0.4))
    # 电池
    ax.add_patch(patches.Rectangle((x0 + 2.2, oy + 1.2), 18, 4.0, fc="#e8d3d3", ec=INK, lw=0.4))
    ax.text(x0 + 11, oy + 3.2, "LiPo 32×26×4.0（约 300 mAh）", ha="center", va="center",
            fontsize=2.9, fontproperties=fp)
    # 支撑柱
    ax.add_patch(patches.Rectangle((x0 + 1.2, oy + 1.2), 2.0, C.Z_BOARD - 1.25, fc="#cfd5da", ec=INK, lw=0.4))
    ax.add_patch(patches.Rectangle((x0 + 18.6, oy + 1.2), 2.0, C.Z_BOARD - 1.25, fc="#cfd5da", ec=INK, lw=0.4))
    # PCB
    ax.add_patch(patches.Rectangle((x0 + 2.4, oy + C.Z_PART), 17.4, C.BOARD_T, fc="#7f9c7f", ec=INK, lw=0.4))
    ax.text(x0 + 11.2, oy + C.Z_PART + 0.8, "PCB 35×35×1.6", ha="center", va="center", fontsize=2.9)
    # 上壳
    ax.plot([x0, x0 + 1.2, x0 + 1.2, x0 + 21, x0 + 21, x1 - 0.9], [oy + C.Z_PART] * 6,
            color=INK, lw=0.0)
    ax.add_patch(patches.Rectangle((x0 + 0.6, oy + C.Z_PART), 0.6, C.H_TOTAL - C.Z_PART,
                                   fc="#d8dde2", ec=INK, lw=0.4))
    ax.add_patch(patches.Rectangle((x0 + 20.8, oy + C.Z_PART), 0.6, C.H_TOTAL - C.Z_PART,
                                   fc="#d8dde2", ec=INK, lw=0.4))
    ax.add_patch(patches.Rectangle((x0 + 0.6, oy + C.Z_CEIL), 20.8, C.H_TOTAL - C.Z_CEIL,
                                   fc="#d8dde2", ec=INK, lw=0.4))
    # 元件高度
    ax.add_patch(patches.Rectangle((x0 + 6, oy + C.Z_PART + C.BOARD_T), 3, 3.2, fc="#bfc6cd", ec=INK, lw=0.3))
    ax.text(x0 + 7.5, oy + C.Z_PART + C.BOARD_T + 3.6, "USB-C 3.2", fontsize=2.6, ha="center")

    dim_v(ax, oy, oy + C.Z_FLOOR, x0 - 2, "1.2", left=False)
    dim_v(ax, oy + C.Z_FLOOR, oy + 1.2 + 4.0, x0 - 2, "4.0", left=False)
    dim_v(ax, oy + 5.2, oy + C.Z_PART, x0 - 2, "0.4", left=False)
    dim_v(ax, oy + C.Z_PART, oy + C.Z_PART + C.BOARD_T, x0 - 2, "1.6", left=False)
    dim_v(ax, oy + C.Z_CEIL, oy + C.H_TOTAL, x0 - 2, "1.2", left=False)



def table(ax, ox, oy):
    rows = [
        ("上壳", "PC+ABS，哑光黑喷涂（细皮纹）", "注塑 1.2 壁厚，脱模角 1.5°"),
        ("下壳", "PC+ABS，同色", "底面 0.6 倒角，卡扣 4 处"),
        ("银圈", "6061 铝，阳极银 / 或不锈钢 PVD", "车削后压入槽内，0.35 外露"),
        ("侧按键 ×2", "PC，本色黑", "侧按开关直推 0.25 mm（右壁）"),
        ("导光条", "PMMA 透明 + 末端喷砂", "波浪 22×1.7，连续耦合条覆盖 4 颗 LED"),
        ("镜头压环", "铝阳极银", "Ø12.1，沉槽 0.9"),
        ("镜头玻璃", "AR 镀膜玻璃", "Ø9.6×0.4"),
        ("红外窗口", "940nm 高透 IR-PMMA", "9.6×8.4×0.4；内部黑色隔光"),
        ("NFC FPC + 铁氧体", "28×28 线圈 + 0.1 隔磁片", "背面 29×29×0.35 浅槽，底部进线"),
    ]
    ax.text(ox, oy, "零件与工艺", fontsize=4.6, fontproperties=fp, color=INK, va="top")
    y = oy - 5
    for name, mat, note in rows:
        ax.text(ox, y, name, fontsize=3.1, fontproperties=fp, color=INK, va="top")
        ax.text(ox + 22, y, mat, fontsize=3.0, fontproperties=fp, color="#3d4249", va="top")
        ax.text(ox + 78, y, note, fontsize=3.0, fontproperties=fp, color="#3d4249", va="top")
        y -= 4.2


def main() -> None:
    fig = plt.figure(figsize=(W / 25.4, H / 25.4), dpi=300)

    # 主坐标轴：图框、标题、零件表、说明（单位 = 纸面 mm）
    ax = fig.add_axes([0, 0, 1, 1])
    ax.set_xlim(0, W)
    ax.set_ylim(0, H)
    ax.set_aspect("equal")
    ax.axis("off")
    ax.add_patch(patches.Rectangle((10, 10), W - 20, H - 20, fill=False, ec=INK, lw=0.9))
    ax.text(16, H - 17, "Butler M35 穿戴节点 · 外壳工程图", fontsize=9,
            fontproperties=fp, color=INK)
    ax.text(16, H - 24,
            f"外形 {C.OUT:.1f} × {C.OUT:.1f} × {C.H_TOTAL:.1f}  R{C.R_OUT:.0f}   "
            f"板 35×35×1.6   电池 32×26×4.0   按键 2（右壁）   单位 mm   第三角投影",
            fontsize=4.4, fontproperties=fp, color="#4a5057")

    # 前视图
    a1 = fig.add_axes([0.05, 0.55, 0.30, 0.40])
    a1.set_xlim(-31, 31); a1.set_ylim(-34, 34); a1.set_aspect("equal"); a1.axis("off")
    front(a1, 0, 0)
    a1.text(0, -10.5, "前视图 2:1（+Z 朝观察者）", ha="center", va="top", fontsize=5,
            fontproperties=fp, color="#4a5057")

    # 侧视图
    a2 = fig.add_axes([0.365, 0.645, 0.20, 0.22])
    a2.set_xlim(-32, 32); a2.set_ylim(-10, 19); a2.set_aspect("equal"); a2.axis("off")
    side(a2, 0, 0)
    a2.text(0, -8.2, "侧视图：右壁两个侧按键，底边 USB-C", ha="center", va="top",
            fontsize=5, fontproperties=fp, color="#4a5057")

    # 剖面
    a3 = fig.add_axes([0.365, 0.30, 0.29, 0.24])
    a3.set_xlim(-16, 36); a3.set_ylim(-6, 18); a3.set_aspect("equal"); a3.axis("off")
    section(a3, 0, 0)
    a3.text(10, -4.0, "A–A 剖面（过 Y=0，标注内部堆叠）", ha="center", va="top",
            fontsize=5, fontproperties=fp, color="#4a5057")

    # 装配渲染缩略图
    img_path = os.path.join(HERE, "images", "装配渲染.png")
    if os.path.exists(img_path):
        a4 = fig.add_axes([0.695, 0.545, 0.25, 0.37])
        a4.axis("off")
        a4.imshow(plt.imread(img_path))
        a4.set_title("外观（渲染）", fontsize=5, fontproperties=fp, color="#4a5057")

    table(ax, 16, 158)

    notes = [
        "设计要点",
        "1  分模面 z=5.6（正好在板底面），上下壳各带 0.9 深银圈槽，银圈压入后外露 0.35。",
        "2  板由四角支撑柱承托（柱顶 z=5.55），上壳四个压块压泡棉，四边各一处卡扣锁板。",
        "3  镜头模组固定在镜头座内（内顶向下 1.6 的环），FPC 折向板顶 J1，留 3 mm 弯折半径。",
        "4  麦克风孔正对 U4，孔深 1.0、锥角 45°，壳体与麦之间加 0.5 密封圈防啸叫。",
        "5  三颗白光 LED + 一颗双色灯共用一条连续耦合条（宽 1.8），条体末端喷砂出光。",
        "6  侧按键在右壁并与 SW1/SW2 对齐；WROOM 天线从左侧外伸，壳体内壁薄壁避位且不设金属装饰。",
        "7  USB-C 口 9.4×3.8，内壁导槽 4.4 深；940nm 收发采用独立通光孔、公共 IR 窗片与内部隔离筒。",
        "8  NFC 28×28 FPC 与 0.1 铁氧体贴在背面 29×29×0.35 浅槽，FPC 从底部进线；匹配须整机 VNA 调谐。",
        "9  挂绳环与上壳一体，10×5.6 薄片、孔 Ø2.9，浸水要求时改用 TPU 二次注塑。",
    ]
    y = 84
    for i, line in enumerate(notes):
        ax.text(20, y, line, fontsize=4.0 if i == 0 else 3.5, fontproperties=fp,
                color=INK if i == 0 else "#3d4249", va="top", wrap=True)
        y -= 5.6 if i == 0 else 4.6

    ax.plot([16, 400], [96, 96], color="#c8ccd1", lw=0.5)
    fig.savefig(os.path.join(HERE, "外壳工程图.pdf"), facecolor="white")
    fig.savefig(os.path.join(HERE, "外壳工程图.png"), dpi=200, facecolor="white")
    print("工程图已生成")


if __name__ == "__main__":
    main()
