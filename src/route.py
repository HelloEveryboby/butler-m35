# -*- coding: utf-8 -*-
"""网格布线：0.05mm 栅格 / 8 方向 A* / 双层 F.Cu + B.Cu / 过孔 0.2-0.1"""
import heapq, json, math, sys, time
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


# 禁区：板边 0.5mm；WROOM 天线区的额外四层禁走线约束见下方 ANT。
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
NETS_BY_ID = {i: n for n, i in NID.items()}
PLANE = {"GND", "3V3"}

# WROOM-1 集成天线从左侧外伸；板内四层净空禁止所有新增走线。
ANT = np.zeros((N, N), bool)
_ai0, _ai1 = ix(0.0), ix(3.5)
_aj0, _aj1 = ix(17.0), ix(35.0)
ANT[_aj0:_aj1 + 1, _ai0:_ai1 + 1] = True
WIDE = {"VBAT": 0.50, "VBUS": 0.40, "VSYS": 0.60, "SW": 0.50,
        "SPK_P": 0.40, "SPK_N": 0.40, "CC1": 0.30, "CC2": 0.30, "NTC": 0.25,
        "IR_LED_A": 0.30, "IR_LED_K": 0.30, "IR_TX": 0.15, "IR_RX": 0.15,
        "NFC_TX1": 0.20, "NFC_TX2": 0.20, "NFC_EMC1": 0.20, "NFC_EMC2": 0.20,
        "NFC_M1": 0.20, "NFC_M2": 0.20, "NFC_ANT_P": 0.20, "NFC_ANT_N": 0.20,
        "LED_R": 0.15, "LED_G": 0.15, "LED_W1": 0.15, "LED_W2": 0.15,
        "LED_W3": 0.15, "PWR_KEY": 0.15}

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
FIXED_CU = occ.copy()               # 固定焊盘/板边；诊断拆线时也不得穿越异网焊盘
VIA = 30.0

SEGS = []
VIAS = []


RELAX = [False]
PHYS = [None]
VIA_PHYS = [None]


def physical_block(nid, w):
    """按实际铜箔栅格膨胀新线半径，供最后档安全地放松设计间距。"""
    src = (occ != -1) & (occ != nid)       # 含板边 -2，绝不含当前网络
    out = np.zeros(src.shape, bool)
    # occ 的占据栅格是方形；额外覆盖 1 个栅格，避免仅检查中心点造成边缘短路。
    r = int(math.ceil((w / 2 + 1.0 * G) / G))
    for dy in range(-r, r + 1):
        for dx in range(-r, r + 1):
            if dx * dx + dy * dy > r * r:
                continue
            tx0, tx1 = max(0, -dx), min(N, N - dx)
            ty0, ty1 = max(0, -dy), min(N, N - dy)
            sx0, sx1 = tx0 + dx, tx1 + dx
            sy0, sy1 = ty0 + dy, ty1 + dy
            out[:, ty0:ty1, tx0:tx1] |= src[:, sy0:sy1, sx0:sx1]
    return out


def passable(L, i, j, nid, wide):
    if ANT[j, i]:
        return False
    if RELAX[0] >= 3:
        # 仅用于诊断真实阻挡者：已有走线可记录穿越，固定异网焊盘绝不可穿越。
        fixed = FIXED_CU[L, j, i]
        return occ[L, j, i] != -2 and (fixed == -1 or fixed == nid)
    if RELAX[0] >= 2:
        # 最后一档只省略网络间距规则，仍按实际线宽避开全部异网铜箔。
        return not PHYS[0][L, j, i]
    t = d30 if wide else (d10 if RELAX[0] else d15)
    v = t[L, j, i]
    if v == -2:
        return False
    return v == -1 or v == nid


