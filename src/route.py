# -*- coding: utf-8 -*-
"""网格布线：0.05mm 栅格 / 8 方向 A* / 双层 F.Cu + B.Cu / 过孔 0.2-0.1"""
import heapq, json, math, time, os
import numpy as np
import board as B

G = 0.05
N = 720
CLR = 0.10

occ = np.full((2, N, N), -1, np.int16)     # 铜箔归属
d15 = np.full((2, N, N), -1, np.int16)     # 膨胀 0.15，-3 多网络
d30 = np.full((2, N, N), -1, np.int16)     # 膨胀 0.30
d10 = np.full((2, N, N), -1, np.int16)     # 膨胀 0.10（BGA 区松弛）
d35 = np.full((2, N, N), -1, np.int16)     # 膨胀 0.35（0.40 宽电源线）
d45 = np.full((2, N, N), -1, np.int16)     # 膨胀 0.45（0.60 宽 VSYS）
FIXED_CU = None                            # 复位时由 init_occupancy() 生成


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


PADS = B.all_pads()
NETS = {}
for p in PADS:
    if p["net"]:
        NETS.setdefault(p["net"], []).append(p)
NID = {n: i for i, n in enumerate(sorted(NETS))}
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

def init_occupancy():
    """把板边禁区与全部焊盘写进占用栅格；多趟布线时用它复位。"""
    global FIXED_CU
    for a in (occ, d15, d30, d10, d35, d45):
        a.fill(-1)

    # 禁区：板边 0.5 mm；天线净空另由 ANT 掩膜在 A* 里拦截。
    for L in (0, 1):
        for tar in (occ, d15, d30, d10, d35, d45):
            mark_rect(L, -1, -1, 37, 0.5, -2, tar)
            mark_rect(L, -1, 34.5, 37, 36, -2, tar)
            mark_rect(L, -1, -1, 0.5, 36, -2, tar)
            mark_rect(L, 34.5, -1, 36, 36, -2, tar)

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
                mark_disc(L, p["x"], p["y"], p["w"] / 2 + 0.35, nid, d35)
                mark_disc(L, p["x"], p["y"], p["w"] / 2 + 0.45, nid, d45)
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
                mark_rect(L, p["x"] - p["w"] / 2 - 0.35, p["y"] - p["h"] / 2 - 0.35,
                          p["x"] + p["w"] / 2 + 0.35, p["y"] + p["h"] / 2 + 0.35, nid, d35)
                mark_rect(L, p["x"] - p["w"] / 2 - 0.45, p["y"] - p["h"] / 2 - 0.45,
                          p["x"] + p["w"] / 2 + 0.45, p["y"] + p["h"] / 2 + 0.45, nid, d45)

    FIXED_CU = occ.copy()      # 固定焊盘/板边；诊断档也不得穿越异网焊盘
    return FIXED_CU


DIRS = [(1, 0, 1.0), (-1, 0, 1.0), (0, 1, 1.0), (0, -1, 1.0),
        (1, 1, 1.4142), (1, -1, 1.4142), (-1, 1, 1.4142), (-1, -1, 1.4142)]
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


def passable(L, i, j, nid, w):
    if ANT[j, i]:
        return False
    if RELAX[0] >= 3:
        # 仅用于诊断真实阻挡者：已有走线可记录穿越，固定异网焊盘绝不可穿越。
        fixed = FIXED_CU[L, j, i]
        return occ[L, j, i] != -2 and (fixed == -1 or fixed == nid)
    if RELAX[0] >= 2:
        # 最后一档只省略网络间距规则，仍按实际线宽避开全部异网铜箔。
        return not PHYS[0][L, j, i]
    # 宽线的净空 = 半线宽 + 间距，用分级阵列顶住，不能一律按 0.30 算
    if w >= 0.50:
        t = d45
    elif w >= 0.35:
        t = d35
    elif w > 0.12:
        t = d30
    else:
        t = d10 if RELAX[0] else d15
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


def astar(nid, seeds, goals, w, max_expand=10**9):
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
    popped = 0
    while pq:
        popped += 1
        if popped > max_expand:      # 档位内搜得太久就认输，交给更松的一档
            return None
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
            if not (0 <= ni < N and 0 <= nj < N) or not passable(L, ni, nj, nid, w):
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
        if passable(oL, i, j, nid, w) and via_free(i, j, nid):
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
        if w >= 0.35:
            mark_disc(L, x, y, w / 2 + 0.35, nid, d35)
        if w >= 0.50:
            mark_disc(L, x, y, w / 2 + 0.45, nid, d45)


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
            # BGA 球居中打孔（盘中孔），从底层出发；孔位被占则退回焊盘所在层。
            cx, cy = p["x"], p["y"]
            vi, vj = ix(cx), ix(cy)
            if not via_free(vi, vj, nid):
                return [(0, i, j) for (i, j) in pad_cells(p)]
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
            if via_free(vi, vj, nid):
                extra.append((round(best["x"], 3), round(best["y"], 3)))
                goals = [(1, vi, vj)]
        path = astar(nid, seeds, goals, w,
                     max_expand=(250_000, 400_000, 600_000)[min(RELAX[0], 2)])
        if not path:
            return False, [], [], []
        s_, v_ = emit(net, path, w)
        segs += s_
        vias += v_
        done.append(best)
        rest.remove(best)
    return True, segs, vias, extra


SIGNAL = {n for n in NETS if n not in PLANE}


