# -*- coding: utf-8 -*-
"""交付前一致性校验：原理图 ↔ PCB ↔ Gerber ↔ 模型"""
import re, json, collections, os, glob
import board as B
from shapely.geometry import Point, LineString, box
from shapely.strtree import STRtree

OUT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
R = json.load(open("routes.json"))
Z = json.load(open("zones.json"))


def zone_d01(z):
    """Gerber 区域填充产生的 D01 段数：首点 D02，其余点 D01"""
    return sum(max(0, len(ring) - 1) for ring in z["ext"] + z["holes"])


def count(txt, pat):
    return len(re.findall(pat, txt))


def copper_overlaps():
    """不同网络在 F.Cu/B.Cu 的实际走线、焊盘和过孔相交检查。"""
    objs = []
    for n, lay, ax, ay, bx, by, w in R["segs"]:
        g = LineString([(ax, ay), (bx, by)]).buffer(w / 2, quad_segs=8)
        objs.append((n, lay, g, f"seg {ax},{ay}->{bx},{by}"))
    for p in B.all_pads():
        if p["shape"] == "circ":
            g = Point(p["x"], p["y"]).buffer(p["w"] / 2, quad_segs=24)
        else:
            g = box(p["x"] - p["w"] / 2, p["y"] - p["h"] / 2,
                    p["x"] + p["w"] / 2, p["y"] + p["h"] / 2)
        objs.append((p["net"], 0, g, f'{p["ref"]}.{p["n"]}'))
    for x, y, n in R["vias"]:
        for lay in (0, 1):
            objs.append((n, lay, Point(x, y).buffer(0.15, quad_segs=16), f"via {x},{y}"))

    tree = STRtree([o[2] for o in objs])
    bad = []
    for i, (n, lay, g, desc) in enumerate(objs):
        if not n:
            continue
        for j in tree.query(g):
            j = int(j)
            if j <= i:
                continue
            n2, lay2, g2, desc2 = objs[j]
            if not n2 or n == n2 or lay != lay2 or not g.intersects(g2):
                continue
            bad.append((n, n2, lay, desc, desc2))
            if len(bad) >= 20:
                return bad
    return bad


