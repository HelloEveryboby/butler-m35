from PIL import Image, ImageDraw, ImageFont
W, H, SS = 1400, 640, 8
img = Image.new("RGB", (W * SS, H * SS), "white")
d = ImageDraw.Draw(img)
FJ = "/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc"
FB = "/usr/share/fonts/opentype/noto/NotoSansCJK-Bold.ttc"
f1 = ImageFont.truetype(FB, 30 * SS)
f2 = ImageFont.truetype(FJ, 20 * SS)
f3 = ImageFont.truetype(FJ, 17 * SS)
fb = ImageFont.truetype(FB, 17 * SS)

d.text((40 * SS, 30 * SS), "6 层叠层与阻抗控制（成品 1.6 mm）", fill="#0F172A", font=f1)
d.text((40 * SS, 76 * SS), "L2 整片地、L5 整片 3.3 V；L3/L4 为内层信号（各贴一片平面）；射频与 USB 走 L1，eMMC 4-bit 总线走 L6",
       fill="#475569", font=f2)
x0, x1 = 300 * SS, 980 * SS
y = 130 * SS
rows = [("L1  F.Cu", "信号 / 射频 / 器件焊盘", 24 * SS, "#B87333", "0.035 mm"),
        ("PP 1080", "半固化片  εr 4.3", 40 * SS, "#AFC3D9", "0.100 mm"),
        ("L2  In1.Cu", "GND 完整参考面（禁止分割）", 24 * SS, "#B87333", "0.035 mm"),
        ("Core FR4", "芯板  εr 4.3", 96 * SS, "#D5DCE4", "0.500 mm"),
        ("L3  In2.Cu", "内层信号（贴 L2 地）", 24 * SS, "#B87333", "0.035 mm"),
        ("PP 1080", "半固化片  εr 4.3", 40 * SS, "#AFC3D9", "0.100 mm"),
        ("L4  In3.Cu", "内层信号（贴 L5 电源）", 24 * SS, "#B87333", "0.035 mm"),
        ("Core FR4", "芯板  εr 4.3", 96 * SS, "#D5DCE4", "0.500 mm"),
        ("L5  In4.Cu", "+3V3 平面", 24 * SS, "#B87333", "0.035 mm"),
        ("PP 1080", "半固化片  εr 4.3", 40 * SS, "#AFC3D9", "0.100 mm"),
        ("L6  B.Cu", "信号（背面，eMMC 扇出）", 24 * SS, "#B87333", "0.035 mm")]
for name, desc, h, col, th in rows:
    d.rectangle([x0, y, x1, y + h], fill=col, outline="#334155", width=SS)
    d.text((40 * SS, y + h / 2 - 12 * SS), name, fill="#0F172A", font=fb)
    d.text((x0 + 14 * SS, y + h / 2 - 11 * SS), desc, fill="#1F2937" if h > 40 * SS else "#F8FAFC", font=f3)
    d.text((x1 + 16 * SS, y + h / 2 - 11 * SS), th, fill="#475569", font=f3)
    y += h
d.line([x0 - 8 * SS, 130 * SS - 14 * SS, x0 - 8 * SS, y + 14 * SS], fill="#0F172A", width=2 * SS)
d.text((x0 - 70 * SS, y + 22 * SS), "总厚 1.60 ±0.16 mm", fill="#0F172A", font=f3)
d.text((40 * SS, y + 62 * SS), "50 Ω 单端（L1/L6 微带，H = 0.10 mm）：线宽 0.18–0.20 mm；90 Ω 差分（USB D±）：0.15/0.15 mm，间距 0.10 mm",
       fill="#334155", font=f3)
d.text((40 * SS, y + 90 * SS), "内层信号与相邻平面间距 0.10 mm，回流路径短；WROOM 天线左侧外伸，板内 3.5×18 mm 区域六层禁铜",
       fill="#334155", font=f3)
img.resize((W * 2, H * 2), Image.LANCZOS).save("../images/叠层剖面.png")
print("ok")
