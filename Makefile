PY ?= python3
SRC := src

.PHONY: all schematic place route zones pcb preview verify fabric fw-test fw-check recv case drawing help

all: schematic pcb verify

# 原理图 + 符号库 + 封装库 + BOM + 引脚映射表（秒级）
schematic:
	cd $(SRC) && $(PY) sch.py

# 0402 阻容自动摆放
place:
	cd $(SRC) && $(PY) place.py

# 8 方向 A* 布线，约 5 分钟
route:
	cd $(SRC) && $(PY) route.py

# 内电平面填充
zones:
	cd $(SRC) && $(PY) zones.py

# 渲染板面图 + 导出 KiCad / Gerber / 钻孔 / 网表 / 坐标
pcb:
	cd $(SRC) && $(PY) render.py && $(PY) export.py

# 原理图预览（PNG + 4 页 PDF）
preview:
	cd $(SRC) && $(PY) schview.py && $(PY) schsvg.py

# 交付前一致性核对
verify:
	cd $(SRC) && $(PY) verify.py

# 固件：纯逻辑单测（gcc，不需要 ESP-IDF）
fw-test:
	cd firmware/test && $(MAKE) && ./host_test

# 固件：结构自检（include / 声明实现 / 括号 / CMake 覆盖 / 宏定义）
fw-check:
	$(PY) tools/check_firmware.py

# 主机接收端（板子上传落盘 + 语音回推），另开终端跑 node_sim 验证
recv:
	$(PY) tools/butler_node_receiver.py --port 8421

# 外壳：重出 8 个 STL + 渲染图（约 10 秒）
case:
	cd enclosure && $(PY) case.py && $(PY) exploded.py

# 外壳：重出 A3 工程图（PDF + PNG）
drawing:
	cd enclosure && $(PY) drawing.py

# 重新打包下单 zip
fabric:
	rm -f Butler_M35_Gerber.zip && cd gerber && zip -q -r ../Butler_M35_Gerber.zip .

# 从零重来一遍（布线耗时较长）
rebuild: schematic place route zones pcb preview verify fabric

help:
	@grep -E "^# " -B0 Makefile | head -20