def main():
    pcb = open(os.path.join(OUT, "Butler_M35_PCB.kicad_pcb"), encoding="utf-8").read()
    sch = open(os.path.join(OUT, "Butler_M35_PCB.kicad_sch"), encoding="utf-8").read()
    rows = []
    ok = True

    def check(name, cond, detail=""):
        nonlocal ok
        rows.append((name, "通过" if cond else "不通过", detail))
        ok = ok and cond

    model_pins = sum(len(c["pads"]) for c in B.M.C.values())
    model_nets = len({p["net"] for p in B.all_pads() if p["net"]})
    model_refs = len(B.M.C)

    expected_routes = {p["net"] for p in B.all_pads()
                       if p["net"] and p["net"] not in ("GND", "3V3")}
    missing_routes = sorted(expected_routes - set(R["levels"]))
    check("所有非平面网络已完成布线", not missing_routes, "缺失：" + ",".join(missing_routes))
    overlaps = copper_overlaps()
    check("不同网络铜箔无几何重叠", not overlaps, str(overlaps[:3]))

    u1 = {p["name"]: p["net"] for p in B.M.C["U1"]["pads"]}
    check("V2 主控与 IR 引脚", B.M.C["U1"]["value"] == "ESP32-S3-WROOM-1-N16R8"
          and len(B.M.C["U1"]["pads"]) == 41 and u1.get("IO43") == "IR_TX"
          and u1.get("IO44") == "IR_RX" and u1.get("IO1") == "IMU_INT1"
          and u1.get("IO3") == "PWR_HOLD")
    check("PSRAM 引脚未外用", all(u1.get(f"IO{n}_PSRAM_NC") is None for n in (35, 36, 37)))
    check("已删除外置 Flash/主晶振/分立天线",
          not ({"U2", "Y1", "A1", "L2"} & set(B.M.C)))
    aw = {p["name"]: p["net"] for p in B.M.C["U6"]["pads"]}
    check("AW9523B V2 映射", all(aw.get(k) == v for k, v in {
        "P1_3": "EMMC_RST", "P1_4": "IMU_INT2", "P1_5": "PN532_RST",
        "P1_6": "PN532_IRQ", "P1_7": "PWR_KEY", "INTN_NC": None}.items()))
    check("Buck 额定 3A", B.M.C["U10"]["value"] == "TPS62132RGTR")

    # 括号平衡
    for f, txt in (("Butler_M35_PCB.kicad_sch", sch), ("Butler_M35_PCB.kicad_pcb", pcb)):
        s2 = re.sub(r'"[^"]*"', '""', txt)
        check(f"{f} 括号平衡", s2.count("(") == s2.count(")"),
              f"{s2.count('(')} / {s2.count(')')}")

    # PCB
    n_fp = count(pcb, r"\(footprint ")
    check("PCB 器件数", n_fp == model_refs, f"{n_fp} / {model_refs}")
    n_pad = count(pcb, r"\n    \(pad \"")
    check("PCB 焊盘数", n_pad == model_pins, f"{n_pad} / {model_pins}")
    n_seg = count(pcb, r"\(segment ")
    check("PCB 走线数", n_seg == len(R["segs"]), f"{n_seg} / {len(R['segs'])}")
    n_via = count(pcb, r"\(via ")
    check("PCB 过孔数", n_via == len(R["vias"]), f"{n_via} / {len(R['vias'])}")
    n_lib = pcb.count('(footprint "Butler_M35:')
    check("PCB 封装库引用", n_lib == model_refs, f"{n_lib} / {model_refs}")

    # 原理图
    n_sym = count(sch, r"\(symbol \(lib_id")
    check("原理图器件数", n_sym == model_refs, f"{n_sym} / {model_refs}")
    n_pin = count(sch, r"\(pin \"")
    check("原理图引脚数", n_pin == model_pins, f"{n_pin} / {model_pins}")
    n_wire = count(sch, r"\(wire ")
    expected_wires = sum(1 for p in B.all_pads() if p["net"])
    check("原理图连线数", n_wire == expected_wires, f"{n_wire} / {expected_wires}")
    labels = re.findall(r'\(label "([^"]+)"', sch)
    n_net_lbl = sum(1 for p in B.all_pads() if p["net"])
    check("原理图网络标签数", len(labels) == n_net_lbl, f"{len(labels)} / {n_net_lbl}")
    check("原理图网络集合与模型一致", set(labels) == {p["net"] for p in B.all_pads() if p["net"]},
          f"{len(set(labels))} / {model_nets}")

    # 每器件引脚数一致
    lib_pins = {}
    for m in re.finditer(r'(symbol "Butler_M35:([^"]+)"(?:.|\n)*?)(?=\n    \(symbol "Butler_M35:|\n  \)\n  \(symbol \(lib_id)', sch):
        pass
    # 用模型对照：符号名 = ref_value，引脚数应与模型一致
    sym_blocks = re.split(r'\n    \(symbol "Butler_M35:', sch)
    bad = []
    for blk in sym_blocks[1:]:
        name = blk.split('"')[0]
        npin = len(re.findall(r"\(number \"", blk))
        ref = name.split("_")[0]
        if ref in B.M.C and npin != len(B.M.C[ref]["pads"]):
            bad.append((name, npin, len(B.M.C[ref]["pads"])))
    check("每个符号引脚数与器件模型一致", not bad, str(bad[:3]))

    # Gerber
    gdir = os.path.join(OUT, "gerber")
    counts = {}
    for f in sorted(glob.glob(os.path.join(gdir, "*.gbr"))):
        t = open(f, encoding="utf-8").read()
        counts[os.path.basename(f)] = (t.count("D01"), t.count("D03"))
    seg_l1 = sum(1 for s in R["segs"] if s[1] == 0)
    seg_l4 = sum(1 for s in R["segs"] if s[1] == 1)
    check("Gerber 顶层走线段数", counts.get("Butler_M35-F_Cu.gbr", (0, 0))[0] == seg_l1, str(counts.get("Butler_M35-F_Cu.gbr")))
    check("Gerber 底层走线 + GND 铺铜段数",
          counts.get("Butler_M35-B_Cu.gbr", (0, 0))[0] == seg_l4 + zone_d01(Z["bcu"]),
          f'{counts.get("Butler_M35-B_Cu.gbr")} / 走线 {seg_l4} + 铺铜 {zone_d01(Z["bcu"])}')
    inc = counts.get("Butler_M35-In1_Cu.gbr", (0, 0))[0]
    check("Gerber 内层为区域填充（无独立走线）", inc > 1000, f"In1 轮廓段 {inc}")
    check("Gerber 文件齐全（9 层 + 钻孔）",
          len(glob.glob(os.path.join(gdir, "*.gbr"))) == 9 and
          os.path.exists(os.path.join(gdir, "Butler_M35.drl")), "9 个 gbr + 1 个 drl")

    # 引脚映射表行数
    pm = open(os.path.join(OUT, "引脚映射表.csv"), encoding="utf-8-sig").read().strip().split("\n")
    check("引脚映射表行数", len(pm) - 1 == model_pins, f"{len(pm) - 1} / {model_pins}")
    bom = open(os.path.join(OUT, "BOM_逐位号.csv"), encoding="utf-8-sig").read().strip().split("\n")
    check("BOM 行数", len(bom) - 1 == model_refs, f"{len(bom) - 1} / {model_refs}")

    lines = ["# 交付前一致性校验（V2.0）\n",
             "由 `src/verify.py` 自动生成，包含文件交叉核对和异网铜箔几何检查；不替代 KiCad ERC/DRC。\n",
             "| 检查项 | 结果 | 明细 |", "| --- | --- | --- |"]
    for n, r, d in rows:
        lines.append(f"| {n} | {r} | {d} |")
    lines.append("")
    lines.append(f"**结论：{'全部通过' if ok else '存在不通过项'}**")
    open(os.path.join(OUT, "校验报告.md"), "w", encoding="utf-8").write("\n".join(lines) + "\n")
    print("\n".join(f"{r:4} {n} {d}" for n, r, d in rows))
    print("结论:", "全部通过" if ok else "存在不通过项")
    if not ok:
        raise SystemExit(1)


if __name__ == "__main__":
    main()