def via_free(i, j, nid):
    if RELAX[0] >= 3:
        for L in (0, 1):
            fixed = FIXED_CU[L, j, i]
            if occ[L, j, i] == -2 or (fixed != -1 and fixed != nid):
                return False
        return True
    if RELAX[0] >= 2:
        return not VIA_PHYS[0][0, j, i] and not VIA_PHYS[0][1, j, i]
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
    gc = set(goals)                 # (层, i, j)：普通 SMD 焊盘必须回到 F.Cu
    ti = sum(i for _, i, _ in goals) / len(goals)
    tj = sum(j for _, _, j in goals) / len(goals)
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
        if (L, i, j) in gc:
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
            if RELAX[0] >= 3:
                owner = occ[L, nj, ni]
                if owner != -1 and owner != nid:
                    nd += 80.0
            if nd < d[L][nj, ni] - 1e-6:
                d[L][nj, ni] = nd
                parent[(L, ni, nj)] = (L, i, j)
                heapq.heappush(pq, (nd + hv(ni, nj, ti, tj), L, ni, nj))
        oL = 1 - L
        if passable(oL, i, j, nid, wide) and via_free(i, j, nid):
            nd = g + VIA
            if RELAX[0] >= 3 and ((occ[0, j, i] != -1 and occ[0, j, i] != nid)
                                  or (occ[1, j, i] != -1 and occ[1, j, i] != nid)):
                nd += 80.0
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
        mark_disc(L, x, y, w / 2 + 0.10, nid, d10)
        mark_disc(L, x, y, w / 2 + CLR, nid, d15)
        mark_disc(L, x, y, w / 2 + 0.30, nid, d30)


def add_via(net, x, y):
    nid = NID[net]
    for L in (0, 1):
        mark_disc(L, x, y, 0.15, nid, occ)
        mark_disc(L, x, y, 0.25, nid, d10)
        mark_disc(L, x, y, 0.25, nid, d15)
        mark_disc(L, x, y, 0.50, nid, d30)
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


def rebuild_grids():
    """拆线后重建 occ / d10 / d15 / d30：先恢复焊盘 + 板边，再按当前 SEGS / VIAS 重新打标。"""
    occ[:] = -1
    for a in (d15, d10, d30):
        a[:] = -1
    occ[:, :, 0] = -2; occ[:, :, -1] = -2
    occ[:, 0, :] = -2; occ[:, -1, :] = -2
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
    for (n, L, ax, ay, bx, by, w) in SEGS:
        stamp(n, L, ax, ay, bx, by, w)
    for (x, y, net) in VIAS:
        nid = NID[net]
        for L in (0, 1):
            mark_disc(L, x, y, 0.15, nid, occ)
            mark_disc(L, x, y, 0.25, nid, d10)
            mark_disc(L, x, y, 0.25, nid, d15)
            mark_disc(L, x, y, 0.50, nid, d30)


def scan_crossings(segs, net):
    """按实际线宽扫描铜带，统计附近/穿越的异网，返回 [(net, count)] 降序。"""
    from collections import Counter
    nid = NID[net]
    cnt = Counter()
    for (n, L, ax, ay, bx, by, w) in segs:
        # level 2 的 PHYS 同样按 w/2 + 1 栅格膨胀；只查中心线会漏掉宽线近旁阻挡。
        r = int(math.ceil((w / 2 + G) / G))
        steps = max(1, int(round(max(abs(bx - ax), abs(by - ay)) / (G * 0.5))))
        for s in range(steps + 1):
            t = s / steps
            gx, gy = ix(ax + (bx - ax) * t), ix(ay + (by - ay) * t)
            for dy in range(-r, r + 1):
                for dx in range(-r, r + 1):
                    if dx * dx + dy * dy > r * r:
                        continue
                    xx, yy = gx + dx, gy + dy
                    if 0 <= xx < N and 0 <= yy < N:
                        v = int(occ[L, yy, xx])
                        if v > 0 and v != nid and v in NETS_BY_ID:
                            cnt[NETS_BY_ID[v]] += 1
    return cnt.most_common()


DENSE = {"U3"}


