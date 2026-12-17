# -*- coding: utf-8 -*-
"""导出：KiCad 工程、Gerber、钻孔、网表、坐标文件"""
import collections, json, math, os, uuid
import board as B

R = json.load(open("routes.json"))
Z = json.load(open("zones.json"))
OUT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

NETS = sorted({p["net"] for p in B.all_pads() if p["net"]})
NID = {n: i + 1 for i, n in enumerate(NETS)}


def ky(y):
    return round(35 - y, 3)


def uid():
    return str(uuid.uuid4())


LAYERS = [("F.Cu", "signal"), ("In1.Cu", "power"), ("In2.Cu", "signal"),
          ("In3.Cu", "signal"), ("In4.Cu", "power"), ("B.Cu", "signal")]
# 布线器用 0/1/2/3 表示四个信号层：0=F.Cu(L1) 1=B.Cu(L6) 2=In2(L3) 3=In3(L4)
SEGLAY = {0: 0, 1: 5, 2: 2, 3: 3}


# ---------------------------------------------------------------- KiCad
def kicad(path):
    s = []
    s.append('(kicad_pcb (version 20240108) (generator "pcbnew") (generator_version "8.0")')
    s.append('  (general (thickness 1.6) (legacy_teardrops no))')
    s.append('  (paper "A4")')
    s.append('  (title_block (title "Butler M35 Wearable Node") (date "2026-12-11") '
             f'(rev "{B.M.REV}") (company "Butler / HelloEveryboby") (comment 1 "35x35mm 6-layer ESP32-S3-WROOM-1-N16R8 + IR + PN532"))')
    s.append('  (layers')
    s.append('    (0 "F.Cu" signal)')
    s.append('    (1 "In1.Cu" power)')
    s.append('    (2 "In2.Cu" signal)')
    s.append('    (3 "In3.Cu" signal)')
    s.append('    (4 "In4.Cu" power)')
    s.append('    (31 "B.Cu" signal)')
    s.append('    (36 "B.SilkS" user "B.Silkscreen")')
    s.append('    (37 "F.SilkS" user "F.Silkscreen")')
    s.append('    (38 "B.Mask" user "B.Mask")')
    s.append('    (39 "F.Mask" user "F.Mask")')
    s.append('    (40 "B.Paste" user)')
    s.append('    (41 "F.Paste" user)')
    s.append('  )')
    s.append('  (setup (pad_to_mask_clearance 0.05) (allow_soldermask_bridges_in_footprints no)')
    s.append('    (pcbplotparams (layerselection 0x00010fc_ffffffff) (disableapertmacros false))')
    s.append('  )')
    s.append('  (net 0 "")')
    for n in NETS:
        s.append(f'  (net {NID[n]} "{n}")')

    # 外框
    for (x0, y0, x1, y1) in [(1.5, 0, 33.5, 0), (35, 1.5, 35, 33.5), (33.5, 35, 1.5, 35),
                             (0, 33.5, 0, 1.5)]:
        s.append(f'  (gr_line (start {x0} {ky(y0)}) (end {x1} {ky(y1)}) '
                 f'(stroke (width 0.1) (type solid)) (layer "Edge.Cuts") (uuid "{uid()}"))')
    for (cx, cy, a0) in [(1.5, 1.5, 180), (33.5, 1.5, 270), (33.5, 33.5, 0), (1.5, 33.5, 90)]:
        sx = cx + 1.5 * math.cos(math.radians(a0))
        sy = cy + 1.5 * math.sin(math.radians(a0))
        ex = cx + 1.5 * math.cos(math.radians(a0 + 90))
        ey = cy + 1.5 * math.sin(math.radians(a0 + 90))
        s.append(f'  (gr_arc (start {round(sx,3)} {ky(sy)}) (mid {round(cx + 1.5*math.cos(math.radians(a0+45)),3)} '
                 f'{ky(cy + 1.5*math.sin(math.radians(a0+45)) )}) (end {round(ex,3)} {ky(ey)}) '
                 f'(stroke (width 0.1) (type solid)) (layer "Edge.Cuts") (uuid "{uid()}"))')

    # 器件
    for c in B.M.C.values():
        fx, fy = c["cx"], ky(c["cy"])
        s.append(f'  (footprint "Butler_M35:{c["pkg"].replace(" ", "_")}" (layer "F.Cu") (at {round(fx,3)} {fy}) '
                 f'(uuid "{uid()}")')
        for prop, val, lay in (("Reference", c["ref"], "F.SilkS"), ("Value", c["value"], "F.Fab")):
            hide = " hide" if (prop == "Reference" and c["body"][0] * c["body"][1] <= 1.6) else ""
            size = 0.32 if c["body"][0] * c["body"][1] <= 1.6 else 0.5
            s.append(f'    (property "{prop}" "{val}" (at 0 0 0) (layer "{lay}") (uuid "{uid()}")')
            s.append(f'      (effects (font (size {size} {size}) (thickness 0.06)) (justify left){hide}) )')
        b = B.body_rect(c)
        x0, y0, x1, y1 = b
        s.append(f'    (fp_rect (start {round(x0-fx,3)} {round(ky(y0)-fy,3)}) '
                 f'(end {round(x1-fx,3)} {round(ky(y1)-fy,3)}) '
                 f'(stroke (width 0.12) (type solid)) (fill none) (layer "F.SilkS") (uuid "{uid()}"))')
        for p in c["pads"]:
            a = B.pad_abs(c, p)
            px, py = round(a["x"] - fx, 3), round(ky(a["y"]) - fy, 3)
            net = a["net"]
            nets = f' (net {NID[net]} "{net}")' if net else ""
            if a["shape"] == "circ":
                s.append(f'    (pad "{a["n"]}" smd circle (at {px} {py}) (size {round(a["w"],3)} {round(a["h"],3)}) '
                         f'(layers "F.Cu" "F.Paste" "F.Mask"){nets} (uuid "{uid()}"))')
            else:
                rr = 0.25 if min(a["w"], a["h"]) > 0.5 else 0.2
                s.append(f'    (pad "{a["n"]}" smd roundrect (at {px} {py}) '
                         f'(size {round(a["w"],3)} {round(a["h"],3)}) (roundrect_rratio {rr}) '
                         f'(layers "F.Cu" "F.Paste" "F.Mask"){nets} (uuid "{uid()}"))')
        s.append('  )')

    # 走线
    for n, L, ax, ay, bx, by, w in R["segs"]:
        s.append(f'  (segment (start {ax} {ky(ay)}) (end {bx} {ky(by)}) (width {w}) '
                 f'(layer "{LAYERS[SEGLAY[L]][0]}") (net {NID[n]}) (uuid "{uid()}"))')
    # 过孔
    for x, y, n in R["vias"]:
        s.append(f'  (via (at {x} {ky(y)}) (size 0.40) (drill 0.20) '
                 f'(layers "F.Cu" "B.Cu") (net {NID[n]}) (uuid "{uid()}"))')

    # 平面
    s.append(f'  (zone (net {NID["GND"]}) (net_name "GND") (layer "In1.Cu") (uuid "{uid()}") '
             '(hatch edge 0.508) (connect_pads (clearance 0.2)) (min_thickness 0.2) (filled yes)')
    s.append('    (fill (thermal_gap 0.3) (thermal_bridge_width 0.3))')
    s.append('    (polygon (pts (xy 0.4 0.4) (xy 34.6 0.4) (xy 34.6 34.6) (xy 0.4 34.6)))')
    s.append('  )')
    s.append(f'  (zone (net {NID["3V3"]}) (net_name "3V3") (layer "In4.Cu") (uuid "{uid()}") '
             '(hatch edge 0.508) (connect_pads (clearance 0.2)) (min_thickness 0.2) (filled yes)')
    s.append('    (fill (thermal_gap 0.3) (thermal_bridge_width 0.3))')
    s.append('    (polygon (pts (xy 0.4 0.4) (xy 34.6 0.4) (xy 34.6 34.6) (xy 0.4 34.6)))')
    s.append('  )')
    # V1.3：B.Cu 补一块 GND 铺铜，降低回流阻抗（天线净空区不铺）
    s.append(f'  (zone (net {NID["GND"]}) (net_name "GND") (layer "B.Cu") (uuid "{uid()}") '
             '(hatch edge 0.508) (connect_pads (clearance 0.2)) (min_thickness 0.2) (filled yes)')
    s.append('    (fill (thermal_gap 0.3) (thermal_bridge_width 0.3))')
    s.append('    (polygon (pts (xy 0.4 0.4) (xy 34.6 0.4) (xy 34.6 34.6) (xy 0.4 34.6)))')
    s.append('  )')
    # WROOM-1 集成天线左侧外伸：板内 3.5×18mm 区域四层禁止铜箔。
    for lay in ("In1.Cu", "In2.Cu", "F.Cu", "B.Cu"):
        s.append(f'  (zone (net 0) (net_name "") (layer "{lay}") (uuid "{uid()}") (hatch edge 0.508)')
        s.append('    (keepout (tracks not_allowed) (vias not_allowed) (pads not_allowed) '
                 '(copperpour not_allowed) (footprints allowed))')
        # 模组天线从左侧板边外伸，实测禁区是 y 17~35（板坐标），
        # KiCad 用的是翻转后的 y，所以这里写 0~18 对应该区域。
        s.append('    (polygon (pts (xy 0.0 0.0) (xy 3.5 0.0) (xy 3.5 18.0) (xy 0.0 18.0)))')
        s.append('  )')
    s.append(')')
    open(path, "w", encoding="utf-8").write("\n".join(s))
    return path


