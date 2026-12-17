# -*- coding: utf-8 -*-
"""eMMC 窗口框球阵扇出（fanout）。

背景：U3 是 0.50 mm 球距、0.22 mm 焊盘的窗口框球阵，球间通道净宽 0.28 mm。
0.10 mm 线 + 0.09 mm 间距正好塞满通道，因此
  * 信号球可以沿通道引出到阵列外，交给主布线器；
  * 电源球就地打 0.40/0.20 机械孔（不用盘中孔，也不用 HDI）。
本模块把这些"必做但通用 A* 做不了"的短线一次性算好，落盘 fanout.json，
由 route.py 当作既有铜箔吃进去，并把端点当作该网络的布线起点。

坐标：板坐标（mm，左下为原点，y 向上）。U3 固定 28.5 / 21.5，旋转 0。
"""
import json, math, os
import board as B

GAP = 0.09          # 允许的最小铜箔间距（嘉立创 4 层高精度 0.09 mm）
MARGIN = 0.005      # 数值余量，避免正好压在 0.09 上被判定为违规

# 信号球的手工扇出路线（U3 局部坐标，x 向右、y 向上，本体中心为原点）
# 值：(路径点列表, 说明)。终点即交给主布线器的锚点。
SIG_PATH = {
    "A3": ([(-2.25, 3.25), (-2.25, 4.35)], "DAT0 正上方出"),
    "A4": ([(-1.75, 3.25), (-1.75, 4.35)], "DAT1 正上方出"),
    "A5": ([(-1.25, 3.25), (-1.25, 4.35)], "DAT2 正上方出"),
    "B2": ([(-2.75, 2.75), (-3.00, 2.75), (-3.00, 4.35)], "DAT3 走 1 列/2 列通道向北"),
    "C2": ([-2.75, 2.25], "占位"),          # 下面重算（保持结构清晰）
    "M5": ([(-1.25, -2.25), (-1.50, -2.25), (-1.50, -4.35)], "CMD 走 4 列/5 列通道向南"),
    "M6": ([(-0.75, -2.25), (-0.50, -2.25), (-0.50, -4.35)], "CLK 走 6 列/7 列通道向南"),
    "K5": ([(-1.25, -1.25), (-1.25, -1.50), (-2.00, -1.50), (-2.00, -4.35)],
           "RSTN 先下、再走 3 列/4 列通道向南"),
}
SIG_PATH["C2"] = ([(-2.75, 2.25), (-2.50, 2.25), (-2.50, 4.35)], "VDDi 走 2 列/3 列通道向北")

VIA_D, VIA_DRILL = 0.40, 0.20
VIA_R = VIA_D / 2

DIR8 = [(1, 0), (-1, 0), (0, 1), (0, -1),
        (0.7071, 0.7071), (0.7071, -0.7071), (-0.7071, 0.7071), (-0.7071, -0.7071)]


def u3():
    return B.M.C["U3"]


def u3pads():
    """U3 焊盘的板坐标（B.all_pads 已做旋转/平移）。"""
    return [p for p in B.all_pads() if p["ref"] == "U3"]


def to_board(lx, ly):
    c = u3()
    return c["cx"] + lx, c["cy"] + ly


def pad_r(p):
    return max(p["w"], p["h"]) / 2


def others(net):
    return [p for p in B.all_pads() if p["net"] != net]


def seg_dist(ax, ay, bx, by, px, py):
    vx, vy = bx - ax, by - ay
    L2 = vx * vx + vy * vy
    t = 0.0 if L2 == 0 else max(0.0, min(1.0, ((px - ax) * vx + (py - ay) * vy) / L2))
    return math.hypot(px - (ax + t * vx), py - (ay + t * vy))


def check_stub(net, w, pts, extra_pads=None, extra_segs=None):
    """返回该折线与所有异网焊盘/异网铜箔的最小间距。"""
    worst = 9e9
    r = w / 2
    for (ax, ay), (bx, by) in zip(pts, pts[1:]):
        for p in others(net) + (extra_pads or []):
            d = seg_dist(ax, ay, bx, by, p["x"], p["y"]) - pad_r(p) - r
            worst = min(worst, d)
        for (n2, w2, q) in (extra_segs or []):
            if n2 == net:
                continue
            for (cx, cy), (dx, dy) in zip(q, q[1:]):
                # 线-线：取两端点距离的保守下界（方向不同也不会更近）
                d = min(seg_dist(ax, ay, bx, by, cx, cy),
                        seg_dist(ax, ay, bx, by, dx, dy),
                        seg_dist(cx, cy, dx, dy, ax, ay),
                        seg_dist(cx, cy, dx, dy, bx, by)) - w2 / 2 - r
                worst = min(worst, d)
    return worst


