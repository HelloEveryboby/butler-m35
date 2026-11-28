# -*- coding: utf-8 -*-
"""原理图预览渲染：解析生成的 .kicad_sch，画成 PNG（用于目检，不替代 KiCad）"""
import re, sys
from PIL import Image, ImageDraw, ImageFont

FONT = "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf"


def tokenize(text):
    toks, i, n = [], 0, len(text)
    while i < n:
        ch = text[i]
        if ch.isspace():
            i += 1
        elif ch in "()":
            toks.append(ch); i += 1
        elif ch == '"':
            j = i + 1; buf = []
            while j < n:
                if text[j] == "\\":
                    buf.append(text[j + 1]); j += 2
                elif text[j] == '"':
                    break
                else:
                    buf.append(text[j]); j += 1
            toks.append(("str", "".join(buf))); i = j + 1
        else:
            j = i
            while j < n and not text[j].isspace() and text[j] not in '()"':
                j += 1
            toks.append(("atom", text[i:j])); i = j
    return toks


def parse(toks):
    pos = 0
    def read():
        nonlocal pos
        t = toks[pos]
        if t == "(":
            pos += 1
            lst = []
            while toks[pos] != ")":
                lst.append(read())
            pos += 1
            return lst
        pos += 1
        return t[1]
    return read()


def val(x):
    return x[1] if isinstance(x, tuple) else x


def find(node, key):
    return [c for c in node if isinstance(c, list) and c and val(c[0]) == key]


def first(node, key, default=None):
    f = find(node, key)
    return f[0] if f else default


def fnum(node):
    return float(node)


def render(sch_path, out_path, scale=2.0, crop=None, crop_ref=None, pad_mm=60, zoom=8):
    if crop_ref:
        scale = zoom
    tree = parse(tokenize(open(sch_path, encoding="utf-8").read()))
    paper = val(first(tree, "paper")[1])
    SIZE = {"A3": (420, 297), "A2": (594, 420), "A1": (841, 594), "A0": (1189, 841)}[paper]

    libs = {}
    for sym in find(first(tree, "lib_symbols"), "symbol"):
        name = val(sym[1])
        rect = None
        pins = []
        for sub in find(sym, "symbol"):
            r = first(sub, "rectangle")
            if r:
                rect = (fnum(first(r, "start")[1]), fnum(first(r, "start")[2]),
                        fnum(first(r, "end")[1]), fnum(first(r, "end")[2]))
            for pin in find(sub, "pin"):
                at = first(pin, "at")
                pins.append(dict(x=fnum(at[1]), y=fnum(at[2]), rot=fnum(at[3]),
                                 name=val(first(pin, "name")[1]),
                                 num=val(first(pin, "number")[1])))
        libs[name] = dict(rect=rect, pins=pins)

    img = Image.new("RGB", (int(SIZE[0] * scale), int(SIZE[1] * scale)), "white")
    d = ImageDraw.Draw(img)
    f_lab = ImageFont.truetype(FONT, max(3, int(1.27 * scale * 1.05)))
    f_ref = ImageFont.truetype(FONT, max(4, int(1.5 * scale * 1.05)))
    f_pin = ImageFont.truetype(FONT, max(3, int(0.95 * scale * 1.05)))

    def P(x, y):
        return (x * scale, y * scale)

    # 图框
    d.rectangle([P(10, 10), P(SIZE[0] - 10, SIZE[1] - 10)], outline=(120, 130, 145), width=2)

    for sym in find(tree, "symbol"):
        lid = val(first(sym, "lib_id")[1])
        at = first(sym, "at")
        sx, sy = fnum(at[1]), fnum(at[2])
        lib = libs[lid]
        if lib["rect"]:
            xa, ya, xb, yb = lib["rect"]
            xmin, xmax = min(xa, xb), max(xa, xb)
            ytop, ybot = sy - max(ya, yb), sy - min(ya, yb)
            a = P(sx + xmin, ytop); b = P(sx + xmax, ybot)
            d.rectangle([a, b], fill=(246, 249, 252), outline=(40, 60, 90), width=2)
        ref = None
        for p in find(sym, "property"):
            if val(p[1]) == "Reference":
                ref = val(p[2])
        if lib["rect"]:
            xa, ya, xb, yb = lib["rect"]
            xl, xr = min(xa, xb), max(xa, xb)
            for pn in lib["pins"]:
                pwn = pn["name"]
                if not pwn:
                    continue
                if pn["rot"] == 0:
                    d.text(P(sx + xl + 1.2, sy - pn["y"]), pwn, font=f_pin, fill=(70, 90, 120), anchor="lm")
                else:
                    d.text(P(sx + xr - 1.2, sy - pn["y"]), pwn, font=f_pin, fill=(70, 90, 120), anchor="rm")
        if ref and lib["rect"]:
            d.text(P(sx + min(lib["rect"][0], lib["rect"][2]), sy - max(lib["rect"][1], lib["rect"][3]) - 2.6), ref, font=f_ref, fill=(20, 20, 20))

    for w in find(tree, "wire"):
        pts = first(w, "pts")
        xy = [(fnum(p[1]), fnum(p[2])) for p in find(pts, "xy")]
        d.line([P(*xy[0]), P(*xy[1])], fill=(30, 90, 200), width=1)

    for l in find(tree, "label"):
        txt = val(l[1])
        at = first(l, "at")
        x, y = fnum(at[1]), fnum(at[2])
        eff = first(l, "effects")
        just = first(eff, "justify")
        right = just and "right" in [val(z) for z in just[1:]]
        anchor = "rb" if right else "lb"
        d.text(P(x, y), txt, font=f_lab, fill=(120, 40, 20), anchor=anchor)

    if crop_ref:
        for sym in find(tree, "symbol"):
            ref = None
            for p in find(sym, "property"):
                if val(p[1]) == "Reference":
                    ref = val(p[2])
            if ref == crop_ref:
                at = first(sym, "at")
                cx = fnum(at[1]) - pad_mm
                cy = fnum(at[2]) - pad_mm
                cw = ch = 2 * pad_mm
                cs = scale
                crop = (cx, cy, cw, ch, cs)
    if crop:
        cx, cy, cw, ch, cs = crop
        img = img.crop((int(cx * scale), int(cy * scale), int((cx + cw) * scale), int((cy + ch) * scale)))
        img = img.resize((int(cw * cs), int(ch * cs)), Image.LANCZOS)
    img.save(out_path)
    return img.size


if __name__ == "__main__":
    path = sys.argv[1] if len(sys.argv) > 1 else "../Butler_M35_PCB.kicad_sch"
    print(render(path, "../images/原理图_总览.png", scale=2.6))
    print(render(path, "../images/原理图_主控区.png", crop_ref="U1", pad_mm=50, zoom=7))
    print(render(path, "../images/原理图_电源区.png", crop_ref="U8", pad_mm=34, zoom=9))