# ---------------------------------------------------------------- Gerber
class Gerber:
    def __init__(self, name):
        self.b = [f'G04 {name} - Butler M35 {B.M.REV}*',
                  '%FSLAX46Y46*%', '%MOMM*%', '%LPD*%', 'G01*']
        self.aps = {}
        self.n = 9

    def ap(self, kind, *dims):
        key = (kind, tuple(round(d, 4) for d in dims))
        if key not in self.aps:
            self.n += 1
            self.aps[key] = f'D{self.n}'
            dd = "X".join(f"{d:.4f}" for d in dims)
            self.b.append(f'%ADD{self.n}{kind},{dd}*%')
        return self.aps[key]

    def flash(self, x, y, d):
        self.b.append(f'{d}*')
        self.b.append(f'X{int(round(x*1e6))}Y{int(round(y*1e6))}D03*')

    def line(self, x0, y0, x1, y1, d, w):
        self.b.append(f'{d}*')
        self.b.append(f'X{int(round(x0*1e6))}Y{int(round(y0*1e6))}D02*')
        self.b.append(f'X{int(round(x1*1e6))}Y{int(round(y1*1e6))}D01*')

    def region(self, ring, dark=True):
        self.b.append('%LPD*%' if dark else '%LPC*%')
        self.b.append('G36*')
        x0, y0 = ring[0]
        self.b.append(f'X{int(round(x0*1e6))}Y{int(round(y0*1e6))}D02*')
        for (x, y) in ring[1:]:
            self.b.append(f'X{int(round(x*1e6))}Y{int(round(y*1e6))}D01*')
        if ring[0] != ring[-1]:
            self.b.append(f'X{int(round(x0*1e6))}Y{int(round(y0*1e6))}D01*')
        self.b.append('G37*')
        self.b.append('%LPD*%')

    def save(self, path):
        data = "\n".join(self.b + ['M02*'])
        open(path, "w", encoding="utf-8").write(data)


