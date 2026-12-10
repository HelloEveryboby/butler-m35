#!/usr/bin/env python3
"""把交付文档里的统计占位符换成实际数字。

数据来源（都是脚本产物，不手填）：
  src/routes.json  —— 布线段数/过孔数/各网络用到的档位
  校验报告.md       —— 自检通过项数
用法：
  python3 tools/fill_docs.py [--check]
  --check 只报告还剩哪些占位符，不写文件（给 CI / pre-commit 用）
"""
from __future__ import annotations

import json
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
DOCS = ["README.md", "交付清单.md", "V2.1_打磨说明.md"]
PLACEHOLDER = re.compile(r"\{\{([A-Z0-9_]+)\}\}")


def load_tokens() -> dict[str, str]:
    routes = json.loads((ROOT / "src" / "routes.json").read_text(encoding="utf-8"))
    levels = routes.get("levels", {})
    lv2 = sorted(n for n, v in levels.items() if v == 2)
    routed = set(levels)
    sys.path.insert(0, str(ROOT / "src"))
    import board as B  # noqa: E402  与 route.py 共用同一份焊盘网表
    all_nets = {p["net"] for p in B.all_pads() if p["net"]} - {"GND", "3V3"}
    missing = sorted(all_nets - routed)

    tok = {
        "SEGS": str(len(routes.get("segs", []))),
        "VIAS": str(len(routes.get("vias", []))),
        "ROUTED": str(len(routed)),
        "LEVEL2_COUNT": str(len(lv2)),
        "LEVEL2_LIST": "、".join(lv2) if lv2 else "无",
        "UNROUTED": str(len(missing)),
        "UNROUTED_LIST": "、".join(missing) if missing else "无",
    }

    report = ROOT / "校验报告.md"
    if report.exists():
        text = report.read_text(encoding="utf-8")
        rows = [ln for ln in text.splitlines() if ln.startswith("| ") and "|" in ln[2:]]
        check_rows = [ln for ln in rows if not ln.startswith("| 检查项")]
        ok = sum(1 for ln in check_rows if "| 通过 |" in ln)
        tok["VERIFY_TOTAL"] = f"{ok} / {len(check_rows)}"
        tok["VERIFY_FAIL"] = str(len(check_rows) - ok)
    return tok


def main() -> int:
    check_only = "--check" in sys.argv
    tok = load_tokens()
    leftovers = 0
    for name in DOCS:
        path = ROOT / name
        if not path.exists():
            continue
        text = path.read_text(encoding="utf-8")
        new = PLACEHOLDER.sub(lambda m: tok.get(m.group(1), m.group(0)), text)
        rest = PLACEHOLDER.findall(new)
        if rest:
            leftovers += 1
            print(f"{name}: 未替换 {sorted(set(rest))}")
        if new != text and not check_only:
            path.write_text(new, encoding="utf-8")
            print(f"{name}: 已更新 {len(PLACEHOLDER.findall(text))} 处")
        elif new == text:
            print(f"{name}: 无占位符变更")
    print("统计：", {k: tok[k] for k in ("SEGS", "VIAS", "ROUTED", "LEVEL2_COUNT")})
    return 1 if (check_only and leftovers) else 0


if __name__ == "__main__":
    raise SystemExit(main())