#!/usr/bin/env python3
"""Butler M35 外壳参数化模型（manifold3d CSG），导出 STL + 渲染图。

坐标系：X 右、Y 上、Z 朝前脸；板中心为原点，板 35×35 落在 z=5.6…7.2，前脸 14.6。
全部尺寸 mm。改参数后重跑：  python3 enclosure/case.py
产物：enclosure/stl/*.stl、enclosure/images/*.png
"""
from __future__ import annotations

import math
import os

import numpy as np
from manifold3d import CrossSection, Manifold

import raster

HERE = os.path.dirname(os.path.abspath(__file__))
STL_DIR = os.path.join(HERE, "stl")
IMG_DIR = os.path.join(HERE, "images")

# ---------------------------------------------------------------- 主参数
OUT = 42.0
R_OUT = 6.0
WALL = 1.2
H_TOTAL = 14.6
Z_PART = 5.6          # 分模面
Z_CEIL = 13.4         # 上壳内顶
Z_FLOOR = 1.2         # 下壳内底

BOARD = 35.0
BOARD_T = 1.6
Z_BOARD = 5.6
Z_BOARD_TOP = Z_BOARD + BOARD_T

COLOR_TOP = np.array([0.30, 0.315, 0.335])
COLOR_BOT = np.array([0.26, 0.275, 0.295])
COLOR_RING = np.array([0.86, 0.875, 0.90])
COLOR_KEY = np.array([0.175, 0.185, 0.200])
COLOR_PIPE = np.array([1.0, 0.86, 0.62])
COLOR_GLASS = np.array([0.05, 0.06, 0.09])
COLOR_IR = np.array([0.16, 0.035, 0.045])


def bx(x: float, y: float) -> tuple[float, float]:
    """板坐标 → 外壳坐标（板中心对齐原点）"""
    return (x - BOARD / 2, y - BOARD / 2)


CAM = (-9.5, 12.0)
MIC = bx(32.3, 13.4)
# 灯带位置直接从板模型取（src/model.py + placement.json 是唯一真源），
# 免得 V2 重新摆放 LED 后外壳里的导光条还停在旧坐标。
import sys
sys.path.insert(0, os.path.join(os.path.dirname(HERE), "src"))
import board as _BOARD     # noqa: E402  （必须先把 src/ 加进 sys.path）


def led_xy(ref: str) -> tuple[float, float]:
    c = _BOARD.M.C[ref]
    return bx(c["cx"], c["cy"])


LEDS = [led_xy(r) for r in ("D2", "D3", "D1", "D4")]      # V2：3 白 + 1 双色
LED = (sum(p[0] for p in LEDS) / len(LEDS), sum(p[1] for p in LEDS) / len(LEDS))
USBC = bx(19.0, 5.2)
KEY1 = bx(32.9, 33.0)          # V2：避开 WROOM 模组与 eMMC
KEY2 = bx(32.9, 30.0)
IR_TX = bx(29.5, 32.5)
IR_RX = bx(25.5, 30.5)
IR_WINDOW = (10.0, 14.0)
NFC_CENTER = (0.0, 0.0)       # 下壳外侧，手机贴合面
NFC_FPC_SIZE = 28.0
NFC_POCKET_SIZE = 29.0
NFC_POCKET_DEPTH = 0.35       # 0.12mm FPC + 0.10mm 铁氧体 + 胶粘余量
NFC_FEED = bx(27.0, 4.0)

STRIP_LEN, STRIP_W, STRIP_AMP, STRIP_PERIOD = 22.0, 2.2, 0.9, 11.0
BAT_W, BAT_H = 32.0, 26.0


# ---------------------------------------------------------------- 基础体
def rrect(w: float, h: float, r: float, seg: int = 72) -> CrossSection:
    if r <= 0.05:
        return CrossSection.square((w, h), center=True)
    inner = (max(w - 2 * r, 0.1), max(h - 2 * r, 0.1))
    base = CrossSection.square(inner, center=True)
    try:
        return base.offset(r, circular_segments=seg)
    except TypeError:  # manifold3d 4.x 将参数改名为 quality
        return base.offset(r, quality=seg)


def prism(w: float, h: float, r: float, z0: float, z1: float) -> Manifold:
    return Manifold.extrude(rrect(w, h, r), z1 - z0).translate((0, 0, z0))


def box(x0, y0, z0, x1, y1, z1) -> Manifold:
    return Manifold.cube((x1 - x0, y1 - y0, z1 - z0), center=False).translate((x0, y0, z0))


