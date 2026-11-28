# 把 PCB 元器件布局放进外壳：2D 对位图 + 3D 内部装配渲染
import csv, os, numpy as np
import matplotlib; matplotlib.use("Agg")
import matplotlib.pyplot as plt
from matplotlib import font_manager, patches
import case as C
import raster
from manifold3d import Manifold

def _find_font():
    for p in ("/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc",
              "/usr/share/fonts/opentype/noto/NotoSansCJK-Medium.ttc",
              "/usr/share/fonts/truetype/wqy/wqy-microhei.ttc"):
        if os.path.exists(p):
            return p
    return None


_F = _find_font()
fp = font_manager.FontProperties(fname=_F) if _F else font_manager.FontProperties(
    family=["Noto Sans CJK SC", "PingFang SC", "Microsoft YaHei", "sans-serif"])
HERE = os.path.dirname(os.path.abspath(__file__))
CPL = os.path.join(HERE, "..", "坐标文件_CPL.csv")
BOARD = 35.0
OFF = BOARD / 2.0           # 板坐标 -> 外壳坐标（板中心 = 原点）

# 封装 -> (宽, 高, 厚, 颜色)  单位 mm
PKG = {
 "ESP32-S3-WROOM-1": (18.0, 25.5, 3.1, 0.10),
 "USON-8 4x3": (4.0, 3.0, 0.8, 0.10),
 "3225": (3.2, 2.5, 0.8, 0.55),
 "BGA-153 11.5x13": (11.5, 13.0, 1.0, 0.10),
 "FPC-24P 0.5mm": (10.5, 4.0, 1.3, 0.78),
 "LGA 3.5x2.65": (3.5, 2.65, 1.0, 0.10),
 "TQFN-16 3x3": (3.0, 3.0, 0.8, 0.10),
 "QFN-24 4x4": (4.0, 4.0, 0.8, 0.10),
 "LGA-12 2x2": (2.0, 2.0, 0.7, 0.10),
 "WCSP-9 1.6x2.1": (1.6, 2.1, 0.6, 0.10),
 "VQFN-16 3x3": (3.0, 3.0, 1.0, 0.10),
 "HVQFN-40 6x6": (6.0, 6.0, 0.85, 0.10),
 "FPC-4P 1.0mm": (6.0, 3.0, 1.0, 0.78),
 "SMD IR 5x4": (5.0, 4.0, 2.0, 0.35),
 "TDFN-8 2x2": (2.0, 2.0, 0.7, 0.10),
 "SOT-23-6": (2.9, 1.6, 1.0, 0.10),
 "USB-C 母座": (8.9, 7.4, 3.3, 0.80),
 "SMD 4.2x2.8": (4.2, 2.8, 4.2, 0.80),
 "SMD": (2.9, 1.9, 0.55, 0.30),
 "0402-4P": (1.0, 1.0, 0.5, 0.85),
 "4x4 功率电感": (4.0, 4.0, 2.1, 0.30),
 "0805": (2.0, 1.25, 0.8, 0.30),
 "1206": (3.2, 1.6, 0.6, 0.30),
 "0402": (1.0, 0.5, 0.4, 0.58),
 "PAD 2P": (4.0, 2.0, 0.2, 0.20),
 "TP 1.0": (1.0, 1.0, 0.1, 0.80),
}


def load():
    rows = list(csv.DictReader(open(CPL, encoding="utf-8-sig")))
    out = []
    for r in rows:
        pkg = r["封装"]
        w, h, t, col = PKG.get(pkg, (1.5, 1.0, 0.5, 0.58))
        rot = float(r["旋转"])
        if abs(rot - 90) < 1e-6:
            w, h = h, w
        out.append(dict(ref=r["位号"], pkg=pkg, model=r["型号"],
                        x=float(r["X(mm)"]) - OFF, y=float(r["Y(mm)"]) - OFF,
                        w=w, h=h, t=t, col=col))
    return out


def tris(m):
    mb = m.to_mesh()
    v = np.asarray(mb.vert_properties)[:, :3]
    return v[np.asarray(mb.tri_verts)]


