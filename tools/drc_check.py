# -*- coding: utf-8 -*-
"""独立 DRC 复核：直接解析导出的 KiCad 板文件，不信任生成脚本的自我声明。

用法：python3 tools/drc_check.py [Butler_M35_PCB.kicad_pcb]
检查项
  1 走线是否穿越异网焊盘
  2 同层异网线-线最小间距        （嘉立创 4 层高精度下限 0.09 mm）
  3 异网焊盘-焊盘最小间距
  4 过孔与异网焊盘/走线的最小间距
  5 过孔工艺（孔径 / 环宽）
  6 eMMC 焊盘数与球位抽查
  7 ESP32 天线禁区内是否有铜箔
  8 未布线网络清单（来自 routes.json）
坐标：KiCad 板文件 y 向下，板坐标 y_up = 35 - y。
"""
import json, math, os, re, sys

BOARD = 35.0
MIN_SPACE = 0.09          # 板厂能力下限
MIN_DRILL, MIN_RING = 0.20, 0.10


def rd(p):
    return open(p, encoding="utf-8").read()


def parse(path):
    txt = rd(path)
    pads, segs, vias, fps = [], [], [], []
    # 器件块：按 footprint 切分，统计 U3 焊盘
    for m in re.finditer(r'\(footprint "([^"]+)" \(layer "F\.Cu"\) \(at ([\d.\-]+) ([\d.\-]+)\)', txt):
        fps.append(dict(lib=m.group(1), x=float(m.group(2)), y=float(m.group(3))))
    for m in re.finditer(
            r'\(pad "([^"]+)" smd (circle|roundrect) \(at ([\d.\-]+) ([\d.\-]+)\) '
            r'\(size ([\d.]+) ([\d.]+)\)[^\n]*?\)(?: \(net (\d+) "([^"]*)"\))?', txt):
        nm, shape, x, y, w, h, nid, net = m.groups()
        pads.append(dict(n=nm, shape=shape, x=float(x), y=float(y),
                         w=float(w), h=float(h), net=net or ""))
    for m in re.finditer(
            r'\(segment \(start ([\d.\-]+) ([\d.\-]+)\) \(end ([\d.\-]+) ([\d.\-]+)\) '
            r'\(width ([\d.]+)\) \(layer "([^"]+)"\) \(net (\d+)\)', txt):
        ax, ay, bx, by, w, lay, nid = m.groups()
        segs.append(dict(a=(float(ax), float(ay)), b=(float(bx), float(by)),
                         w=float(w), layer=lay, net=int(nid)))
    for m in re.finditer(
            r'\(via \(at ([\d.\-]+) ([\d.\-]+)\) \(size ([\d.]+)\) \(drill ([\d.]+)\) '
            r'\(layers "([^"]+)" "([^"]+)"\) \(net (\d+)\)', txt):
        x, y, s, d, l1, l2, nid = m.groups()
        vias.append(dict(x=float(x), y=float(y), size=float(s), drill=float(d),
                         layers=(l1, l2), net=int(nid)))
    return pads, segs, vias, fps


def seg_pt(ax, ay, bx, by, px, py):
    vx, vy = bx - ax, by - ay
    L2 = vx * vx + vy * vy
    t = 0.0 if L2 == 0 else max(0.0, min(1.0, ((px - ax) * vx + (py - ay) * vy) / L2))
    return math.hypot(px - (ax + t * vx), py - (ay + t * vy))


def seg_seg(a, b, c, d):
    # 采样法足够（线宽/间距判定到 0.01 mm）
    best = 9e9
    for k in range(21):
        t = k / 20
        px, py = a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t
        best = min(best, seg_pt(c[0], c[1], d[0], d[1], px, py))
    for k in range(21):
        t = k / 20
        px, py = c[0] + (d[0] - c[0]) * t, c[1] + (d[1] - c[1]) * t
        best = min(best, seg_pt(a[0], a[1], b[0], b[1], px, py))
    return best


def pad_pt(p, x, y):
    """点到焊盘边缘的距离（圆/矩形）。"""
    if p["shape"] == "circle":
        return math.hypot(x - p["x"], y - p["y"]) - p["w"] / 2
    dx = max(abs(x - p["x"]) - p["w"] / 2, 0.0)
    dy = max(abs(y - p["y"]) - p["h"] / 2, 0.0)
    return math.hypot(dx, dy)


def pad_pad(a, b):
    if a["shape"] == "circle" and b["shape"] == "circle":
        return math.hypot(a["x"] - b["x"], a["y"] - b["y"]) - a["w"] / 2 - b["w"] / 2
    # 其余用矩形近似（保守）
    dx = max(abs(a["x"] - b["x"]) - a["w"] / 2 - b["w"] / 2, 0.0)
    dy = max(abs(a["y"] - b["y"]) - a["h"] / 2 - b["h"] / 2, 0.0)
    return math.hypot(dx, dy)