def cyl_z(z0, z1, x, y, r, seg=64) -> Manifold:
    return Manifold.cylinder(z1 - z0, r, -1, seg).translate((x, y, z0))


def cyl_x(x0, x1, y, z, r, seg=32) -> Manifold:
    return Manifold.cylinder(x1 - x0, r, -1, seg).rotate((0, 90, 0)).translate((x0, y, z))


def profile(points, y0: float, y1: float) -> Manifold:
    """XZ 平面上的多边形沿 Y 挤出（points 为 (x, z) 点列）"""
    cs = CrossSection([[list(p) for p in points]])
    return Manifold.extrude(cs, y1 - y0).rotate((90, 0, 0)).translate((0, -y0, 0))


def profile_rrect(w: float, h: float, r: float, y0: float, y1: float, zc: float) -> Manifold:
    """圆角矩形截面（XZ 平面）沿 Y 挤出，z 方向中心落在 zc"""
    return (Manifold.extrude(rrect(w, h, r), y1 - y0)
            .rotate((90, 0, 0)).translate((0, y1, zc)))


def wave_strip(z0: float, z1: float, grow: float = 0.0) -> Manifold:
    parts, x = [], -STRIP_LEN / 2
    while x <= STRIP_LEN / 2 + 1e-6:
        yy = LED[1] + STRIP_AMP * math.sin(2 * math.pi * x / STRIP_PERIOD)
        t = min(1.0, (STRIP_LEN / 2 - abs(x)) / 1.8)          # 两端收成尖
        r = (STRIP_W / 2 + grow) * (0.18 + 0.82 * math.sqrt(max(t, 0.0)))
        parts.append(cyl_z(z0, z1, x, yy, max(r, 0.25), 20))
        x += 0.4
    out = parts[0]
    for p in parts[1:]:
        out = out + p
    return out