def box(x, y, w, h, z0, z1):
    return Manifold.cube((w, h, z1 - z0), True).translate((x, y, (z0 + z1) / 2))


def rgb(c):
    return tuple(np.array([c, c, c])) if isinstance(c, (int, float)) else tuple(c)


def render3d(comps):
    parts, _ = C.assemble()
    bottom = parts["下壳"]
    bg = (C.COLOR_BOT,)
    meshes = [(tris(bottom), rgb(C.COLOR_BOT))]
    # 电池（板下）
    meshes.append((tris(box(0, 0, 32, 26, C.Z_FLOOR, C.Z_FLOOR + 4.0)), rgb(0.42)))
    # 板
    meshes.append((tris(box(0, 0, BOARD, BOARD, C.Z_BOARD, C.Z_BOARD + 1.6)), rgb(0.28)))
    for c in comps:
        meshes.append((tris(box(c["x"], c["y"], c["w"], c["h"],
                                       C.Z_BOARD + 1.6, C.Z_BOARD + 1.6 + c["t"])), c["col"]))
    meshes = [(m, rgb(c)) for (m, c) in meshes]
    raster.render(meshes, os.path.join(HERE, "images", "内部布局渲染.png"),
                  yaw=26, pitch=52, focus=(0, 0, 8), extent=27, w=1800, h=1800, shadow=False)


