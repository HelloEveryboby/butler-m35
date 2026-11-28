# -*- coding: utf-8 -*-
"""加载摆放结果后的公共几何层"""
import json, math, os
import model as M

HERE = os.path.dirname(os.path.abspath(__file__))
pl = json.load(open(os.path.join(HERE, "placement.json")))
for ref, (x, y, r) in pl.items():
    M.C[ref]["cx"], M.C[ref]["cy"], M.C[ref]["rot"] = x, y, r


def rot(px, py, deg):
    a = math.radians(deg)
    ca, sa = math.cos(a), math.sin(a)
    return px * ca - py * sa, px * sa + py * ca


def pad_abs(c, p):
    dx, dy = rot(p["x"], p["y"], c["rot"])
    w, h = p["w"], p["h"]
    if c["rot"] in (90, 270):
        w, h = h, w
    return dict(x=c["cx"] + dx, y=c["cy"] + dy, w=w, h=h, shape=p["shape"],
                net=p["net"], n=p["n"], ref=c["ref"])


def all_pads():
    out = []
    for c in M.C.values():
        for p in c["pads"]:
            out.append(pad_abs(c, p))
    return out


def body_rect(c):
    w, h = c["body"]
    if c["rot"] in (90, 270):
        w, h = h, w
    return c["cx"] - w / 2, c["cy"] - h / 2, c["cx"] + w / 2, c["cy"] + h / 2
