# -*- coding: utf-8 -*-
"""内层平面（L2 GND / L3 3V3）的填充多边形"""
import json, math
from shapely.geometry import Polygon, box, Point, LineString
from shapely.ops import unary_union
import board as B

ROUTES = json.load(open("routes.json"))
CLEAR = 0.22


def board_poly():
    # 35 x 35 圆角 1.5
    p = [(-0.0, 1.5)]
    r = 1.5
    pts = []
    for cx, cy, a0 in [(1.5, 1.5, 180), (33.5, 1.5, 270), (33.5, 33.5, 0), (1.5, 33.5, 90)]:
        for k in range(0, 13):
            a = math.radians(a0 + k * 7.5)
            pts.append((cx + r * math.cos(a), cy + r * math.sin(a)))
    return Polygon(pts)


def obstacles_for(net, bcu=False):
    """不属于该网络的焊盘/过孔/走线"""
    geos = []
    for p in B.all_pads():
        if p["net"] and p["net"] != net:
            if p["shape"] == "circ":
                geos.append(Point(p["x"], p["y"]).buffer(p["w"] / 2 + CLEAR, 24))
            else:
                geos.append(box(p["x"] - p["w"] / 2, p["y"] - p["h"] / 2, p["x"] + p["w"] / 2,
                                p["y"] + p["h"] / 2).buffer(CLEAR, 8))
    for x, y, n in ROUTES["vias"]:
        if n != net:
            geos.append(Point(x, y).buffer(0.2 + CLEAR, 24))
    if bcu:
        # B.Cu 铺铜还要避开同层其它网络的走线
        for n, lay, ax, ay, bx, by, w in ROUTES["segs"]:
            if lay == 1 and n != net:
                geos.append(LineString([(ax, ay), (bx, by)]).buffer(w / 2 + CLEAR, 8))
    return unary_union(geos)


def zone(net, extra_cut=(), bcu=False):
    poly = board_poly().buffer(-0.35, 8)
    cuts = [obstacles_for(net, bcu=bcu)]
    # 后加的位号（D7/C48）离既有焊盘太近，铺铜额外退让 0.35 mm，避免压焊盘
    for p_ in B.all_pads():
        if p_["ref"] in ("D7", "C48"):
            cuts.append(box(p_["x"] - p_["w"] / 2 - 0.35, p_["y"] - p_["h"] / 2 - 0.35,
                            p_["x"] + p_["w"] / 2 + 0.35, p_["y"] + p_["h"] / 2 + 0.35))
    if extra_cut:
        cuts.append(unary_union(extra_cut))
    out = poly.difference(unary_union(cuts))
    ext, holes = [], []
    for g in getattr(out, "geoms", [out]):
        # 丢掉 <0.5 mm² 的孤立碎铜，避免悬空小岛
        if g.is_empty or g.area < 0.5:
            continue
        ext.append(list(g.exterior.coords))
        for hole in g.interiors:
            if Polygon(hole).area > 0.01:
                holes.append(list(hole.coords))
    return dict(ext=ext, holes=holes)


# WROOM-1 天线左侧外伸；板内留 3.5×18mm 四层禁铜区。
ANT = box(0.0, 17.0, 3.5, 35.0)

if __name__ == "__main__":
    r1 = zone("GND", [ANT])
    r2 = zone("3V3", [ANT])
    r3 = zone("GND", [ANT], bcu=True)
    json.dump(dict(gnd=r1, v33=r2, bcu=r3), open("zones.json", "w"))
    print("GND", len(r1["ext"]), "块 /", len(r1["holes"]), "孔；3V3", len(r2["ext"]), "块 /",
          len(r2["holes"]), "孔；B.Cu GND", len(r3["ext"]), "块 /", len(r3["holes"]), "孔")
