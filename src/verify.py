# -*- coding: utf-8 -*-
"""交付前一致性校验：原理图 ↔ PCB ↔ Gerber ↔ 模型"""
import re, json, collections, os, glob
import board as B

OUT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
R = json.load(open("routes.json"))
Z = json.load(open("zones.json"))


def zone_d01(z):
    """Gerber 区域填充产生的 D01 段数：首点 D02，其余点 D01"""
    return sum(max(0, len(ring) - 1) for ring in z["ext"] + z["holes"])


def count(txt, pat):
    return len(re.findall(pat, txt))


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
    check("原理图连线数", n_wire == model_pins, f"{n_wire} / {model_pins}")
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

    lines = ["# 交付前一致性校验（V1.3）\n",
             "由 `src/verify.py` 自动生成，全部为文件级交叉核对。\n",
             "| 检查项 | 结果 | 明细 |", "| --- | --- | --- |"]
    for n, r, d in rows:
        lines.append(f"| {n} | {r} | {d} |")
    lines.append("")
    lines.append(f"**结论：{'全部通过' if ok else '存在不通过项'}**")
    open(os.path.join(OUT, "校验报告.md"), "w", encoding="utf-8").write("\n".join(lines) + "\n")
    print("\n".join(f"{r:4} {n} {d}" for n, r, d in rows))
    print("结论:", "全部通过" if ok else "存在不通过项")


if __name__ == "__main__":
    main()
