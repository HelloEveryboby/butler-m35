# -*- coding: utf-8 -*-
"""布局调试图：焊盘 + 外框 + 位号"""
from PIL import Image, ImageDraw
import board as B

S = 34
img = Image.new("RGB", (int(37 * S), int(37 * S)), "white")
d = ImageDraw.Draw(img)


def T(x, y):
    return (x + 1) * S, (36 - y) * S


d.rounded_rectangle([T(0, 35)[0], T(0, 35)[1], T(35, 0)[0], T(35, 0)[1]], radius=1.5 * S,
                    outline=(20, 20, 20), width=2)
for c in B.M.C.values():
    b = B.body_rect(c)
    d.rectangle([T(b[0], b[3])[0], T(b[0], b[3])[1], T(b[2], b[1])[0], T(b[2], b[1])[1]],
                outline=(150, 150, 150))
    for p in c["pads"]:
        a = B.pad_abs(c, p)
        x1, y1 = T(a["x"] - a["w"] / 2, a["y"] + a["h"] / 2)
        x2, y2 = T(a["x"] + a["w"] / 2, a["y"] - a["h"] / 2)
        if a["shape"] == "circ":
            d.ellipse([x1, y1, x2, y2], fill=(190, 60, 60))
        else:
            d.rectangle([x1, y1, x2, y2], fill=(190, 60, 60))
    d.text((T(c["cx"], b[3])[0] - 8, T(c["cx"], b[3])[1] + 2), c["ref"], fill=(20, 60, 150))
img.save("../images/_placement_dbg.png")
print("ok")
