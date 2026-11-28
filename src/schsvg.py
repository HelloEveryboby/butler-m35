# -*- coding: utf-8 -*-
"""把生成的原理图输出成矢量 PDF（SVG 排版 + chromium 打印），放大不糊"""
import os, shutil, subprocess, sys
import schview as V

SCH = "../Butler_M35_PCB.kicad_sch"
FONT = "DejaVu Sans, Noto Sans CJK SC, sans-serif"


def esc(s):
    return (str(s).replace("&", "&amp;").replace("<", "&lt;").replace(">", "&gt;"))


def build_svg(tree):
    libs = {}
    for sym in V.find(V.first(tree, "lib_symbols"), "symbol"):
        name = V.val(sym[1])
        rect, pins = None, []
        for sub in V.find(sym, "symbol"):
            r = V.first(sub, "rectangle")
            if r:
                rect = tuple(V.fnum(V.first(r, k)[i]) for k in ("start", "start", "end", "end")
                             for i in (1, 2)) if False else (
                    V.fnum(V.first(r, "start")[1]), V.fnum(V.first(r, "start")[2]),
                    V.fnum(V.first(r, "end")[1]), V.fnum(V.first(r, "end")[2]))
            for pin in V.find(sub, "pin"):
                at = V.first(pin, "at")
                pins.append(dict(x=V.fnum(at[1]), y=V.fnum(at[2]), rot=V.fnum(at[3]),
                                 name=V.val(V.first(pin, "name")[1]),
                                 num=V.val(V.first(pin, "number")[1])))
        libs[name] = dict(rect=rect, pins=pins)

    paper = V.val(V.first(tree, "paper")[1])
    W, H = {"A3": (420, 297), "A2": (594, 420), "A1": (841, 594), "A0": (1189, 841)}[paper]
    out = []

    def line(x1, y1, x2, y2, w, color):
        out.append(f'<line x1="{x1:.2f}" y1="{y1:.2f}" x2="{x2:.2f}" y2="{y2:.2f}" '
                   f'stroke="{color}" stroke-width="{w}" stroke-linecap="round"/>')

    def text(x, y, s, size, color, anchor="start", weight="normal", base="middle"):
        out.append(f'<text x="{x:.2f}" y="{y:.2f}" font-family="{FONT}" font-size="{size}" '
                   f'fill="{color}" text-anchor="{anchor}" dominant-baseline="{base}" '
                   f'font-weight="{weight}">{esc(s)}</text>')

    for sym in V.find(tree, "symbol"):
        lid = V.val(V.first(sym, "lib_id")[1])
        at = V.first(sym, "at")
        sx, sy = V.fnum(at[1]), V.fnum(at[2])
        lib = libs[lid]
        xa, ya, xb, yb = lib["rect"]
        xl, xr = min(xa, xb), max(xa, xb)
        ytop, ybot = sy - max(ya, yb), sy - min(ya, yb)
        out.append(f'<rect x="{sx + xl:.2f}" y="{ytop:.2f}" width="{xr - xl:.2f}" '
                   f'height="{ybot - ytop:.2f}" fill="#f8fafc" stroke="#1f3a5f" stroke-width="0.28"/>')
        for pn in lib["pins"]:
            px, py = sx + pn["x"], sy - pn["y"]
            if pn["rot"] == 0:
                ex = px + 3.81
                line(px, py, ex, py, 0.22, "#1f3a5f")
                if pn["name"]:
                    text(ex + 0.9, py, pn["name"], 1.35, "#334155", "start")
                text(px + 0.55, py - 0.5, pn["num"], 0.95, "#8899aa", "start")
            else:
                ex = px - 3.81
                line(px, py, ex, py, 0.22, "#1f3a5f")
                if pn["name"]:
                    text(ex - 0.9, py, pn["name"], 1.35, "#334155", "end")
                text(px - 0.55, py - 0.5, pn["num"], 0.95, "#8899aa", "end")
        ref = val = None
        for p in V.find(sym, "property"):
            if V.val(p[1]) == "Reference":
                ref = V.val(p[2])
            if V.val(p[1]) == "Value":
                val = V.val(p[2])
        text(sx + xl, ytop - 1.6, ref, 2.0, "#111827", "start", "bold")
        text(sx + xl, ybot + 2.2, val, 1.35, "#4b5563", "start")

    for w in V.find(tree, "wire"):
        pts = [(V.fnum(p[1]), V.fnum(p[2])) for p in V.find(V.first(w, "pts"), "xy")]
        line(pts[0][0], pts[0][1], pts[1][0], pts[1][1], 0.25, "#1d4ed8")

    for l in V.find(tree, "label"):
        txt = V.val(l[1])
        at = V.first(l, "at")
        x, y = V.fnum(at[1]), V.fnum(at[2])
        just = V.first(V.first(l, "effects"), "justify")
        right = just and "right" in [V.val(z) for z in just[1:]]
        text(x + (0.3 if right else -0.3), y - 0.9, txt, 1.75, "#8a3b12",
             "end" if right else "start")
    return "\n".join(out), W, H


PAGES = [(0, 0)]


def html_pages(svg_body, W, H, title):
    pages = []
    PW, PH = W, H
    for i, (x0, y0) in enumerate(PAGES, 1):
        pages.append(f'''
<div class="page">
  <svg xmlns="http://www.w3.org/2000/svg" width="{PW}mm" height="{PH}mm"
       viewBox="{x0} {y0} {PW} {PH}">
    <rect x="{x0}" y="{y0}" width="{PW}" height="{PH}" fill="#ffffff"/>
    <rect x="{x0 + 4}" y="{y0 + 4}" width="{PW - 8}" height="{PH - 8}" fill="none"
          stroke="#94a3b8" stroke-width="0.3"/>
    {svg_body}
    <text x="{x0 + 8}" y="{y0 + PH - 8}" font-family="{FONT}" font-size="2.2"
          fill="#475569" dominant-baseline="middle">{esc(title)}　第 {i} / {len(PAGES)} 张</text>
  </svg>
</div>''')
    return "\n".join(pages)


def css(W, H):
    return f'''
@page {{ size: {W}mm {H}mm; margin: 0; }}
html, body {{ margin: 0; padding: 0; }}
.page {{ width: {W}mm; height: {H}mm; overflow: hidden; page-break-after: always; position: relative; }}
svg {{ display: block; }}
'''


def main():
    tree = V.parse(V.tokenize(open(SCH, encoding="utf-8").read()))
    svg_body, W, H = build_svg(tree)
    html = (f'<!doctype html><html><head><meta charset="utf-8"><style>{css(W, H)}</style></head><body>'
            + html_pages(svg_body, W, H, "Butler M35 原理图 · A2 单页（V1.3）") + '</body></html>')
    open("_sch.html", "w", encoding="utf-8").write(html)
    out = os.path.abspath("../原理图_预览.pdf")
    if shutil.which("chromium"):
        subprocess.run(["chromium", "--headless", "--no-sandbox", "--disable-gpu",
                        "--no-pdf-header-footer", f"--print-to-pdf={out}",
                        "--virtual-time-budget=8000", os.path.abspath("_sch.html")],
                       check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    else:
        import weasyprint
        weasyprint.HTML(string=html, base_url=os.getcwd()).write_pdf(out)
    os.remove("_sch.html")
    print("已生成矢量 PDF:", out)


if __name__ == "__main__":
    main()
