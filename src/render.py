# -*- coding: utf-8 -*-
"""把板子渲染成图：顶层 / 底层 / 内层平面 / 装配图"""
import json, math
from PIL import Image, ImageDraw, ImageFont
import board as B

R = json.load(open("routes.json"))
Z = json.load(open("zones.json"))
SS = 2                    # 超采样
PPM = 46 * SS             # px / mm
M = 2.0                   # 边距 mm


def T(x, y):
    return (x + M) * PPM, (35 - y + M) * PPM


W = int((35 + 2 * M) * PPM)


def font(size_mm):
    px = int(size_mm * PPM)
    for p in ("/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
              "/usr/share/fonts/truetype/dejavu/DejaVuSansCondensed.ttf"):
        try:
            return ImageFont.truetype(p, px)
        except Exception:
            pass
    return ImageFont.load_default()


def rounded(d, col, fill, w=2):
    x0, y0 = T(0, 35)
    x1, y1 = T(35, 0)
    d.rounded_rectangle([x0, y0, x1, y1], radius=1.5 * PPM, outline=col, width=w, fill=fill)


def draw_traces(d, L, color):
    for n, layer, ax, ay, bx, by, w in R["segs"]:
        if layer != L:
            continue
        x0, y0 = T(ax, ay)
        x1, y1 = T(bx, by)
        wpx = max(1, w * PPM)
        d.line([x0, y0, x1, y1], fill=color, width=int(wpx))
        # 端点圆头
        r = wpx / 2
        for (x, y) in ((x0, y0), (x1, y1)):
            d.ellipse([x - r, y - r, x + r, y + r], fill=color)


def draw_vias(d, color, ring=None):
    for x, y, n in R["vias"]:
        cx, cy = T(x, y)
        r = 0.1 * PPM
        rr = 0.2 * PPM
        if ring:
            d.ellipse([cx - rr, cy - rr, cx + rr, cy + rr], fill=ring)
        d.ellipse([cx - r, cy - r, cx + r, cy + r], fill=color)
        d.ellipse([cx - r * 0.45, cy - r * 0.45, cx + r * 0.45, cy + r * 0.45],
                  fill=(25, 25, 25))


def draw_pads(d, color, outline=None):
    for p in B.all_pads():
        x0, y0 = T(p["x"] - p["w"] / 2, p["y"] + p["h"] / 2)
        x1, y1 = T(p["x"] + p["w"] / 2, p["y"] - p["h"] / 2)
        if p["shape"] == "circ":
            d.ellipse([x0, y0, x1, y1], fill=color, outline=outline)
        else:
            d.rounded_rectangle([x0, y0, x1, y1], radius=min(2, (x1 - x0) / 5), fill=color, outline=outline)


def draw_silk(d, color, refs=True, fsize=0.7, all_refs=False):
    for c in B.M.C.values():
        b = B.body_rect(c)
        p0 = T(b[0], b[3])
        p1 = T(b[2], b[1])
        d.rectangle([p0[0], p0[1], p1[0], p1[1]], outline=color, width=max(1, int(0.03 * PPM)))
        if refs and (all_refs or c["body"][0] * c["body"][1] > 1.6):
            tx = p0[0]
            ty = p1[1] + int(0.07 * PPM)
            d.text((tx, ty), c["ref"], fill=color, font=font(fsize))
    d.text(T(1.3, 34.3), f"BUTLER M35  {B.M.REV}", fill=color, font=font(1.05))
    d.text(T(1.3, 0.95), "35.00 x 35.00  R1.5  4L 1.6mm  ENIG", fill=color, font=font(0.68))


def render_top(path="../images/pcb_top.png"):
    img = Image.new("RGB", (W, W), (255, 255, 255))
    d = ImageDraw.Draw(img)
    rounded(d, (10, 20, 16), (11, 74, 52), w=int(0.06 * PPM))
    draw_traces(d, 0, (44, 141, 101))
    draw_pads(d, (196, 160, 78), (150, 120, 55))
    draw_vias(d, (190, 155, 76), (30, 90, 66))
    draw_silk(d, (232, 236, 232))
    img.save(path)
    return path


def render_bottom(path="../images/pcb_bottom.png"):
    img = Image.new("RGB", (W, W), (255, 255, 255))
    d = ImageDraw.Draw(img)
    rounded(d, (10, 20, 16), (11, 74, 52), w=int(0.06 * PPM))
    # V1.3：底层 GND 铺铜
    z = Z.get("bcu")
    if z:
        for ring in z["ext"]:
            d.polygon([T(x, y) for x, y in ring], fill=(18, 96, 68))
        for ring in z["holes"]:
            d.polygon([T(x, y) for x, y in ring], fill=(11, 74, 52))
    draw_traces(d, 1, (44, 141, 101))
    draw_vias(d, (190, 155, 76), (30, 90, 66))
    d.text(T(2.2, 2.2), "BOTTOM · B.Cu + GND", fill=(232, 236, 232), font=font(0.9))
    img.save(path)
    return path


