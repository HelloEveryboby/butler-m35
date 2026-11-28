# 外观 45° 视角：把两个侧按键染成高亮色，标出电源键位置
import numpy as np
import case as C
import raster


def tris(m):
    mb = m.to_mesh()
    v = np.asarray(mb.vert_properties)[:, :3]
    return v[np.asarray(mb.tri_verts)]


parts, (k1, k2, p1, p2) = C.assemble()
assy = [(tris(parts["下壳"]), C.COLOR_BOT), (tris(parts["银圈"]), C.COLOR_RING),
        (tris(parts["上壳"]), C.COLOR_TOP), (tris(parts["镜头压环"]), C.COLOR_RING),
        (tris(parts["镜头玻璃"]), C.COLOR_GLASS), (tris(parts["导光条"]), C.COLOR_PIPE),
        (tris(k1), (0.95, 0.45, 0.12)),        # 上窗：功能键 —— 橙
        (tris(k2), (0.90, 0.15, 0.10))]        # 下窗：电源键 —— 红
raster.render(assy, "images/按键位置.png", yaw=58, pitch=34,
              focus=(-4, 0, 7), extent=26.5, w=1600, h=1200, shadow=False)
print("ok")
