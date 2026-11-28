# -*- coding: utf-8 -*-
"""Gerber 反读校验（支持 G36 区域与 LPD/LPC 极性）"""
import re
from PIL import Image, ImageDraw


def render(path, out, scale=40):
    txt = open(path, encoding="utf-8").read().replace("\n", "")
    aps = {m.group(1): (m.group(2), [float(v) for v in m.group(3).split("X")])
           for m in re.finditer(r"%ADD(\d+)([A-Z]),([\d.X]+)", txt)}
    W = int(36 * scale)
    img = Image.new("L", (W, W), 0)
    d = ImageDraw.Draw(img)
    cur, x, y = None, 0.0, 0.0
    dark = True
    reg = None
    for ln in txt.split("*"):
        ln = ln.strip().lstrip("%")
        if not ln:
            continue
        if ln == "LPD":
            dark = True
            continue
        if ln == "LPC":
            dark = False
            continue
        if ln == "G36":
            reg = []
            continue
        if ln == "G37":
            if reg and len(reg) > 2:
                d.polygon([(px * scale, (35 - py) * scale) for px, py in reg],
                          fill=255 if dark else 0)
            reg = None
            continue
        if ln.startswith("D") and ln[1:] in aps:
            cur = ln[1:]
            continue
        m = re.match(r"X(-?\d+)Y(-?\d+)D0([123])", ln)
        if m:
            nx, ny = int(m.group(1)) / 1e6, int(m.group(2)) / 1e6
            op = m.group(3)
            if reg is not None:
                reg.append((nx, ny))
            elif op == "3" and cur:
                kind, dims = aps[cur]
                if kind == "C":
                    r = dims[0] / 2 * scale
                    d.ellipse([nx * scale - r, (35 - ny) * scale - r,
                               nx * scale + r, (35 - ny) * scale + r],
                              fill=255 if dark else 0)
                else:
                    w, h = dims[0] * scale, dims[1] * scale
                    d.rectangle([nx * scale - w / 2, (35 - ny) * scale - h / 2,
                                 nx * scale + w / 2, (35 - ny) * scale + h / 2],
                                fill=255 if dark else 0)
            elif op == "1" and cur:
                kind, dims = aps[cur]
                w = dims[0] * scale
                d.line([x * scale, (35 - y) * scale, nx * scale, (35 - ny) * scale],
                       fill=255 if dark else 0, width=max(1, int(w)))
            x, y = nx, ny
    img.save(out)


if __name__ == "__main__":
    render("../gerber/Butler_M35-F_Cu.gbr", "../images/_gbr_fcu.png")
    render("../gerber/Butler_M35-In1_Cu.gbr", "../images/_gbr_in1.png")
    print("ok")