def do_net(net, level=0):
    pads = NETS[net]
    if net in PLANE or len(pads) < 2:
        return True, [], [], []
    RELAX[0] = level
    w = WIDE.get(net, 0.10)
    nid = NID[net]
    PHYS[0] = physical_block(nid, w) if level == 2 else None
    VIA_PHYS[0] = physical_block(nid, 0.30) if level == 2 else None
    segs, vias = [], []
    extra = []
    seeds_of = {}

    def seeds_for(p):
        if p["ref"] in DENSE and p["net"] in SIGNAL:
            # BGA 球居中打孔（盘中孔），从底层出发；已有异网铜箔时不得强制打孔。
            cx, cy = p["x"], p["y"]
            vi, vj = ix(cx), ix(cy)
            if not via_free(vi, vj, nid):
                return []
            c = (1, vi, vj)
            key = p["ref"] + p["n"]
            if key not in seeds_of.setdefault("via", []):
                extra.append((round(cx, 3), round(cy, 3)))
                seeds_of["via"].append(key)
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
            vi, vj = ix(best["x"]), ix(best["y"])
            if not via_free(vi, vj, nid):
                return False, [], [], []
            extra.append((round(best["x"], 3), round(best["y"], 3)))
            goals = [(1, vi, vj)]
        path = astar(nid, seeds, goals, w > 0.12)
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


ORDER = ["VSYS", "VBAT", "SW", "NTC", "PWR_GATE", "PWR_HOLD", "PWR_KEY", "EMMC_RST",
         "NFC_ANT_P", "NFC_ANT_N", "NFC_M1", "NFC_M2", "NFC_EMC1", "NFC_EMC2",
         "NFC_TX1", "NFC_TX2", "NFC_RX", "NFC_VMID", "NFC_XTAL_IN", "NFC_XTAL_OUT",
         "PN532_RST", "PN532_IRQ", "SPK_N", "SPK_P",
         "LED_R", "LED_G", "LED_W1", "LED_W2", "LED_W3",
         "IR_TX", "IR_GATE", "IR_LED_A", "IR_LED_K", "IR_RX", "IR_RX_VCC",
         "I2C_SDA", "I2C_SCL", "VBUS", "USB_DP", "USB_DM",
         "EMMC_CLK", "EMMC_CMD", "EMMC_D0", "EMMC_D1", "EMMC_D2", "EMMC_D3",
         "CAM_XCLK", "CAM_PCLK", "CAM_VSYNC", "CAM_HREF", "CAM_D0", "CAM_D1",
         "CAM_D2", "CAM_D3", "CAM_D4", "CAM_D5", "CAM_D6", "CAM_D7",
         "I2S_BCLK", "I2S_WS", "I2S_SD_IN", "I2S_SD_OUT",
         "USB_DP_S", "USB_DM_S", "CHIP_PU", "BOOT_BTN",
         "KEY1", "KEY2", "VOS", "ISET", "ILIM", "BUCK_SS",
         "CHG_STAT", "FUEL_ALRT", "IMU_INT1", "IMU_INT2", "CC1", "CC2",
         "CAM_PWDN", "CAM_RST", "EMMC_DS", "NFC_DVDD", "NFC_SVDD"]