ORDER = ["VSYS", "VBAT", "SW", "NTC", "PWR_GATE", "PWR_HOLD", "PWR_KEY", "EMMC_RST",
         "NFC_ANT_P", "NFC_ANT_N", "NFC_M1", "NFC_M2", "NFC_EMC1", "NFC_EMC2",
         "NFC_TX1", "NFC_TX2", "NFC_RX", "NFC_VMID", "NFC_XTAL_IN", "NFC_XTAL_OUT",
         "PN532_RST", "PN532_IRQ", "SPK_N", "SPK_P",
         "LED_R", "LED_G", "LED_W1", "LED_W2", "LED_W3",
         "IR_TX", "IR_GATE", "IR_LED_A", "IR_LED_K", "IR_RX", "IR_RX_VCC",
         "I2C_SDA", "I2C_SCL", "VBUS", "USB_DP", "USB_DM",
         "EMMC_CLK", "EMMC_CMD", "EMMC_D0", "EMMC_D1", "EMMC_D2", "EMMC_D3",
         "CAM_XCLK_J", "CAM_PCLK_J", "CAM_XCLK", "CAM_PCLK", "CAM_VSYNC", "CAM_HREF", "CAM_D0", "CAM_D1",
         "CAM_D2", "CAM_D3", "CAM_D4", "CAM_D5", "CAM_D6", "CAM_D7",
         "I2S_BCLK", "I2S_WS", "I2S_SD_IN", "I2S_SD_OUT",
         "USB_DP_S", "USB_DM_S", "CHIP_PU", "BOOT_BTN",
         "KEY1", "KEY2", "VOS", "ISET", "ILIM", "BUCK_SS",
         "CHG_STAT", "FUEL_ALRT", "IMU_INT1", "IMU_INT2", "CC1", "CC2",
         "CAM_PWDN", "CAM_RST", "EMMC_DS", "NFC_DVDD", "NFC_SVDD"]

def span(net):
    """网络的包围盒对角线：长网络最难布，必须早布，否则会被短网络切成孤岛。"""
    xs = [p["x"] for p in NETS[net]]
    ys = [p["y"] for p in NETS[net]]
    return math.hypot(max(xs) - min(xs), max(ys) - min(ys))


def base_order():
    """难网络先走：宽线（要连续通道）→ 跨板长网络 → 多分支网络 → 其余。"""
    sig = [n for n in ORDER if n in NETS and n not in PLANE and n in WIDE]
    rest = [n for n in NETS if n not in PLANE and n not in sig]
    rest.sort(key=lambda n: (-span(n), -len(NETS[n]), n))
    return sig + rest


def previous_failures():
    """上一版 routes.json 里没布通的网络，作为本趟的优先队列。"""
    try:
        prev = json.load(open("routes.json"))
        done = set(prev["levels"])
    except Exception:
        return []
    order = base_order()
    return [n for n in order if n not in done]


def run_pass(order, tag):
    """每个网络按优先级顺序“一次布到底”（0→1→2 档就地升级）。

    关键是顺序：先把难网络整条布完，再轮到容易的；短网络只吃剩下的空间。
    若按档位全局轮询，短网络会在 0 档就把长网络的必经通道占掉。
    """
    init_occupancy()
    SEGS.clear()
    VIAS.clear()
    levels = {}
    fail = []
    t0 = time.time()
    for k, n in enumerate(order, 1):
        if k % 10 == 0:
            print(f"[{tag}] {k}/{len(order)} 已用 {round(time.time() - t0, 1)}s "
                  f"失败 {len(fail)}", flush=True)
        for level in (0, 1, 2):
            ok, segs, vias, extra = do_net(n, level)
            if ok:
                commit(n, segs, vias, extra_vias=extra)
                levels[n] = level
                break
        else:
            fail.append(n)
    print(f"[{tag}] 完成：未布通 {len(fail)} 段 {len(SEGS)} 孔 {len(VIAS)} "
          f"({round(time.time() - t0, 1)}s)", flush=True)
    return dict(fail=fail, levels=levels, segs=list(SEGS), vias=list(VIAS))


def score(res):
    """趟次评分：未布通数优先，其次高松弛档网络数。"""
    return (len(res["fail"]), sum(1 for v in res["levels"].values() if v == 2))


def dump(res, path="routes.json"):
    """每趟结束就落盘一次：长跑被 Ctrl-C 也不会白跑。"""
    json.dump(dict(segs=[[sg[0], sg[1]] + [round(v, 3) for v in sg[2:]] for sg in res["segs"]],
                   vias=[[round(v[0], 3), round(v[1], 3), v[2]] for v in res["vias"]],
                   levels=res["levels"]),
              open(path, "w"), ensure_ascii=False)


if __name__ == "__main__":
    t_start = time.time()
    passes = int(os.environ.get("ROUTE_PASSES", "3"))
    order = previous_failures() + [n for n in base_order() if n not in previous_failures()]
    best = None
    for k in range(passes):
        res = run_pass(order, f"pass {k + 1}")
        print(f"[pass {k + 1}] 未布通 {len(res['fail'])} 段 {len(res['segs'])} "
              f"孔 {len(res['vias'])}", flush=True)
        if best is None or score(res) < score(best):
            best = res
            dump(best)
        if not res["fail"]:
            break
        # 下一趟把这些网络排到最前：它们多半是被先布的线堵住了入口。
        order = res["fail"] + [n for n in order if n not in res["fail"]]

    json.dump(dict(segs=[[s[0], s[1]] + [round(v, 3) for v in s[2:]] for s in best["segs"]],
                   vias=[[round(v[0], 3), round(v[1], 3), v[2]] for v in best["vias"]],
                   levels=best["levels"]),
              open("routes.json", "w"), ensure_ascii=False)
    print("线段", len(best["segs"]), "过孔", len(best["vias"]),
          "总耗时", round(time.time() - t_start, 1))
    print("未布通", len(best["fail"]), best["fail"])
    lv2 = sorted(n for n, l in best["levels"].items() if l == 2)
    print("level 2 网络", len(lv2), lv2)
