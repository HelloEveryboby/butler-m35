# -*- coding: utf-8 -*-
"""网格布线：0.05mm 栅格 / 8 方向 A* / 双层 F.Cu + B.Cu / 过孔 0.2-0.1"""
import heapq, json, math, time
import numpy as np
import board as B

G = 0.05
N = 720
CLR = 0.10

occ = np.full((2, N, N), -1, np.int16)     # 铜箔归属
d15 = np.full((2, N, N), -1, np.int16)     # 膨胀 0.15，-3 多网络
d30 = np.full((2, N, N), -1, np.int16)     # 膨胀 0.30
d10 = np.full((2, N, N), -1, np.int16)     # 膨胀 0.10（BGA 区松弛）
BASE = np.full((2, N, N), -1, np.int16)    # 禁区（板边/天线）


def ix(x): return int(round(x / G))


def _apply(sub, hit, val):
    if val == -2:
        sub[hit] = -2
    else:
        cur = sub[hit]
        cur[(cur == -1)] = val
        cur[(cur != val)] = -3
        sub[hit] = cur


def mark_disc(L, x, y, r, val, tar):
    i0, i1 = max(0, ix(x - r)), min(N - 1, ix(x + r))
    j0, j1 = max(0, ix(y - r)), min(N - 1, ix(y + r))
    xs = np.arange(i0, i1 + 1) * G
    ys = np.arange(j0, j1 + 1) * G
    d2 = (xs[None, :] - x) ** 2 + (ys[:, None] - y) ** 2
    _apply(tar[L, j0:j1 + 1, i0:i1 + 1], d2 <= r * r, val)


def mark_rect(L, x0, y0, x1, y1, val, tar):
    i0, i1 = max(0, ix(x0)), min(N - 1, ix(x1))
    j0, j1 = max(0, ix(y0)), min(N - 1, ix(y1))
    sub = tar[L, j0:j1 + 1, i0:i1 + 1]
    if val == -2:
        sub[:] = -2
    else:
        _apply(sub, np.ones(sub.shape, bool), val)


# 禁区：板边 0.5mm（天线净空只约束铺铜，不拦走线，见 zones.py / export.py）
for L in (0, 1):
    for tar in (occ, d15, d30, d10, BASE):
        mark_rect(L, -1, -1, 37, 0.5, -2, tar)
        mark_rect(L, -1, 34.5, 37, 36, -2, tar)
        mark_rect(L, -1, -1, 0.5, 36, -2, tar)
        mark_rect(L, 34.5, -1, 36, 36, -2, tar)

PADS = B.all_pads()
NETS = {}
for p in PADS:
    if p["net"]:
        NETS.setdefault(p["net"], []).append(p)
NID = {n: i for i, n in enumerate(sorted(NETS))}
PLANE = {"GND", "3V3"}

# 天线净空：左壁中部 8.3×6 mm，只允许 RF 网络进入
ANT = np.zeros((N, N), bool)
_ai0, _ai1 = ix(0.5), ix(8.8)
_aj0, _aj1 = ix(18.0), ix(24.0)
ANT[_aj0:_aj1 + 1, _ai0:_ai1 + 1] = True
RF_OK = {NID[n] for n in ("RF_50", "RF_50_M", "RF_ANT") if n in NID}
WIDE = {"VBAT": 0.40, "VBUS": 0.40, "SW": 0.40, "SPK_P": 0.40, "SPK_N": 0.40,
        "CC1": 0.30, "CC2": 0.30, "NTC": 0.25, "RF_50": 0.20, "RF_50_M": 0.20,
        "RF_ANT": 0.20, "LED_R": 0.15, "LED_G": 0.15,
        "LED_W1": 0.15, "LED_W2": 0.15, "LED_W3": 0.15, "PWR_KEY": 0.15}

for p in PADS:
    if not p["net"]:
        continue
    nid = NID[p["net"]]
    if p["shape"] == "circ":
        mark_disc(0, p["x"], p["y"], p["w"] / 2, nid, occ)
        for L in (0, 1):
            mark_disc(L, p["x"], p["y"], p["w"] / 2 + 0.15, nid, d15)
            mark_disc(L, p["x"], p["y"], p["w"] / 2 + 0.10, nid, d10)
            mark_disc(L, p["x"], p["y"], p["w"] / 2 + 0.30, nid, d30)
    else:
        mark_rect(0, p["x"] - p["w"] / 2, p["y"] - p["h"] / 2,
                  p["x"] + p["w"] / 2, p["y"] + p["h"] / 2, nid, occ)
        for L in (0, 1):
            mark_rect(L, p["x"] - p["w"] / 2 - 0.15, p["y"] - p["h"] / 2 - 0.15,
                      p["x"] + p["w"] / 2 + 0.15, p["y"] + p["h"] / 2 + 0.15, nid, d15)
            mark_rect(L, p["x"] - p["w"] / 2 - 0.10, p["y"] - p["h"] / 2 - 0.10,
                      p["x"] + p["w"] / 2 + 0.10, p["y"] + p["h"] / 2 + 0.10, nid, d10)
            mark_rect(L, p["x"] - p["w"] / 2 - 0.30, p["y"] - p["h"] / 2 - 0.30,
                      p["x"] + p["w"] / 2 + 0.30, p["y"] + p["h"] / 2 + 0.30, nid, d30)

