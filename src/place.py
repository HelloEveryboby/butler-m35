# -*- coding: utf-8 -*-
"""小器件自动摆放：按网络焊盘取目标点，在全板网格进行 best-fit 搜索。"""
import json, math, sys
import numpy as np
import model as M

G = 0.1
N = int(36 / G)
occ = np.zeros((N, N), bool)


def cells(x0, y0, x1, y1):
    i0 = max(0, int(x0 / G)); i1 = min(N - 1, int(x1 / G))
    j0 = max(0, int(y0 / G)); j1 = min(N - 1, int(y1 / G))
    return slice(j0, j1 + 1), slice(i0, i1 + 1)


def mark(x0, y0, x1, y1):
    occ[cells(x0, y0, x1, y1)] = True


def free(x0, y0, x1, y1):
    return not occ[cells(x0, y0, x1, y1)].any()


def rot(px, py, deg):
    a = math.radians(deg)
    return px * math.cos(a) - py * math.sin(a), px * math.sin(a) + py * math.cos(a)


def extents(c, rot_deg):
    w, h = c["body"]
    if rot_deg in (90, 270):
        w, h = h, w
    return w, h


# 板边与 ESP32-S3-WROOM-1 板载天线左侧外伸净空先占位。
mark(0, 0, 0.55, 35); mark(34.45, 0, 35, 35)
mark(0, 0, 35, 0.55); mark(0, 34.45, 35, 35)
mark(0.0, 17.0, 3.5, 35.0)         # 四层禁铜，模组本体天线位于左板边之外

# NFC 晶振/EMC/匹配和灯带位置固定；匹配器件成组靠近 J4，不参与自动摆放。
FIXED = {"D2", "D3", "D4", "D5", "C23", "C24", "L3", "L4",
         "C29", "C30", "C31", "C32", "C33", "C34", "C35", "C36", "C41", "C25", "C44", "C45", "R47", "R48"}
AUTO = {c["ref"] for c in M.C.values()
        if c["body"][0] * c["body"][1] <= 1.6 and len(c["pads"]) == 2
        and c["ref"] not in FIXED}

# 所有非自动器件都占据本体和焊盘，包括多脚 LED、单焊盘测试点及固定匹配器件。
for _c in M.C.values():
    if _c["ref"] in AUTO:
        continue
    _w, _h = extents(_c, _c["rot"])
    _m = 0.10 if _c["ref"] in FIXED else 0.08
    mark(_c["cx"] - _w / 2 - _m, _c["cy"] - _h / 2 - _m,
         _c["cx"] + _w / 2 + _m, _c["cy"] + _h / 2 + _m)
    for _p in _c["pads"]:
        _dx, _dy = rot(_p["x"], _p["y"], _c["rot"])
        _pw, _ph = (_p["h"], _p["w"]) if _c["rot"] in (90, 270) else (_p["w"], _p["h"])
        mark(_c["cx"] + _dx - _pw / 2 - 0.05, _c["cy"] + _dy - _ph / 2 - 0.05,
             _c["cx"] + _dx + _pw / 2 + 0.05, _c["cy"] + _dy + _ph / 2 + 0.05)

# 每个网络的已固定焊盘坐标池
net_pads = {}
for c in M.C.values():
    if c["ref"] in AUTO:
        continue
    for p in c["pads"]:
        if p["net"]:
            dx, dy = rot(p["x"], p["y"], c["rot"])
            net_pads.setdefault(p["net"], []).append((c["cx"] + dx, c["cy"] + dy))

small = [c for c in M.C.values() if c["ref"] in AUTO]
# 专用信号网络先落位，3V3/GND 等可从平面取电的通用器件最后填缝。
small.sort(key=lambda c: min(len(net_pads.get(p["net"], [])) for p in c["pads"]))


def nearest(net, pos):
    pts = net_pads.get(net)
    if not pts:
        return 12.0
    return min(math.dist(pos, q) for q in pts)


placed = []
for c in small:
    n1, n2 = c["pads"][0]["net"], c["pads"][1]["net"]
    p1 = net_pads.get(n1) or [(c["cx"], c["cy"])]
    p2 = net_pads.get(n2) or [(c["cx"], c["cy"])]
    # 目标点：两个网络各自最近焊盘的中点（取组合代价最小的一对）
    best_t, best_d = None, 1e9
    for a in p1:
        for b in p2:
            t = ((a[0] + b[0]) / 2, (a[1] + b[1]) / 2)
            d = math.dist(a, t) + math.dist(b, t)
            if d < best_d:
                best_t, best_d = t, d
    tx, ty = best_t
    best = None
    # 全板粗网格 best-fit：优先填入已有器件旁的窄缝，避免最近点螺旋搜索
    # 过早把连续空闲区切碎；网络距离仍占主导，去耦电容不会因此远离所属器件。
    for iy in range(9, 341):
        y = iy * G
        for ix in range(9, 341):
            x = ix * G
            for rot_deg in (0, 90):
                w, h = extents(c, rot_deg)
                bx0, by0, bx1, by1 = x - w / 2 - 0.05, y - h / 2 - 0.05, x + w / 2 + 0.05, y + h / 2 + 0.05
                if not free(bx0, by0, bx1, by1):
                    continue
                okpad = True
                for p in c["pads"]:
                    dx, dy = rot(p["x"], p["y"], rot_deg)
                    pw, ph = (p["h"], p["w"]) if rot_deg in (90, 270) else (p["w"], p["h"])
                    if not free(x + dx - pw / 2 - 0.03, y + dy - ph / 2 - 0.03,
                                x + dx + pw / 2 + 0.03, y + dy + ph / 2 + 0.03):
                        okpad = False
                        break
                if not okpad:
                    continue
                surround = cells(bx0 - 0.2, by0 - 0.2, bx1 + 0.2, by1 + 0.2)
                touch = int(occ[surround].sum())
                cost = ((nearest(n1, (x, y)) + nearest(n2, (x, y))) * 0.9
                        + math.dist((x, y), (tx, ty)) * 0.3 - touch * 0.12)
                if best is None or cost < best[0]:
                    best = (cost, x, y, rot_deg)
    assert best, (c["ref"], f"已摆 {len(placed)} 个小器件", f"剩余网格 {int((~occ).sum())}")
    _, x, y, rot_deg = best
    c["cx"], c["cy"], c["rot"] = round(x, 2), round(y, 2), rot_deg
    w, h = extents(c, rot_deg)
    mark(x - w / 2 - 0.05, y - h / 2 - 0.05, x + w / 2 + 0.05, y + h / 2 + 0.05)
    for p in c["pads"]:
        dx, dy = rot(p["x"], p["y"], rot_deg)
        pw, ph = (p["h"], p["w"]) if rot_deg in (90, 270) else (p["w"], p["h"])
        mark(x + dx - pw / 2 - 0.03, y + dy - ph / 2 - 0.03, x + dx + pw / 2 + 0.03, y + dy + ph / 2 + 0.03)
        net_pads.setdefault(p["net"], []).append((x + dx, y + dy))
    placed.append((c["ref"], x, y, rot_deg))

out = {c["ref"]: [c["cx"], c["cy"], c["rot"]] for c in M.C.values()}
json.dump(out, open("placement.json", "w"), ensure_ascii=False, indent=1)
print("摆好", len(placed), "个阻容")
for r in placed[:8]:
    print(r)