def gerbers(outdir):
    os.makedirs(outdir, exist_ok=True)
    names = ["F.Cu", "In1.Cu", "In2.Cu", "In3.Cu", "In4.Cu", "B.Cu"]
    for L, nm in enumerate(names):
        g = Gerber(nm)
        # 走线
        widths = sorted({s[6] for s in R["segs"] if SEGLAY[s[1]] == L})
        dap = {w: g.ap("C", w) for w in widths}
        for n, lay, ax, ay, bx, by, w in R["segs"]:
            if SEGLAY[lay] != L:
                continue
            g.line(ax, ky(ay), bx, ky(by), dap[w], w)
        # 焊盘 / 过孔 用 flash
        for p in B.all_pads():
            if L == 0:
                a = p
                d = g.ap("C", a["w"]) if a["shape"] == "circ" else g.ap("R", a["w"], a["h"])
                g.flash(a["x"], ky(a["y"]), d)
        for x, y, n in R["vias"]:
            d = g.ap("C", 0.40)
            g.flash(x, ky(y), d)
        # 平面（L2 In1 GND / L5 In4 3V3 / L6 底层 GND 铺铜）；In2/In3 为信号层
        z = None
        if L == 1:
            z = Z["gnd"]
        elif L == 4:
            z = Z["v33"]
        elif L == 5:
            z = Z["bcu"]
        if z:
            for ring in z["ext"]:
                g.region([(x, ky(y)) for x, y in ring], dark=True)
            for ring in z["holes"]:
                g.region([(x, ky(y)) for x, y in ring], dark=False)
        g.save(os.path.join(outdir, f"Butler_M35-{nm.replace('.', '_')}.gbr"))

    # 阻焊 + 丝印 + 钢网
    for nm, grow in (("F_Mask", 0.05), ("F_Paste", 0.0)):
        g = Gerber(nm)
        for p in B.all_pads():
            w, h = p["w"] + 2 * grow, p["h"] + 2 * grow
            d = g.ap("C", w) if p["shape"] == "circ" else g.ap("R", w, h)
            g.flash(p["x"], ky(p["y"]), d)
        g.save(os.path.join(outdir, f"Butler_M35-{nm}.gbr"))

    g = Gerber("F_SilkS")
    d = g.ap("C", 0.12)
    for c in B.M.C.values():
        b = B.body_rect(c)
        pts = [(b[0], b[1]), (b[2], b[1]), (b[2], b[3]), (b[0], b[3]), (b[0], b[1])]
        for i in range(len(pts) - 1):
            g.line(pts[i][0], ky(pts[i][1]), pts[i + 1][0], ky(pts[i + 1][1]), d, 0.12)
    g.save(os.path.join(outdir, "Butler_M35-F_SilkS.gbr"))

    # 板框（嘉立创/板厂必需：Edge_Cuts 或 .gko）
    g = Gerber("Edge_Cuts")
    d = g.ap("C", 0.10)
    R0, Wb, Hb = B.M.BOARD["r"], B.M.BOARD["w"], B.M.BOARD["h"]
    pts = []
    step = 2.0
    corners = [(Wb - R0, Hb - R0, 0), (Wb - R0, R0, 270), (R0, R0, 180), (R0, Hb - R0, 90)]
    for cx, cy, a0 in corners:
        n = max(2, int(90 / step))
        for i in range(n + 1):
            a = math.radians(a0 + 90 * i / n)
            pts.append((cx + R0 * math.cos(a), cy + R0 * math.sin(a)))
    pts.append(pts[0])
    for i in range(len(pts) - 1):
        g.line(pts[i][0], ky(pts[i][1]), pts[i + 1][0], ky(pts[i + 1][1]), d, 0.10)
    g.save(os.path.join(outdir, "Butler_M35-Edge_Cuts.gbr"))

    # 底层阻焊（本板器件全在顶层，底层无开窗需求，但板厂习惯收到这层）
    g = Gerber("B_Mask")
    g.ap("C", 0.1)
    g.save(os.path.join(outdir, "Butler_M35-B_Mask.gbr"))

    # 钻孔
    drl = ["M48", "FMAT,2", "METRIC,TZ",
           "T1C0.200", "%", "G90", "G05"]
    holes = []
    for x, y, n in R["vias"]:
        holes.append((1, x, y))
    for t in (1,):
        pts = [(x, y) for (tt, x, y) in holes if tt == t]
        if not pts:
            continue
        drl.append(f"T{t}")
        for (x, y) in pts:
            drl.append(f"X{x:.3f}Y{ky(y):.3f}")
    drl += ["T0", "M30"]
    open(os.path.join(outdir, "Butler_M35.drl"), "w").write("\n".join(drl))


