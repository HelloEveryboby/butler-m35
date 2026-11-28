# 爆层（分解）渲染：把 7 个零件按装配顺序拉开，看层级关系
import numpy as np
import case as C
import raster

def tris(m):
    mb = m.to_mesh()
    v = np.asarray(mb.vert_properties)[:, :3]
    return v[np.asarray(mb.tri_verts)]

parts, (k1, k2) = C.assemble()
layers = [
    (parts["下壳"], 0.0),
    (parts["银圈"], 8.0),
    (parts["上壳"], 30.0),
    (parts["导光条"], 48.0),
    (parts["镜头压环"], 55.0),
    (parts["镜头玻璃"], 60.0),
    (parts["红外窗口"], 65.0),
]
assy = []
for m, dz in layers:
    assy.append((tris(m.translate((0, 0, dz))), C.COLOR_TOP))
assy.append((tris(k1.translate((24, 0, 2))), C.COLOR_KEY))
assy.append((tris(k2.translate((24, 0, 2))), C.COLOR_KEY))

raster.render(assy, "images/分解图.png", yaw=-38, pitch=26,
              focus=(0, 0, 30), extent=54, w=1800, h=1800, shadow=False)
print("分解图完成")