DIRS = [(1, 0, 1.0), (-1, 0, 1.0), (0, 1, 1.0), (0, -1, 1.0),
        (1, 1, 1.4142), (1, -1, 1.4142), (-1, 1, 1.4142), (-1, -1, 1.4142)]
VIA = 30.0

SEGS = []
VIAS = []


RELAX = [False]


def passable(L, i, j, nid, wide):
    if ANT[j, i] and nid not in RF_OK:
        return False
    t = d30 if wide else (d10 if RELAX[0] else d15)
    v = t[L, j, i]
    if v == -2:
        return False
    if v == -1 or v == nid:
        return True
    if v == -3 and RELAX[0] >= 2:
        # 第三档只放松间距，绝不允许实际铜箔重叠/短路
        o = occ[L, j, i]
        return o == -1 or o == nid
    return False


def via_free(i, j, nid):
    for L in (0, 1):
        v = d30[L, j, i]
        if v != -1 and v != nid:
            return False
    return True


def pad_cells(p):
    hx, hy = max(p["w"] / 2, 0.02), max(p["h"] / 2, 0.02)
    i0, i1 = ix(p["x"] - hx), ix(p["x"] + hx)
    j0, j1 = ix(p["y"] - hy), ix(p["y"] + hy)
    return [(i, j) for i in range(i0, i1 + 1) for j in range(j0, j1 + 1)
            if 0 <= i < N and 0 <= j < N]


def astar(nid, seeds, goals, wide):
    gc = set(goals)
    ti = sum(i for i, _ in goals) / len(goals)
    tj = sum(j for _, j in goals) / len(goals)
    INF = 1e18
    d = [np.full((N, N), INF, np.float32), np.full((N, N), INF, np.float32)]
    pq = []
    for s0 in seeds:
        L0, i, j = s0
        d[L0][j, i] = 0.0
        pq.append((0.0, L0, i, j))
    heapq.heapify(pq)
    parent = {}
    while pq:
        f, L, i, j = heapq.heappop(pq)
        if f - hv(i, j, ti, tj) > d[L][j, i] + 1e-4:
            continue
        if (i, j) in gc:
            path = [(L, i, j)]
            k = (L, i, j)
            while k in parent:
                k = parent[k]
                path.append(k)
            path.reverse()
            return path
        g = d[L][j, i]
        for dx, dy, c in DIRS:
            ni, nj = i + dx, j + dy
            if not (0 <= ni < N and 0 <= nj < N) or not passable(L, ni, nj, nid, wide):
                continue
            nd = g + c
            if nd < d[L][nj, ni] - 1e-6:
                d[L][nj, ni] = nd
                parent[(L, ni, nj)] = (L, i, j)
                heapq.heappush(pq, (nd + hv(ni, nj, ti, tj), L, ni, nj))
        oL = 1 - L
        if passable(oL, i, j, nid, wide) and via_free(i, j, nid):
            nd = g + VIA
            if nd < d[oL][j, i] - 1e-6:
                d[oL][j, i] = nd
                parent[(oL, i, j)] = (L, i, j)
                heapq.heappush(pq, (nd + hv(i, j, ti, tj), oL, i, j))
    return None


def hv(i, j, ti, tj):
    dx, dy = abs(i - ti), abs(j - tj)
    return max(dx, dy) + 0.4142 * min(dx, dy)


def stamp(net, L, ax, ay, bx, by, w):
    nid = NID[net]
    steps = max(1, int(round(max(abs(bx - ax), abs(by - ay)) / G)))
    for s in range(steps + 1):
        t = s / steps
        x = ax + (bx - ax) * t
        y = ay + (by - ay) * t
        mark_disc(L, x, y, max(w / 2, 0.02), nid, occ)
        mark_disc(L, x, y, w / 2 + CLR, nid, d15)
        mark_disc(L, x, y, w / 2 + 0.2, nid, d30)


def add_via(net, x, y):
    nid = NID[net]
    for L in (0, 1):
        mark_disc(L, x, y, 0.1, nid, occ)
        mark_disc(L, x, y, 0.25, nid, d15)
        mark_disc(L, x, y, 0.40, nid, d30)
    VIAS.append((round(x, 3), round(y, 3), net))


def emit(net, path, w):
    segs, vias = [], []
    cur = path[0]
    start = cur
    prevdir = None
    for q in path[1:]:
        if q[0] != cur[0]:
            if (start[1], start[2]) != (cur[1], cur[2]):
                segs.append((net, cur[0], start[1] * G, start[2] * G, cur[1] * G, cur[2] * G, w))
            vias.append((cur[1] * G, cur[2] * G))
            start = q
            cur = q
            prevdir = None
            continue
        dd = (q[1] - cur[1], q[2] - cur[2])
        if prevdir is not None and dd != prevdir:
            segs.append((net, q[0], start[1] * G, start[2] * G, cur[1] * G, cur[2] * G, w))
            start = cur
        prevdir = dd
        cur = q
    if (start[1], start[2]) != (cur[1], cur[2]):
        segs.append((net, cur[0], start[1] * G, start[2] * G, cur[1] * G, cur[2] * G, w))
    return segs, vias


