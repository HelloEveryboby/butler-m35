#!/usr/bin/env python3
"""极简软件光栅渲染器（numpy z-buffer），用来把这套外壳 STL 渲成图。

不依赖 OpenGL / pyrender：正交或弱透视相机 + 平行光 + 深度缓冲，
三角面几千个，几秒出图。产物是干净的灰底产品图。
"""
from __future__ import annotations

import numpy as np

BG = np.array([0.936, 0.945, 0.955])


def load_stl(path: str) -> tuple[np.ndarray, np.ndarray]:
    with open(path, "rb") as f:
        f.read(80)
        n = int(np.frombuffer(f.read(4), dtype=np.uint32)[0])
        data = np.frombuffer(f.read(n * 50), dtype=np.uint8)
    data = data.reshape(n, 50)[:, 12:].view(np.float32).reshape(n, 12)
    tris = data[:, 3:].reshape(n, 3, 3).astype(np.float64)
    return tris


def load_stl_array(path: str):
    """从 STL 文件读三角面（给 case.py 用）"""
    return load_stl(path)


def camera(yaw: float, pitch: float):
    """返回 (right, up, forward)，forward 是从相机指向场景的方向。"""
    y, p = np.radians(yaw), np.radians(pitch)
    fwd = np.array([np.cos(p) * np.sin(y), -np.cos(p) * np.cos(y), -np.sin(p)])
    right = np.cross(np.array([0, 0, 1.0]), fwd)
    if np.linalg.norm(right) < 1e-6:
        right = np.array([1.0, 0, 0])
    right /= np.linalg.norm(right)
    up = np.cross(fwd, right)
    return right, up, fwd


def render(meshes, out_path: str, yaw: float = 32, pitch: float = 26,
           focus=(0, 0, 7), extent=27.0, w: int = 1600, h: int = 1600,
           ss: int = 2, bg=BG, shadow=True):
    W, H = w * ss, h * ss
    right, up, fwd = camera(yaw, pitch)
    F = np.asarray(focus, dtype=float)

    img = np.ones((H, W, 3)) * bg
    zbuf = np.full((H, W), np.inf)
    scale = (H * 0.5) / extent

    def project(pts):
        d = pts - F
        sx = d @ right * scale + W / 2
        sy = H / 2 - d @ up * scale
        sz = d @ fwd
        return sx, sy, sz

    lights = [np.array([-0.45, -0.7, 0.55]), np.array([0.5, 0.3, -0.2])]
    lights = [l / np.linalg.norm(l) for l in lights]

    # 地面阴影：把模型投影到 z=0 平面，做个柔和暗斑
    shadow_mask = None
    if shadow:
        shadow_mask = np.zeros((H, W))
        for tris, *_ in meshes:
            pts = tris.reshape(-1, 3)
            pts = pts[np.abs(pts[:, 2]) < 40]
            for zz, strength in ((0.0, 0.30), (0.35, 0.22), (0.8, 0.14)):
                p2 = pts.copy()
                p2[:, 2] = zz
                sx, sy, _ = project(p2)
                for i in range(0, len(sx), 3):
                    x0, y0 = int(sx[i]), int(sy[i])
                    if 0 <= x0 < W and 0 <= y0 < H:
                        r = int(max(2, 6 * ss))
                        ys, xs = np.ogrid[-r:r + 1, -r:r + 1]
                        k = np.clip(1 - np.sqrt(xs ** 2 + ys ** 2) / r, 0, 1) * strength
                        x_lo, x_hi = max(0, x0 - r), min(W, x0 + r + 1)
                        y_lo, y_hi = max(0, y0 - r), min(H, y0 + r + 1)
                        shadow_mask[y_lo:y_hi, x_lo:x_hi] = np.maximum(
                            shadow_mask[y_lo:y_hi, x_lo:x_hi],
                            k[y_lo - (y0 - r):y_hi - (y0 - r), x_lo - (x0 - r):x_hi - (x0 - r)])

        img = img * (1 - shadow_mask[..., None] * np.array([0.75, 0.78, 0.82]))

    for entry in meshes:
        tris, color = entry[0], entry[1]
        alpha = entry[2] if len(entry) > 2 else 1.0
        P = tris.reshape(-1, 3)
        sx, sy, sz = project(P)
        SX, SY, SZ = sx.reshape(-1, 3), sy.reshape(-1, 3), sz.reshape(-1, 3)

        n = np.cross(tris[:, 1] - tris[:, 0], tris[:, 2] - tris[:, 0])
        ln = np.linalg.norm(n, axis=1, keepdims=True)
        n = np.divide(n, np.where(ln == 0, 1, ln))
        base = np.array(color, dtype=float)

        # 着色：主光 + 补光 + 环境
        kd = np.clip(n @ lights[0], 0, 1) * 0.85 + np.clip(n @ lights[1], 0, 1) * 0.35
        spec = np.clip(n @ np.array([0.2, -0.35, 0.91]), 0, 1) ** 24 * 0.35
        shade = np.clip(0.28 + kd, 0, 1.5)[:, None]
        col = np.clip(base[None, :] * shade + spec[:, None], 0, 1)

        for t in range(len(tris)):
            x0, x1 = SX[t].min(), SX[t].max()
            y0, y1 = SY[t].min(), SY[t].max()
            if x1 < 0 or y1 < 0 or x0 >= W or y0 >= H:
                continue
            xa, xb = max(0, int(np.floor(x0)), ), min(W - 1, int(np.ceil(x1)))
            ya, yb = max(0, int(np.floor(y0))), min(H - 1, int(np.ceil(y1)))
            if xb < xa or yb < ya:
                continue
            xs = np.arange(xa, xb + 1) + 0.5
            ys = np.arange(ya, yb + 1) + 0.5
            X, Y = np.meshgrid(xs, ys)

            ax_, ay_ = SX[t, 0], SY[t, 0]
            bx_, by_ = SX[t, 1], SY[t, 1]
            cx_, cy_ = SX[t, 2], SY[t, 2]
            den = (by_ - cy_) * (ax_ - cx_) + (cx_ - bx_) * (ay_ - cy_)
            if abs(den) < 1e-12:
                continue
            l1 = ((by_ - cy_) * (X - cx_) + (cx_ - bx_) * (Y - cy_)) / den
            l2 = ((cy_ - ay_) * (X - cx_) + (ax_ - cx_) * (Y - cy_)) / den
            l3 = 1 - l1 - l2
            inside = (l1 >= -1e-6) & (l2 >= -1e-6) & (l3 >= -1e-6)
            if not inside.any():
                continue

            z = l1 * SZ[t, 0] + l2 * SZ[t, 1] + l3 * SZ[t, 2]
            sub = zbuf[ya:yb + 1, xa:xb + 1]
            win = inside & (z < sub)
            if not win.any():
                continue
            sub[win] = z[win]
            img[ya:yb + 1, xa:xb + 1][win] = (1 - alpha) * img[ya:yb + 1, xa:xb + 1][win] + alpha * col[t]

    img = np.clip(img, 0, 1)
    if ss > 1:
        img = img.reshape(h, ss, w, ss, 3).mean(axis=(1, 3))
    save_png(img, out_path)


def save_png(img: np.ndarray, path: str) -> None:
    from PIL import Image
    Image.fromarray((img * 255 + 0.5).astype(np.uint8)).save(path)
