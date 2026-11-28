# -*- coding: utf-8 -*-
"""小器件自动摆放：按两个网络的最近焊盘取中点，螺旋搜索空位"""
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


# 板边、天线净空先占位
mark(0, 0, 0.55, 35); mark(34.45, 0, 35, 35)
mark(0, 0, 35, 0.55); mark(0, 34.45, 35, 35)
mark(0.5, 18.0, 8.8, 24.0)          # 射频净空（A1 在左壁中部，靠近 U1 射频脚）

# V1.3：射频匹配网络与灯带 LED 位置固定，不参与自动摆放
FIXED = {"C23", "C24", "L2", "R20", "D2", "D3", "D4", "D5"}
for _ref in FIXED:
    _c = M.C[_ref]
    _w, _h = extents(_c, _c["rot"])
    mark(_c["cx"] - _w / 2 - 0.15, _c["cy"] - _h / 2 - 0.15,
         _c["cx"] + _w / 2 + 0.15, _c["cy"] + _h / 2 + 0.15)

big = [c for c in M.C.values() if c["body"][0] * c["body"][1] > 1.6]
for c in big:
    w, h = extents(c, c["rot"])
    mark(c["cx"] - w / 2 - 0.12, c["cy"] - h / 2 - 0.12,
         c["cx"] + w / 2 + 0.12, c["cy"] + h / 2 + 0.12)

# 大器件焊盘（含 0.1 间隙）
for c in M.C.values():
    if c["body"][0] * c["body"][1] <= 1.6:
        continue
    for p in c["pads"]:
        dx, dy = rot(p["x"], p["y"], c["rot"])
        w, h = (p["h"], p["w"]) if c["rot"] in (90, 270) else (p["w"], p["h"])
        mark(c["cx"] + dx - w / 2 - 0.1, c["cy"] + dy - h / 2 - 0.1,
             c["cx"] + dx + w / 2 + 0.1, c["cy"] + dy + h / 2 + 0.1)

# 每个网络的焊盘坐标池
net_pads = {}
for c in M.C.values():
    for p in c["pads"]:
        if p["net"] and c["body"][0] * c["body"][1] > 1.6:
            dx, dy = rot(p["x"], p["y"], c["rot"])
            net_pads.setdefault(p["net"], []).append((c["cx"] + dx, c["cy"] + dy))

small = [c for c in M.C.values() if c["body"][0] * c["body"][1] <= 1.6
         and len(c["pads"]) == 2 and c["ref"] not in FIXED]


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
    for r in range(0, 80):
        for ang in range(0, 360, 30):
            x = tx + r * 0.12 * math.cos(math.radians(ang))
            y = ty + r * 0.12 * math.sin(math.radians(ang))
            if not (0.9 < x < 34.1 and 0.9 < y < 34.1):
                continue
            for rot_deg in (0, 90):
                w, h = extents(c, rot_deg)
                bx0, by0, bx1, by1 = x - w / 2 - 0.13, y - h / 2 - 0.13, x + w / 2 + 0.13, y + h / 2 + 0.13
                if not free(bx0, by0, bx1, by1):
                    continue
                # 焊盘铜箔留 0.1 间隙
                okpad = True
                for p in c["pads"]:
                    dx, dy = rot(p["x"], p["y"], rot_deg)
                    pw, ph = (p["h"], p["w"]) if rot_deg in (90, 270) else (p["w"], p["h"])
                    if not free(x + dx - pw / 2 - 0.1, y + dy - ph / 2 - 0.1,
                                x + dx + pw / 2 + 0.1, y + dy + ph / 2 + 0.1):
                        okpad = False
                        break
                if not okpad:
                    continue
                cost = (nearest(n1, (x, y)) + nearest(n2, (x, y))) * 1.8 + math.dist((x, y), (tx, ty))
                if best is None or cost < best[0]:
                    best = (cost, x, y, rot_deg)
        if best and r > 12:
            break
    assert best, c["ref"]
    _, x, y, rot_deg = best
    c["cx"], c["cy"], c["rot"] = round(x, 2), round(y, 2), rot_deg
    w, h = extents(c, rot_deg)
    mark(x - w / 2 - 0.13, y - h / 2 - 0.13, x + w / 2 + 0.13, y + h / 2 + 0.12)
    for p in c["pads"]:
        dx, dy = rot(p["x"], p["y"], rot_deg)
        pw, ph = (p["h"], p["w"]) if rot_deg in (90, 270) else (p["w"], p["h"])
        mark(x + dx - pw / 2 - 0.1, y + dy - ph / 2 - 0.1, x + dx + pw / 2 + 0.1, y + dy + ph / 2 + 0.1)
        net_pads.setdefault(p["net"], []).append((x + dx, y + dy))
    placed.append((c["ref"], x, y, rot_deg))

out = {c["ref"]: [c["cx"], c["cy"], c["rot"]] for c in M.C.values()}
json.dump(out, open("placement.json", "w"), ensure_ascii=False, indent=1)
print("摆好", len(placed), "个阻容")
for r in placed[:8]:
    print(r)