# ---------------------------------------------------------------- 上壳
def make_top() -> Manifold:
    body = prism(OUT, OUT, R_OUT, Z_PART, H_TOTAL)
    body = body - prism(OUT - 2 * WALL, OUT - 2 * WALL, R_OUT - WALL,
                        Z_PART - 0.1, Z_CEIL)

    # 镜头：外凸台 + 沉槽（放金属环）+ 通光孔 + 模组压环
    body = body + cyl_z(Z_CEIL - 0.2, H_TOTAL + 0.35, *CAM, 7.4, 96)
    body = body - cyl_z(H_TOTAL - 0.9, H_TOTAL + 0.6, *CAM, 6.1, 96)   # 沉槽
    body = body - cyl_z(Z_CEIL - 0.2, H_TOTAL - 0.5, *CAM, 4.4, 96)    # 通光孔
    body = body + (cyl_z(Z_CEIL - 1.6, Z_CEIL, *CAM, 6.7, 96)
                   - cyl_z(Z_CEIL - 1.6, Z_CEIL, *CAM, 4.6, 96))

    # 麦克风孔 + 内锥
    body = body - cyl_z(Z_CEIL - 0.4, H_TOTAL + 0.5, *MIC, 0.7, 36)
    body = body - Manifold.cylinder(1.0, 2.0, 0.7, 48).translate(
        (MIC[0], MIC[1], H_TOTAL - 1.1))

    # 灯带窗口 + 挡光墙
    body = body - wave_strip(Z_CEIL - 0.3, H_TOTAL + 0.5, grow=0.15)
    body = body + box(LED[0] - 12.6, LED[1] - 3.8, Z_CEIL - 2.4,
                      LED[0] + 12.6, LED[1] - 2.5, Z_CEIL)

    # 红外收发独立通光孔、黑色隔离筒及一块 IR 透射窗片的浅沉槽。
    body = body - cyl_z(Z_CEIL - 0.3, H_TOTAL + 0.5, *IR_TX, 1.6, 48)
    body = body - cyl_z(Z_CEIL - 0.3, H_TOTAL + 0.5, *IR_RX, 2.3, 48)
    body = body + (cyl_z(Z_BOARD_TOP, Z_CEIL, *IR_TX, 2.6, 48)
                   - cyl_z(Z_BOARD_TOP - 0.1, Z_CEIL + 0.1, *IR_TX, 2.1, 48))
    body = body - (Manifold.extrude(rrect(9.8, 8.6, 1.0), 0.8)
                   .translate((IR_WINDOW[0], IR_WINDOW[1], H_TOTAL - 0.45)))

    # WROOM 天线左侧外伸的内壁避位，保留 0.20mm 外侧薄壁且不开外观孔。
    body = body - box(-OUT / 2 + 0.20, -1.2, 6.9,
                      -OUT / 2 + WALL + 0.25, 17.2, 10.6)

    # 挂绳环：截面 10×3.0，从 y=19 伸到 25.4
    # 挂绳环：平贴在顶面边缘、向外伸 4 mm 的薄片，中间掏孔
    loop = (Manifold.extrude(rrect(10.0, 5.6, 2.8), 3.0)
            .translate((0, 22.6, 11.2)) - Manifold.cylinder(3.4, 1.45, -1, 44)
            .translate((0, 23.4, 10.9)))
    loop = loop - box(-6, 23.4 - 1.45, 10.9, 6, 23.4 + 1.45, 14.5) if False else loop
    body = body + loop

    # USB-C 出口 + 内侧导槽
    body = body - box(USBC[0] - 4.7, -OUT / 2 - 0.6, 7.0, USBC[0] + 4.7, -OUT / 2 + 3.2, 10.9)
    body = body - box(USBC[0] - 4.4, -OUT / 2 + 0.6, 7.1, USBC[0] + 4.4, -OUT / 2 + 4.4, 10.8)

    # 按键窗（右侧壁，V1.3）：两个独立窗口，避免 V1.2 的按键互相重叠
    for ky in (KEY1[1], KEY2[1]):
        body = body - box(OUT / 2 - 1.6, ky - 1.4, 6.8, OUT / 2 + 0.6, ky + 1.4, 9.1)
        body = body + box(OUT / 2 - 2.0, ky - 1.4, 9.1, OUT / 2 - 1.1, ky + 1.4, 9.8)

    # 银色圈槽
    body = body - (prism(OUT + 1, OUT + 1, R_OUT + 0.5, 4.9, 6.9)
                   - prism(OUT - 0.9, OUT - 0.9, R_OUT - 0.45, 4.9, 6.9))

    # 板压块（四角，压在板与内顶之间的泡棉上）
    for sx in (-1, 1):
        for sy in (-1, 1):
            body = body + box(sx * 16.6 - 3.0, sy * 16.6 - 3.0, 8.4,
                              sx * 16.6 + 3.0, sy * 16.6 + 3.0, Z_CEIL)

    # 与下壳的对位唇边
    body = body + (prism(OUT - 2 * WALL + 0.1, OUT - 2 * WALL + 0.1, R_OUT - WALL, 5.0, Z_PART)
                   - prism(OUT - 2 * WALL - 0.9, OUT - 2 * WALL - 0.9, R_OUT - WALL - 0.45,
                           5.0, Z_PART))
    return body