def build():
    segs, vias, anchors, notes = [], [], {}, []
    segs_chk = []

    # ---------------- 1. 信号球：手工通道扇出
    for ball, (lp, note) in SIG_PATH.items():
        pad = next(p for p in u3pads() if p["n"] == ball)
        net = pad["net"]
        pts = [to_board(x, y) for (x, y) in lp]
        for a, b in zip(pts, pts[1:]):
            segs.append([net, 0, round(a[0], 3), round(a[1], 3),
                         round(b[0], 3), round(b[1], 3), 0.10])
        segs_chk.append((net, 0.10, pts))
        anchors.setdefault(net, []).append(
            dict(ref="U3", n=ball, x=round(pts[-1][0], 3), y=round(pts[-1][1], 3)))
        notes.append(f"{ball} {net}: {note}")

    # ---------------- 2. 电源/地球：就地打 0.40 机械孔接到平面
    # 每颗球朝 8 个方向找第一个放得下过孔(0.45 mm 偏移)且不与任何焊盘冲突的位置。
    placed = {n: 0 for n in ("GND", "3V3")}
    for pad in u3pads():
        net = pad["net"]
        if net not in ("GND", "3V3") or placed[net] >= 8:
            continue
        if pad_r(pad) > 0.15:            # 只处理 0.22 的球
            continue
        best = None
        for (dx, dy) in DIR8:
            cx, cy = pad["x"] + dx * 0.45, pad["y"] + dy * 0.45
            # 过孔本体不得碰任何其它网络焊盘
            if any(math.hypot(cx - q["x"], cy - q["y"]) < VIA_R + pad_r(q) + GAP + MARGIN
                   for q in others(net)):
                continue
            # 也不得压在别的电源球焊盘上（同网络可以，但并孔没意义）
            if any(math.hypot(cx - q["x"], cy - q["y"]) < VIA_R + pad_r(q) + GAP
                   for q in u3pads() if q["n"] != pad["n"] and q["net"] != net):
                continue
            # 引线（0.10）不能蹭到别的球
            d = check_stub(net, 0.10, [(pad["x"], pad["y"]), (cx, cy)], extra_segs=segs_chk)
            if d < GAP + MARGIN:
                continue
            # 过孔本体也不能压到已经布好的扇出线/过孔
            bad = False
            for (n2, w2, pts) in segs_chk:
                if n2 == net:
                    continue
                for (ax, ay), (bx, by) in zip(pts, pts[1:]):
                    if seg_dist(ax, ay, bx, by, cx, cy) - w2 / 2 - VIA_R < GAP + MARGIN:
                        bad = True
            for (vx, vy, vn) in vias:
                if vn != net and math.hypot(cx - vx, cy - vy) - VIA_D < GAP + MARGIN:
                    bad = True
            if bad:
                continue
            # 过孔整体要落在 U3 本体里，避免跑到别的器件中间
            if abs(cx - u3()["cx"]) > 5.4 or abs(cy - u3()["cy"]) > 6.1:
                continue
            best = (cx, cy, d)
            break
        if not best:
            continue
        cx, cy, d = best
        segs.append([net, 0, round(pad["x"], 3), round(pad["y"], 3),
                     round(cx, 3), round(cy, 3), 0.10])
        segs_chk.append((net, 0.10, [(pad["x"], pad["y"]), (cx, cy)]))
        vias.append([round(cx, 3), round(cy, 3), net])
        placed[net] += 1
        notes.append(f"{pad['n']} {net}: 0.40/0.20 过孔接平面，间距 {d:.3f}")

    # ---------------- 3. 全板复核
    worst = 9e9
    for (net, w, pts) in segs_chk:
        worst = min(worst, check_stub(net, w, pts, extra_segs=[s for s in segs_chk if s is not pts]))
    for (x, y, net) in vias:
        for q in others(net):
            worst = min(worst, math.hypot(x - q["x"], y - q["y"]) - pad_r(q) - VIA_R)
        for (n2, w2, pts) in segs_chk:
            if n2 == net:
                continue
            for (ax, ay), (bx, by) in zip(pts, pts[1:]):
                worst = min(worst, seg_dist(ax, ay, bx, by, x, y) - w2 / 2 - VIA_R + 0.0)
    return dict(segs=segs, vias=vias, anchors=anchors, notes=notes, worst=round(worst, 4))


if __name__ == "__main__":
    r = build()
    out = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "fanout.json")
    json.dump(dict(segs=r["segs"], vias=r["vias"], anchors=r["anchors"]),
              open(out, "w"), ensure_ascii=False)
    print("扇出：线段", len(r["segs"]), "过孔", len(r["vias"]),
          "锚点", sum(len(v) for v in r["anchors"].values()))
    print("全板最小间距", r["worst"], "mm（要求 ≥ 0.09）")
    for n in r["notes"]:
        print("  ", n)
