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

    # 固件 board_pins.h 的 PIN_* 宏 ↔ 网表：防止改了板子忘了改固件（V1.3→V2 就踩过）
    hdr = open(os.path.join(OUT, "firmware/main/include/board_pins.h"), encoding="utf-8").read()
    macros = dict(re.findall(r"#define\s+(PIN_[A-Z0-9_]+)\s+GPIO_NUM_(\d+)", hdr))
    alias = {"PIN_I2S_DIN": "I2S_SD_IN", "PIN_I2S_DOUT": "I2S_SD_OUT", "PIN_BOOT": "BOOT_BTN",
             "PIN_USB_DM": "USB_DM", "PIN_USB_DP": "USB_DP"}
    u1_net = {p["name"]: p["net"] for p in B.M.C["U1"]["pads"]}
    pin_bad = [(m, n, u1_net.get("IO" + n), alias.get(m, m[4:]))
               for m, n in macros.items() if u1_net.get("IO" + n) != alias.get(m, m[4:])]
    check(f"固件引脚宏与网表一致（{len(macros)} 个 PIN_*）", not pin_bad, str(pin_bad[:4]))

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
    seg_l3 = sum(1 for s in R["segs"] if s[1] == 2)
    seg_l3b = sum(1 for s in R["segs"] if s[1] == 3)
    check("Gerber 顶层走线段数", counts.get("Butler_M35-F_Cu.gbr", (0, 0))[0] == seg_l1, str(counts.get("Butler_M35-F_Cu.gbr")))
    check("Gerber 底层走线 + GND 铺铜段数",
          counts.get("Butler_M35-B_Cu.gbr", (0, 0))[0] == seg_l4 + zone_d01(Z["bcu"]),
          f'{counts.get("Butler_M35-B_Cu.gbr")} / 走线 {seg_l4} + 铺铜 {zone_d01(Z["bcu"])}')
    inc = counts.get("Butler_M35-In1_Cu.gbr", (0, 0))[0]
    check("Gerber In1 为区域填充（无独立走线）", inc > 1000, f"In1 轮廓段 {inc}")
    i2 = counts.get("Butler_M35-In2_Cu.gbr", (0, 0))[0]
    i3 = counts.get("Butler_M35-In3_Cu.gbr", (0, 0))[0]
    check("Gerber In2/In3 为信号层", i2 == seg_l3 and i3 == seg_l3b, f"In2 {i2}/{seg_l3} In3 {i3}/{seg_l3b}")
    i4 = counts.get("Butler_M35-In4_Cu.gbr", (0, 0))[0]
    check("Gerber In4 为区域填充（无独立走线）", i4 > 1000, f"In4 轮廓段 {i4}")
    check("Gerber 文件齐全（11 层 + 钻孔）",
          len(glob.glob(os.path.join(gdir, "*.gbr"))) == 11 and
          os.path.exists(os.path.join(gdir, "Butler_M35.drl")), "9 个 gbr + 1 个 drl")

    # 制造文件交叉核对：BOM / 坐标 / 钻孔 / Gerber 与模型逐项对齐
    placeable = {c["ref"] for c in B.M.C.values() if not c["pkg"].startswith(("TP ", "PAD "))}
    import csv as _csv
    with open(os.path.join(OUT, "嘉立创_BOM.csv"), encoding="utf-8-sig") as f:
        jlc_rows = list(_csv.DictReader(f))
    jlc_refs = set()
    for r in jlc_rows:
        jlc_refs |= set((r.get("Designator") or "").split())
    check("嘉立创 BOM 覆盖全部贴片位号",
          jlc_refs == placeable,
          f"{len(jlc_rows)} 组 / {len(jlc_refs)} 位号；缺 {sorted(placeable - jlc_refs)[:6]} "
          f"多 {sorted(jlc_refs - placeable)[:6]}")

    with open(os.path.join(OUT, "嘉立创_坐标.csv"), encoding="utf-8-sig") as f:
        pos_rows = list(_csv.DictReader(f))
    pos_refs = [r["Designator"] for r in pos_rows]
    check("嘉立创坐标与 BOM 位号一一对应",
          set(pos_refs) == placeable and len(pos_refs) == len(placeable),
          f"{len(pos_refs)} / {len(placeable)}")

    cpl_rows = open(os.path.join(OUT, "坐标文件_CPL.csv"), encoding="utf-8").read().strip().split("\n")[1:]
    cpl_refs = {r.split(",")[0] for r in cpl_rows}
    check("CPL 覆盖全部器件", cpl_refs == set(B.M.C) and len(cpl_rows) == len(B.M.C),
          f"{len(cpl_refs)} / {len(B.M.C)}")

    shorts = [c["ref"] for c in B.M.C.values()
              if len(c["pads"]) == 2 and c["pads"][0]["net"]
              and c["pads"][0]["net"] == c["pads"][1]["net"]
              and not c["pkg"].startswith(("TP ", "PAD "))]
    check("串联器件两端不同网络（无隐性短接）", not shorts, str(shorts))

    pad_cnt = collections.Counter(p["net"] for p in B.all_pads() if p["net"])
    dangling = sorted(n for n, k in pad_cnt.items() if k == 1)
    check("无单焊盘悬空网络", not dangling, str(dangling))

    drl_txt = open(os.path.join(gdir, "Butler_M35.drl"), encoding="utf-8").read()
    dias = sorted({float(m) for m in re.findall(r"T\d+C([0-9.]+)", drl_txt)})
    check("钻孔孔径在 0.10–6.30 mm 工艺范围",
          bool(dias) and dias[0] >= 0.10 and dias[-1] <= 6.30, str(dias))

    bad_end = [os.path.basename(f) for f in sorted(glob.glob(os.path.join(gdir, "*.gbr")))
               if not open(f, encoding="utf-8", errors="replace").read().rstrip().endswith("M02*")]
    check("Gerber 每层都有 M02 结束符", not bad_end, str(bad_end))

    # 引脚映射表行数
    pm = open(os.path.join(OUT, "引脚映射表.csv"), encoding="utf-8-sig").read().strip().split("\n")
    check("引脚映射表行数", len(pm) - 1 == model_pins, f"{len(pm) - 1} / {model_pins}")
    bom = open(os.path.join(OUT, "BOM_逐位号.csv"), encoding="utf-8-sig").read().strip().split("\n")
    check("BOM 行数", len(bom) - 1 == model_refs, f"{len(bom) - 1} / {model_refs}")

    # 固件主机单测：真跑一遍 host_test，不只看文件存在
    import subprocess
    root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    ftest = os.path.join(root, "firmware", "test")
    try:
        subprocess.run(["make", "-s", "-C", ftest, "clean"], check=False,
                       stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        subprocess.run(["make", "-s", "-C", ftest], check=True,
                       stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        run = subprocess.run([os.path.join(ftest, "host_test")],
                             capture_output=True, text=True, timeout=120)
        tail = [ln for ln in run.stdout.splitlines() if "项检查" in ln]
        check("固件主机单测通过", run.returncode == 0 and bool(tail),
              tail[-1].strip() if tail else run.stderr.strip()[:80])
    except (OSError, subprocess.SubprocessError) as exc:
        check("固件主机单测通过", False, f"无法运行：{exc}")

    # 签名实现跨语言一致：C 侧的期望值必须与 Python hmac 算出来的一致
    try:
        import hashlib
        import hmac as _hmac
        ht = open(os.path.join(root, "firmware", "test", "host_test.c"),
                  encoding="utf-8").read()
        idx = ht.find("签名与主机侧独立实现一致")
        m = re.search(r'"([0-9a-f]{64})"', ht[max(0, idx - 300):idx]) if idx > 0 else None
        want = _hmac.new(bytes(range(32)),
                         b"POST\n/ingest\nM35-AABBCC\n42\naudio",
                         hashlib.sha256).hexdigest()
        check("固件签名与主机 Python 实现一致", bool(m) and m.group(1) == want,
              want[:16] + "…")
    except OSError as exc:
        check("固件签名与主机 Python 实现一致", False, str(exc))

    lines = ["# 交付前一致性校验\n",
             "由 `src/verify.py` 自动生成：原理图 ↔ PCB ↔ Gerber ↔ 模型交叉核对，"
             "异网铜箔几何检查，以及 BOM / 坐标 / 钻孔 / Gerber 的制造文件核对；不替代 KiCad ERC/DRC。\n",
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