# ---------------------------------------------------------------- 下壳
def make_bottom() -> Manifold:
    body = prism(OUT, OUT, R_OUT, 0, Z_PART)
    body = body - prism(OUT - 2 * WALL, OUT - 2 * WALL, R_OUT - WALL, Z_FLOOR, Z_PART + 0.1)

    # 电池仓三面挡墙
    body = body + box(-BAT_W / 2 - 1.0, BAT_H / 2, Z_FLOOR, BAT_W / 2 + 1.0, BAT_H / 2 + 1.0,
                      Z_FLOOR + 1.4)
    body = body + box(-BAT_W / 2 - 1.0, -BAT_H / 2 - 1.0, Z_FLOOR, BAT_W / 2 + 1.0, -BAT_H / 2,
                      Z_FLOOR + 1.4)
    body = body + box(-BAT_W / 2 - 1.0, -BAT_H / 2, Z_FLOOR, -BAT_W / 2, BAT_H / 2, Z_FLOOR + 1.4)

    # 四角支撑柱
    for sx in (-1, 1):
        for sy in (-1, 1):
            body = body + box(sx * 15.2 - 2.6, sy * 15.2 - 2.6, Z_FLOOR,
                              sx * 15.2 + 2.6, sy * 15.2 + 2.6, Z_BOARD - 0.05)

    # 板边卡扣（四边各一）
    body = body + box(BOARD / 2 + 0.7, -1.6, Z_BOARD - 1.2, BOARD / 2 + 1.9, 1.6, Z_BOARD + 0.18)
    body = body + box(-BOARD / 2 - 1.9, -1.6, Z_BOARD - 1.2, -BOARD / 2 - 0.7, 1.6, Z_BOARD + 0.18)
    body = body + box(-1.6, BOARD / 2 + 0.7, Z_BOARD - 1.2, 1.6, BOARD / 2 + 1.9, Z_BOARD + 0.18)
    body = body + box(-1.6, -BOARD / 2 - 1.9, Z_BOARD - 1.2, 1.6, -BOARD / 2 - 0.7, Z_BOARD + 0.18)

    # 银圈槽
    body = body - (prism(OUT + 1, OUT + 1, R_OUT + 0.5, 4.9, Z_PART + 0.1)
                   - prism(OUT - 0.9, OUT - 0.9, R_OUT - 0.45, 4.9, Z_PART + 0.1))

    # 备用指示孔
    body = body - cyl_z(-0.2, 0.9, 8.2, -13.5, 1.0, 32)

    # 背面 NFC FPC + 铁氧体浅槽、两侧保位凸边和底部 FPC 进线通道。
    body = body - (Manifold.extrude(rrect(NFC_POCKET_SIZE, NFC_POCKET_SIZE, 2.0), NFC_POCKET_DEPTH + 0.1)
                   .translate((NFC_CENTER[0], NFC_CENTER[1], -0.1)))
    for sx in (-1, 1):
        body = body + box(sx * 14.45 - 0.28, -11.0, 0.05,
                          sx * 14.45 + 0.28, -7.0, NFC_POCKET_DEPTH + 0.05)
    body = body - box(NFC_FEED[0] - 2.0, -OUT / 2 - 0.2, -0.1,
                      NFC_FEED[0] + 2.0, -NFC_POCKET_SIZE / 2 + 0.5, NFC_POCKET_DEPTH)
    body = body - box(NFC_FEED[0] - 2.0, -OUT / 2 - 0.2, 0.05,
                      NFC_FEED[0] + 2.0, -OUT / 2 + 1.6, 0.80)
    return body


# ---------------------------------------------------------------- 银圈 / 按键 / 推杆 / 导光条 / 镜头环
def make_ring() -> Manifold:
    return (prism(OUT + 0.35, OUT + 0.35, R_OUT + 0.22, 4.85, 6.85)
            - prism(OUT - 0.85, OUT - 0.85, R_OUT - 0.42, 4.85, 6.85))


def make_key() -> Manifold:
    """右壁侧按键：外帽 + 导向柱 + 直压杆，直接顶侧按轻触开关（行程 0.25）"""
    body = box(20.4, -1.25, 7.0, 22.2, 1.25, 8.9)           # 外帽 2.5×1.9
    body = body + box(18.8, -1.05, 7.45, 20.4, 1.05, 8.55)  # 穿壁导向柱
    body = body + box(16.95, -0.65, 7.7, 18.8, 0.65, 8.3)   # 压杆 → 开关侧面
    return body


def make_light_pipe() -> Manifold:
    pipe = wave_strip(11.2, H_TOTAL - 0.15)
    # V1.3：一条连续的耦合条，覆盖 4 颗灯（3 白 + 1 双色）
    stem = box(LEDS[0][0] - 0.9, LED[1] - 1.0, Z_BOARD_TOP - 0.1,
               LEDS[-1][0] + 0.9, LED[1] + 1.0, 11.2)
    return pipe + stem


def make_lens_ring() -> Manifold:
    """金属装饰环：外径 12.2，沉进镜头凸台的 0.9 深槽，顶面比外凸台低 0.35"""
    return (cyl_z(H_TOTAL - 0.95, H_TOTAL + 0.05, *CAM, 6.05, 96)
            - cyl_z(H_TOTAL - 1.0, H_TOTAL + 0.1, *CAM, 4.75, 96))


def make_lens_glass() -> Manifold:
    """镜头玻璃：深色高光面，挡在通光孔里"""
    return cyl_z(H_TOTAL - 0.75, H_TOTAL - 0.3, *CAM, 4.8, 96)


def make_ir_window() -> Manifold:
    """单块 940nm 高透 IR-PMMA 窗片；内部黑色隔离筒抑制收发串光。"""
    return (Manifold.extrude(rrect(9.6, 8.4, 0.9), 0.4)
            .translate((IR_WINDOW[0], IR_WINDOW[1], H_TOTAL - 0.45)))