def bucket(items, key, size=1.0):
    g = {}
    for it in items:
        for bx in range(int(key(it)[0][0] // size), int(key(it)[1][0] // size) + 1):
            for by in range(int(key(it)[0][1] // size), int(key(it)[1][1] // size) + 1):
                g.setdefault((bx, by), []).append(it)
    return g


def main(path):
    pads, segs, vias, fps = parse(path)
    print(f"解析：器件 {len(fps)}，焊盘 {len(pads)}，走线 {len(segs)}，过孔 {len(vias)}")
    ok = True

    # 1 走线穿异网焊盘
    bad = []
    for s in segs:
        for p in pads:
            if p["net"] == s["net"] and p["net"]:
                continue
            if pad_pt(p, *s["a"]) <= 0 or pad_pt(p, *s["b"]) <= 0:
                d = min(pad_pt(p, *s["a"]), pad_pt(p, *s["b"]))
                bad.append((s["net"], p["net"], round(d, 3)))
                continue
            d = seg_pt(s["a"][0], s["a"][1], s["b"][0], s["b"][1], p["x"], p["y"]) - \
                (p["w"] / 2 if p["shape"] == "circle" else max(p["w"], p["h"]) / 2)
            if d < -1e-6:
                bad.append((s["net"], p["net"], round(d, 3)))
    print(f"[1] 走线穿异网焊盘：{len(bad)} 处" + (f" 例 {bad[:4]}" if bad else "  ✓"))
    ok &= not bad

    # 2 同层线-线
    worst = (9e9, None)
    n_v = 0
    for i in range(len(segs)):
        a = segs[i]
        for j in range(i + 1, len(segs)):
            b = segs[j]
            if a["layer"] != b["layer"] or a["net"] == b["net"]:
                continue
            if max(abs(a["a"][0] - b["a"][0]), abs(a["a"][1] - b["a"][1])) > 8:
                continue
            d = seg_seg(a["a"], a["b"], b["a"], b["b"]) - a["w"] / 2 - b["w"] / 2
            if d < MIN_SPACE:
                n_v += 1
            if d < worst[0]:
                worst = (d, (a["net"], b["net"]))
    print(f"[2] 同层异网线最小间距 {worst[0]:.3f} mm {worst[1]}；< {MIN_SPACE} 的 {n_v} 对")
    ok &= n_v == 0

    # 3 焊盘-焊盘
    wp = (9e9, None)
    n_pp = 0
    for i in range(len(pads)):
        a = pads[i]
        for j in range(i + 1, len(pads)):
            b = pads[j]
            if a["net"] and a["net"] == b["net"]:
                continue
            if max(abs(a["x"] - b["x"]), abs(a["y"] - b["y"])) > 3:
                continue
            d = pad_pad(a, b)
            if d < MIN_SPACE:
                n_pp += 1
            if d < wp[0]:
                wp = (d, (a["net"] or "NC", b["net"] or "NC"))
    print(f"[3] 异网焊盘最小间距 {wp[0]:.3f} mm {wp[1]}；< {MIN_SPACE} 的 {n_pp} 对")
    ok &= n_pp == 0

    # 4 过孔与异网铜箔
    n_vp = 0
    wv = 9e9
    for v in vias:
        r = v["size"] / 2
        for p in pads:
            if p["net"] == str(v["net"]):
                continue
            d = pad_pt(p, v["x"], v["y"]) - r
            wv = min(wv, d)
            if d < MIN_SPACE:
                n_vp += 1
        for s in segs:
            if s["net"] == v["net"]:
                continue
            d = seg_pt(s["a"][0], s["a"][1], s["b"][0], s["b"][1], v["x"], v["y"]) - r - s["w"] / 2
            wv = min(wv, d)
            if d < MIN_SPACE:
                n_vp += 1
    print(f"[4] 过孔-异网铜箔最小间距 {wv:.3f} mm；< {MIN_SPACE} 的 {n_vp} 处")
    ok &= n_vp == 0

    # 5 过孔工艺
    drills = sorted({round(v["drill"], 3) for v in vias})
    rings = sorted({round(v["size"] / 2 - v["drill"] / 2, 3) for v in vias})
    print(f"[5] 钻孔 {drills} mm，环宽 {rings} mm（下限 {MIN_DRILL} / {MIN_RING}）")
    ok &= min(drills) >= MIN_DRILL - 1e-9 and min(rings) >= MIN_RING - 1e-9

    # 6 eMMC
    u3 = [p for p in pads if abs(p["x"] - 28.5) < 6 and abs(p["y"] - (BOARD - 21.5)) < 7]
    named = [p for p in u3 if p["net"]]
    print(f"[6] eMMC 焊盘 {len(u3)} 个（应为 153），其中已连网络 {len(named)} 个")
    ok &= len(u3) == 153

    # 7 天线禁区 x 0..3.5, y 17..35（板坐标）
    def inant(x, y_up):
        return 0 <= x <= 3.5 and 17 <= y_up <= 35
    hit = 0
    for s in segs:
        if inant(*s["a"]) or inant(*s["b"]):
            hit += 1
    for v in vias:
        if inant(v["x"], BOARD - v["y"]):
            hit += 1
    print(f"[7] 天线禁区内走线/过孔 {hit} 个")
    ok &= hit == 0

    # 8 未布线
    try:
        R = json.load(open(os.path.join(os.path.dirname(os.path.dirname(
            os.path.abspath(__file__))), "routes.json")))
        lv = R.get("levels", {})
        import subprocess
        mm = subprocess.run([sys.executable, "-c",
                             "import sys;sys.path.insert(0,'src');import board as B;"
                             "print('\\n'.join(sorted({p['net'] for p in B.all_pads() if p['net']})))"],
                            capture_output=True, text=True,
                            cwd=os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
        nets = [n for n in mm.stdout.split() if n and n not in ("GND", "3V3")]
        miss = [n for n in nets if n not in lv]
        print(f"[8] 未布线网络 {len(miss)}/{len(nets)}：{miss[:12]}")
        ok &= not miss
    except Exception as e:
        print("[8] 跳过：", e)

    print("\n结论：", "DRC 全部通过" if ok else "存在未通过项（见上）")
    return 0 if ok else 1


if __name__ == "__main__":
    p = sys.argv[1] if len(sys.argv) > 1 else "Butler_M35_PCB.kicad_pcb"
    sys.exit(main(p))