def layout2d(comps):
    fig, ax = plt.subplots(figsize=(9, 9), dpi=240)
    ax.set_aspect("equal"); ax.axis("off")
    ax.set_xlim(-24, 24); ax.set_ylim(-24, 26)

    # 外壳轮廓 + 内腔
    ax.add_patch(patches.FancyBboxPatch((-C.OUT/2 + 6, -C.OUT/2 + 6), C.OUT - 12, C.OUT - 12,
                boxstyle="round,pad=6,rounding_size=6", fc="#f4f5f7", ec="#1a1d21", lw=1.2))
    ax.add_patch(patches.FancyBboxPatch((-BOARD/2, -BOARD/2), BOARD, BOARD,
                boxstyle="round,pad=0,rounding_size=1", fc="#e6f0e6", ec="#2f6fa8", lw=0.8, ls="--"))

    order = sorted(comps, key=lambda c: -(c["w"] * c["h"]))
    for c in order:
        big = max(c["w"], c["h"]) >= 2.2
        ax.add_patch(patches.Rectangle((c["x"] - c["w"]/2, c["y"] - c["h"]/2), c["w"], c["h"],
                    fc="#cfd4da" if not big else "#9aa3ad", ec="#4a5057", lw=0.4))
        if big and c["ref"] not in ("TP1", "TP2"):
            ax.text(c["x"], c["y"], c["ref"], ha="center", va="center", fontsize=4.6,
                    fontproperties=fp, color="#20252b")

    # 外壳特征（半透明）
    ax.add_patch(patches.Circle((C.LENS[0] if hasattr(C, "LENS") else -9.5, 12.0), 4.4,
                fc="#ff8c00", ec="#ff8c00", lw=0.8, alpha=0.25))
    ax.add_patch(patches.Circle((14.8, -4.1), 0.7, fc="#00a0ff", ec="#00a0ff", lw=0.8, alpha=0.7))
    ax.plot([-11, 11], [-7.3, -7.3], lw=6, color="#ff9d3c", alpha=0.35, solid_capstyle="round")
    for lx in (-8.5, 1.5, 3.5, 9.5):                       # V2：3 白 + 1 双色，与 CPL 对位
        ax.add_patch(patches.Circle((lx, -7.3), 0.55, fc="#ffd08a", ec="#c26a00", lw=0.4, alpha=0.9))
    ax.add_patch(patches.Rectangle((-0.6 - 4.7, -21.2), 9.4, 3.8, fc="#7a828b", ec="none", alpha=0.5))
    for yy in (5.9, 2.5):
        ax.add_patch(patches.Rectangle((21.6 - 3.2, yy - 1.3), 3.2, 2.6, fc="#3a3f45", ec="none", alpha=0.75))
    ax.add_patch(patches.Circle((0, 22.6), 1.45, fc="#3a3f45", ec="none", alpha=0.6))

    ax.annotate("镜头 Ø8.8（左上）", xy=(-9.5 + 3, 15.5), xytext=(-22, 21),
                fontsize=6, fontproperties=fp, color="#c26a00",
                arrowprops=dict(arrowstyle="-", lw=0.5, color="#c26a00"))
    ax.annotate("麦克风孔 Ø1.4 → U4", xy=(14.8, -3.4), xytext=(17, 4),
                fontsize=6, fontproperties=fp, color="#0b74c4",
                arrowprops=dict(arrowstyle="-", lw=0.5, color="#0b74c4"))
    ax.annotate("波浪灯带 → 3 白 + 1 双色", xy=(0, -7.3), xytext=(11, -16),
                fontsize=6, fontproperties=fp, color="#c26a00",
                arrowprops=dict(arrowstyle="-", lw=0.5, color="#c26a00"))
    ax.annotate("USB-C 口", xy=(-0.6, -20.5), xytext=(-20, -17),
                fontsize=6, fontproperties=fp, color="#4a5057",
                arrowprops=dict(arrowstyle="-", lw=0.5, color="#4a5057"))
    ax.annotate("侧按键 ×2 → SW1/SW2（右壁）", xy=(20.2, 4.2), xytext=(11, 12.5),
                fontsize=6, fontproperties=fp, color="#4a5057",
                arrowprops=dict(arrowstyle="-", lw=0.5, color="#4a5057"))
    # V2：WROOM 集成天线左侧外伸，原分立天线/匹配已删除。
    ax.annotate("V2：WROOM 天线左侧外伸\n板内 3.5×18 mm 四层禁铜",
                xy=(-17.0, 9.0), xytext=(-22.0, 19.0), fontsize=5.6, fontproperties=fp,
                color="#2f7d4f", arrowprops=dict(arrowstyle="-", lw=0.5, color="#2f7d4f"))
    ax.add_patch(patches.FancyBboxPatch((C.IR_WINDOW[0]-4.8, C.IR_WINDOW[1]-4.2), 9.6, 8.4,
                boxstyle="round,pad=0,rounding_size=0.9", fc="#7d2635", ec="#7d2635", alpha=0.25))
    ax.add_patch(patches.FancyBboxPatch((-C.NFC_FPC_SIZE/2, -C.NFC_FPC_SIZE/2),
                C.NFC_FPC_SIZE, C.NFC_FPC_SIZE, boxstyle="round,pad=0,rounding_size=2",
                fc="none", ec="#7b4ba0", lw=0.8, ls=":"))
    ax.annotate("IR 收发窗口（内隔离）", xy=C.IR_WINDOW, xytext=(2, 22),
                fontsize=5.6, fontproperties=fp, color="#7d2635",
                arrowprops=dict(arrowstyle="-", lw=0.5, color="#7d2635"))
    ax.annotate("背面 28×28 FPC + 铁氧体", xy=(0, -14), xytext=(-8, -20),
                fontsize=5.6, fontproperties=fp, color="#7b4ba0",
                arrowprops=dict(arrowstyle="-", lw=0.5, color="#7b4ba0"))

    ax.text(0, 18.6, "Butler M35 · 元器件布局与外壳对位（俯视，1:1）", ha="center",
            fontsize=9, fontproperties=fp, color="#1a1d21")
    ax.text(0, -23.2, "虚线 = 35×35 板边；彩色 = 外壳开孔/结构投影；灰色 = 板上器件（按 CPL 坐标）",
            ha="center", fontsize=5.6, fontproperties=fp, color="#6a7178")
    fig.savefig(os.path.join(HERE, "布局对位图.png"), bbox_inches="tight", facecolor="white")


comps = load()
print(f"{len(comps)} 个器件")
render3d(comps)
layout2d(comps)
print("完成")