# ---------------------------------------------------------------- STL 写出
def write_stl(m: Manifold, path: str, name: str) -> int:
    mesh = m.to_mesh()
    v = np.asarray(mesh.vert_properties)[:, :3].astype(np.float32)
    f = np.asarray(mesh.tri_verts).astype(np.uint32)
    tris = v[f]
    n = np.cross(tris[:, 1] - tris[:, 0], tris[:, 2] - tris[:, 0])
    ln = np.linalg.norm(n, axis=1, keepdims=True)
    n = np.divide(n, np.where(ln == 0, 1, ln))
    rec = np.zeros(len(f), dtype=[("data", "<f4", (12,)), ("attr", "<u2")])
    rec["data"] = np.concatenate([n, tris[:, 0], tris[:, 1], tris[:, 2]], axis=1)
    with open(path, "wb") as fp:
        fp.write(name.encode()[:40].ljust(80, b" "))
        fp.write(np.uint32(len(f)).tobytes())
        fp.write(rec.tobytes())                       # 50 字节/面
    return len(f)


def assemble():
    top = make_top()
    bottom = make_bottom()
    ring = make_ring()
    key = make_key()
    pipe = make_light_pipe()
    lens = make_lens_ring()
    glass = make_lens_glass()
    ir_window = make_ir_window()

    k1 = key.translate((0, KEY1[1], 0))
    k2 = key.translate((0, KEY2[1], 0))
    return {"上壳": top, "下壳": bottom, "银圈": ring, "侧按键": key,
            "导光条": pipe, "镜头压环": lens, "镜头玻璃": glass,
            "红外窗口": ir_window}, (k1, k2)


def main() -> None:
    os.makedirs(STL_DIR, exist_ok=True)
    os.makedirs(IMG_DIR, exist_ok=True)

    parts, (k1, k2) = assemble()
    for name, m in parts.items():
        ntri = write_stl(m, os.path.join(STL_DIR, f"{name}.stl"), name)
        pts = np.asarray(m.to_mesh().vert_properties)[:, :3]
        print(f"  {name:6s} 面 {ntri:6d}  体积 {m.volume()/1000:6.2f} cm³  "
              f"包络 {np.round(pts.max(0)-pts.min(0), 1)}")

    def tris(m):
        mb = m.to_mesh()
        v = np.asarray(mb.vert_properties)[:, :3]
        return v[np.asarray(mb.tri_verts)]

    top, bottom, ring, key, pipe, lens, glass, ir_window = (
        parts["上壳"], parts["下壳"], parts["银圈"], parts["侧按键"],
        parts["导光条"], parts["镜头压环"], parts["镜头玻璃"], parts["红外窗口"])

    assy = [(tris(bottom), COLOR_BOT),
            (tris(k1), COLOR_KEY), (tris(k2), COLOR_KEY), (tris(ring), COLOR_RING),
            (tris(top), COLOR_TOP), (tris(lens), COLOR_RING), (tris(glass), COLOR_GLASS),
            (tris(pipe), COLOR_PIPE), (tris(ir_window), COLOR_IR)]

    raster.render(assy, os.path.join(IMG_DIR, "装配渲染.png"), yaw=-32, pitch=52,
                  focus=(0, 0, 7), extent=28.0, w=1800, h=1800, shadow=False)
    raster.render(assy, os.path.join(IMG_DIR, "正面.png"), yaw=0, pitch=88,
                  focus=(0, 0, 7), extent=26.5, w=1600, h=1600, shadow=False)
    raster.render([(tris(top), COLOR_TOP), (tris(ring), COLOR_RING), (tris(lens), COLOR_RING),
                   (tris(ir_window), COLOR_IR)],
                  os.path.join(IMG_DIR, "上壳.png"), yaw=-40, pitch=60,
                  focus=(0, 1, 9), extent=27, w=1400, h=1400)
    raster.render([(tris(bottom), COLOR_BOT), (tris(k1), COLOR_KEY), (tris(k2), COLOR_KEY)],
                  os.path.join(IMG_DIR, "下壳内腔.png"), yaw=26, pitch=58,
                  focus=(0, 0, 3), extent=27, w=1400, h=1400, shadow=False)
    raster.render([(tris(top), COLOR_TOP), (tris(pipe), COLOR_PIPE)],
                  os.path.join(IMG_DIR, "上壳内腔.png"), yaw=-26, pitch=-52,
                  focus=(0, 0, 10), extent=27, w=1400, h=1400)
    print("渲染完成 ->", IMG_DIR)


if __name__ == "__main__":
    main()