if __name__ == "__main__":
    t0 = time.time()
    # 候选顺序：ORDER 中存在的信号网 + 其余按焊盘数降序（仅作同难度内的次级排序）
    sig = [n for n in ORDER if n in NETS and n not in PLANE]
    sig += sorted((n for n in NETS if n not in PLANE and n not in sig),
                  key=lambda n: (-len(NETS[n]), n))
    sig = list(dict.fromkeys(sig))          # 去重保序

    levels = {}
    if "--resume" in sys.argv:
        # 从上次结果续跑：SEGS/VIAS 条目均带网络名，可完整重建占用栅格。
        saved = json.load(open("routes.json"))
        SEGS[:] = [tuple(s) for s in saved["segs"]]
        VIAS[:] = [tuple(v) for v in saved["vias"]]
        levels = dict(saved["levels"])
        rebuild_grids()
        print("续跑：已布", len(levels), "条；待布",
              len([n for n in sig if n not in levels]), flush=True)
    else:
        def probe(n):
            """空板上探测该网能布通的最低 level（0/1/2）；都不通返回 None。
            只计算不提交，不污染 occ 网格，因此各网探测相互独立。"""
            for lvl in (0, 1, 2):
                ok, *_ = do_net(n, lvl)
                if ok:
                    return lvl
            return None

        print("探测各网络最低可布 level ...", flush=True)
        minlevel = {n: probe(n) for n in sig}
        impossible = [n for n, l in minlevel.items() if l is None]
        print("探测完成 耗时", round(time.time() - t0, 1),
              "不可布", len(impossible), impossible[:20], flush=True)

        # 最难（所需最低 level 最高）的先布，优先抢占空板通道；同难度按 sig 顺序。
        # 某网在后续被已布铜箔挡住时，从其最低 level 起逐级放宽到 2。
        ordered = sorted((n for n in sig if minlevel[n] is not None),
                         key=lambda n: (-minlevel[n], sig.index(n)))
        routed = 0
        for n in ordered:
            for level in range(minlevel[n], 3):
                ok, segs, vias, extra = do_net(n, level)
                if ok:
                    commit(n, segs, vias, extra_vias=extra)
                    levels[n] = level
                    routed += 1
                    break
            if routed % 10 == 0:
                print("已布", routed, "/", len(ordered), "耗时",
                      round(time.time() - t0, 1), flush=True)
    fail = [n for n in sig if n not in levels]

    def try_route(n, lo=0):
        for level in range(lo, 3):
            ok, segs, vias, extra = do_net(n, level)
            if ok:
                commit(n, segs, vias, extra_vias=extra)
                levels[n] = level
                return True
        return False

    # 拆线重布：对失败网用 level 3 诊断找出挡路的已布网，拆掉少量后先布失败网再补回。
    # level 0/1 不可能比 level 2 更容易成功，因此重布直接尝试 level 2，避免重复搜索。
    # 允许失败集合在轮次间交换；仅在结果完全不变时提前停止，并始终保留历史最好状态。
    RIPUP_ROUNDS = 8
    best_count = len(fail)
    best_state = (list(SEGS), list(VIAS), dict(levels), list(fail))
    for rnd in range(1, RIPUP_ROUNDS + 1):
        if not fail:
            break
        previous = list(fail)
        print("rip-up round", rnd, "待布", len(fail), flush=True)
        still = []
        for n in fail:
            blockers = []
            ok3, segs3, _, _ = do_net(n, 3)
            if ok3:
                blockers = [b for b, _ in scan_crossings(segs3, n) if b in levels]
            if not blockers:
                still.append(n)
                print("  ", n, "无可拆挡路网", flush=True)
                continue
            rip = sorted(blockers, key=lambda b: sum(1 for s in SEGS if s[0] == b))[:6]
            SEGS[:] = [s for s in SEGS if s[0] not in rip]
            VIAS[:] = [v for v in VIAS if v[2] not in rip]
            for b in rip:
                levels.pop(b, None)
            rebuild_grids()
            if try_route(n, 2):
                print("  ", n, "布通，补布", rip, flush=True)
                for b in rip:
                    if not try_route(b, 2):
                        still.append(b)
            else:
                for b in rip:
                    if not try_route(b, 2):
                        still.append(b)
                still.append(n)
        fail = list(dict.fromkeys(still))
        if len(fail) < best_count:
            best_count = len(fail)
            best_state = (list(SEGS), list(VIAS), dict(levels), list(fail))
        print("round", rnd, "结束 剩余失败", len(fail), fail,
              "耗时", round(time.time() - t0, 1), flush=True)
        if fail == previous:
            break
    if len(fail) > best_count:
        SEGS[:], VIAS[:], levels, fail = best_state
        levels = dict(levels)
        rebuild_grids()
    fail = [n for n in sig if n not in levels]

    json.dump(dict(segs=[[s[0], s[1]] + [round(v, 3) for v in s[2:]] for s in SEGS],
                   vias=[[round(v[0], 3), round(v[1], 3), v[2]] for v in VIAS],
                   levels=levels),
              open("routes.json", "w"), ensure_ascii=False)
    print("线段", len(SEGS), "过孔", len(VIAS), "总耗时", round(time.time() - t0, 1))
    lv2 = sorted(n for n, l in levels.items() if l == 2)
    print("level 2 网络", len(lv2), lv2)
    if fail:
        print("未布通网络", len(fail), fail)
        print("routes.json 已写出供诊断；export.py 会拒绝导出断线 Gerber，make 将在此停止")
        sys.exit(1)