def poly(d, cnt, fill):
    d.polygon([T(x, y) for x, y in cnt], fill=fill)


def render_plane(key, path, label):
    img = Image.new("RGB", (W, W), (255, 255, 255))
    d = ImageDraw.Draw(img)
    rounded(d, (10, 20, 16), (11, 74, 52), w=int(0.06 * PPM))
    z = Z[key]
    ext = z["ext"] if isinstance(z, dict) else z
    holes = z.get("holes", []) if isinstance(z, dict) else []
    gold = (196, 160, 78)
    for ring in ext:
        d.polygon([T(x, y) for x, y in ring], fill=gold)
    for ring in holes:
        d.polygon([T(x, y) for x, y in ring], fill=(11, 74, 52))
        d.line([T(x, y) for x, y in ring] + [T(*ring[0])], fill=(150, 122, 60), width=1)
    d.text(T(2.2, 2.2), label, fill=(240, 240, 240), font=font(1.0))
    img.save(path)
    return path


def render_assembly(path="../images/装配图.png"):
    img = Image.new("RGB", (W, W), (255, 255, 255))
    d = ImageDraw.Draw(img)
    x0, y0 = T(0, 35); x1, y1 = T(35, 0)
    d.rounded_rectangle([x0, y0, x1, y1], radius=1.5 * PPM, outline=(20, 20, 20),
                        width=int(0.05 * PPM), fill=(248, 249, 250))
    # 网格 5mm
    for mm in range(5, 35, 5):
        p = T(mm, 0); q = T(mm, 35)
        d.line([p[0], p[1], q[0], q[1]], fill=(225, 228, 232))
        r = T(0, mm); s = T(35, mm)
        d.line([r[0], r[1], s[0], s[1]], fill=(225, 228, 232))
    draw_traces(d, 0, (215, 222, 228))
    draw_traces(d, 1, (205, 214, 222))
    draw_pads(d, (60, 70, 90))
    draw_vias(d, (90, 100, 120))
    draw_silk(d, (40, 45, 60), refs=True, all_refs=True, fsize=0.5)
    # 器件本体浅色
    for c in B.M.C.values():
        b = B.body_rect(c)
        a = T(b[0], b[3]); e = T(b[2], b[1])
        d.rectangle([a[0], a[1], e[0], e[1]], fill=(238, 240, 244))
        d.rectangle([a[0], a[1], e[0], e[1]], outline=(120, 128, 140))
    draw_pads(d, (60, 70, 90))
    draw_silk(d, (40, 45, 60), refs=True, all_refs=True, fsize=0.5)
    # 尺寸标注
    f = font(1.1)
    o = T(0, -0.9)
    d.line([T(0, 0)[0], o[1], T(35, 0)[0], o[1]], fill=(20, 20, 20), width=2)
    for xx in (0, 35):
        a = T(xx, 0)
        d.line([a[0], a[1] + 12, a[0], a[1] - 26], fill=(20, 20, 20), width=2)
    t = "35.00 mm"
    tw = d.textlength(t, font=f)
    d.text(((T(17.5, 0)[0] - tw / 2), o[1] - 34), t, fill=(20, 20, 20), font=f)
    p = T(-0.9, 35); q = T(-0.9, 0)
    d.line([p[0], p[1], q[0], q[1]], fill=(20, 20, 20), width=2)
    t2 = Image.new("RGBA", (int(tw + 10), int(1.6 * PPM)), (255, 255, 255, 0))
    dd = ImageDraw.Draw(t2)
    dd.text((2, 0), "35.00 mm", fill=(20, 20, 20), font=f)
    t2 = t2.rotate(90, expand=True)
    img.paste(t2, (int(p[0] - 1.1 * PPM), int((p[1] + q[1]) / 2 - t2.size[1] / 2)), t2)
    img.save(path)
    return path


def downscale(path):
    im = Image.open(path)
    im = im.resize((im.width // SS, im.height // SS), Image.LANCZOS)
    im.save(path)


if __name__ == "__main__":
    for p in [render_top(), render_bottom(),
              render_plane("gnd", "../images/pcb_L2_GND.png", "L2 · GND"),
              render_plane("v33", "../images/pcb_L3_3V3.png", "L3 · +3V3")]:
        downscale(p)
    render_assembly()
    downscale("../images/装配图.png")
    print("ok")