# ---------------------------------------------------------------- 网表 / 坐标
def netlist_csv(path):
    names = {}
    for c in B.M.C.values():
        for pp in c["pads"]:
            names[(c["ref"], str(pp["n"]))] = pp["name"]
    rows = ["网络,器件,焊盘,引脚名"]
    for n in NETS:
        for p in B.all_pads():
            if p["net"] == n:
                nm = names.get((p["ref"], str(p["n"])), "") or n
                rows.append(f'{n},{p["ref"]},{p["n"]},{nm}')
    open(path, "w", encoding="utf-8").write("\n".join(rows))


def cpl_csv(path):
    rows = ["位号,型号,封装,X(mm),Y(mm),旋转,面"]
    for c in B.M.C.values():
        rows.append(f'{c["ref"]},{c["value"]},{c["pkg"]},{c["cx"]:.2f},{c["cy"]:.2f},{c["rot"]},顶面')
    open(path, "w", encoding="utf-8").write("\n".join(rows))


# 裸铜焊盘不是物料：测试点、喇叭焊盘只上锡，不进 BOM/坐标
NO_PART_PKG = ("TP ", "PAD ")


def placeable():
    return [c for c in B.M.C.values() if not c["pkg"].startswith(NO_PART_PKG)]


def jlc_files(bom_path, pos_path):
    """嘉立创 SMT 两件套：BOM（按型号合并）+ 坐标。LCSC 料号留空待匹配。"""
    groups = collections.OrderedDict()
    for c in placeable():
        groups.setdefault((c["value"], c["pkg"]), []).append(c["ref"])
    with open(bom_path, "w", encoding="utf-8-sig") as f:
        f.write("Comment,Designator,Footprint,LCSC Part #\n")
        for (val, pkg), refs in groups.items():
            f.write(f'"{val}","{" ".join(refs)}","{pkg}",\n')
    with open(pos_path, "w", encoding="utf-8-sig") as f:
        f.write("Designator,Mid X,Mid Y,Layer,Rotation\n")
        for c in placeable():
            side = "Top" if c["side"] == "top" else "Bottom"
            f.write(f'{c["ref"]},{c["cx"]:.2f},{c["cy"]:.2f},{side},{c["rot"]}\n')
    return len(groups), len(placeable())


if __name__ == "__main__":
    d = os.path.join(OUT, "gerber")
    kicad(os.path.join(OUT, "Butler_M35_PCB.kicad_pcb"))
    gerbers(d)
    netlist_csv(os.path.join(OUT, "网表.csv"))
    cpl_csv(os.path.join(OUT, "坐标文件_CPL.csv"))
    g, n = jlc_files(os.path.join(OUT, "嘉立创_BOM.csv"), os.path.join(OUT, "嘉立创_坐标.csv"))
    print("导出完成", len(NETS), "网络；嘉立创 BOM", g, "组 /", n, "个贴片位号")