def commit(net, segs, vias, extra_vias=()):
    for (n, L, ax, ay, bx, by, w) in segs:
        stamp(n, L, ax, ay, bx, by, w)
        SEGS.append((n, L, round(ax, 3), round(ay, 3), round(bx, 3), round(by, 3), w))
    for (x, y) in list(vias) + list(extra_vias):
        add_via(net, x, y)


DENSE = {"U3"}


def do_net(net, level=0):
    pads = NETS[net]
    if net in PLANE or len(pads) < 2:
        return True, [], [], []
    RELAX[0] = level
    w = WIDE.get(net, 0.10)
    nid = NID[net]
    segs, vias = [], []
    extra = []
    seeds_of = {}

    def seeds_for(p):
        if p["ref"] in DENSE and p["net"] in SIGNAL:
            # BGA 球居中打孔（盘中孔），从底层出发
            cx, cy = p["x"], p["y"]
            c = (1, ix(cx), ix(cy))
            if p["ref"] not in seeds_of.setdefault("via", []):
                extra.append((round(cx, 3), round(cy, 3)))
                seeds_of["via"].append(p["ref"] + p["n"])
            return [c]
        return [(0, i, j) for (i, j) in pad_cells(p)]

    done = [pads[0]]
    rest = pads[1:]
    while rest:
        best = min(rest, key=lambda q: min(math.dist((q["x"], q["y"]), (p["x"], p["y"])) for p in done))
        seeds = []
        for p in done:
            seeds += seeds_for(p)
        gcells = pad_cells(best)
        goals = [(0, i, j) for (i, j) in gcells]
        if best["ref"] in DENSE and best["net"] in SIGNAL:
            extra.append((round(best["x"], 3), round(best["y"], 3)))
            goals = [(1, ix(best["x"]), ix(best["y"]))]
        path = astar(nid, seeds, set((i, j) for (_, i, j) in goals), w > 0.12)
        if not path:
            return False, [], [], []
        s_, v_ = emit(net, path, w)
        segs += s_
        vias += v_
        done.append(best)
        rest.remove(best)
    return True, segs, vias, extra


SIGNAL = {n for n in NETS if n not in PLANE}
PLANEHINT = {}


ORDER = ["RF_50", "RF_50_M", "RF_ANT", "PWR_KEY", "VBAT", "EMMC_RST",
         "LED_R", "LED_G", "LED_W1", "LED_W2", "LED_W3",
         "I2C_SDA", "I2C_SCL", "VBUS", "SPK_P", "SPK_N", "USB_DP", "USB_DM",
         "EMMC_CLK", "EMMC_CMD", "EMMC_D0", "EMMC_D1", "EMMC_D2", "EMMC_D3",
         "CAM_XCLK", "CAM_PCLK", "CAM_VSYNC", "CAM_HREF", "CAM_D0", "CAM_D1",
         "CAM_D2", "CAM_D3", "CAM_D4", "CAM_D5", "CAM_D6", "CAM_D7",
         "I2S_BCLK", "I2S_WS", "I2S_SD_IN", "I2S_SD_OUT",
         "FLASH_CS", "FLASH_CLK", "FLASH_D0", "FLASH_D1", "FLASH_D2", "FLASH_D3",
         "XTAL_IN", "XTAL_OUT", "USB_DP_S", "USB_DM_S", "CHIP_PU", "BOOT_BTN",
         "KEY1", "KEY2", "SW", "VOS", "ISET", "ILIM", "NTC",
         "CHG_STAT", "FUEL_ALRT", "IOX_INT", "IMU_INT1", "IMU_INT2",
         "CC1", "CC2", "UART_TX", "UART_RX",
         "CAM_PWDN", "CAM_RST", "EMMC_DS"]

if __name__ == "__main__":
    t0 = time.time()
    sig = [n for n in ORDER if n in NETS and n not in PLANE]
    sig += [n for n in NETS if n not in ORDER and n not in PLANE]
    fail = sig[:]
    levels = {}
    for level in (0, 1, 2):
        nxt = []
        for n in fail:
            ok, segs, vias, extra = do_net(n, level)
            if ok:
                commit(n, segs, vias, extra_vias=extra)
                levels[n] = level
            else:
                nxt.append(n)
        print("level", level, "剩余失败", len(nxt), nxt[:12], "耗时", round(time.time() - t0, 1))
        fail = nxt
    json.dump(dict(segs=[[s[0], s[1]] + [round(v, 3) for v in s[2:]] for s in SEGS],
                   vias=[[round(v[0], 3), round(v[1], 3), v[2]] for v in VIAS],
                   levels=levels),
              open("routes.json", "w"), ensure_ascii=False)
    print("线段", len(SEGS), "过孔", len(VIAS), "总耗时", round(time.time() - t0, 1))
    lv2 = sorted(n for n, l in levels.items() if l == 2)
    print("level 2 网络", len(lv2), lv2)
