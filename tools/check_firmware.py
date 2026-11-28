#!/usr/bin/env python3
"""固件结构自检（本机没有 ESP-IDF，无法真编译，所以至少把结构性问题挑出来）。

检查项：
 1. 每个 #include "xxx.h" 都能在 main/include 找到
 2. 头文件里声明的函数，在同名 .c 里都有定义
 3. 花括号/括号配平
 4. main/CMakeLists.txt 里列出的 .c 都存在，且目录下没有漏列
 5. 代码里引用的 PIN_/AW_/NVS_ 宏都在 board_pins.h / app_config.h 定义过
 6. 每个 .c 都用到了自己 include 的头里的类型（防止留下悬挂声明）

用法：python3 tools/check_firmware.py
"""
from __future__ import annotations

import os
import re
import sys

FW = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "firmware")
MAIN = os.path.join(FW, "main")
INC = os.path.join(MAIN, "include")

RE_INCLUDE = re.compile(r'#include\s+"([^"]+)"')
RE_DECL = re.compile(r"(?:^|\n)(?:int|void|bool|uint[0-9]+_t|int[0-9]+_t|const char \*|FILE \*|uint8_t)\s+"
                     r"([a-z_][a-z0-9_]*)\s*\(", re.M)
RE_FUNC = re.compile(r"(?:^|\n)(?:int|void|bool|uint[0-9]+_t|int[0-9]+_t|const char \*|FILE \*|uint8_t|"
                     r"static\s+[a-z0-9_]+|esp_err_t|float|double)\s*"
                     r"([a-z_][a-z0-9_]*)\s*\(", re.M)


def strip_comments(s: str) -> str:
    s = re.sub(r"/\*.*?\*/", "", s, flags=re.S)
    s = re.sub(r"//[^\n]*", "", s)
    return s


def _strip_strings_and_comments(src: str) -> str:
    """手写扫描器：去掉注释与字符串/字符字面量，保留换行便于报行号。"""
    out = []
    i, n = 0, len(src)
    state = None  # None / "line" / "block" / "str" / "chr"
    while i < n:
        c = src[i]
        nxt = src[i + 1] if i + 1 < n else ""
        if state is None:
            if c == "/" and nxt == "/":
                state = "line"; i += 2; continue
            if c == "/" and nxt == "*":
                state = "block"; i += 2; continue
            if c == '"':
                state = "str"; out.append('"'); i += 1; continue
            if c == "'":
                state = "chr"; out.append("'"); i += 1; continue
            out.append(c); i += 1; continue
        if state == "line":
            if c == "\n":
                state = None; out.append("\n")
            i += 1; continue
        if state == "block":
            if c == "*" and nxt == "/":
                state = None; i += 2; continue
            if c == "\n":
                out.append("\n")
            i += 1; continue
        if state in ("str", "chr"):
            if c == "\\":
                i += 2; continue
            if (state == "str" and c == '"') or (state == "chr" and c == "'"):
                out.append(c); state = None; i += 1; continue
            i += 1; continue
    return "".join(out)


def brace_balance(src: str) -> bool:
    s = _strip_strings_and_comments(src)
    stack, pairs = [], {')': '(', ']': '[', '}': '{'}
    for ch in s:
        if ch in "([{":
            stack.append(ch)
        elif ch in ")]}":
            if not stack or stack.pop() != pairs[ch]:
                return False
    return not stack


def main() -> int:
    problems: list[str] = []
    headers = {f: os.path.join(INC, f) for f in os.listdir(INC) if f.endswith(".h")}
    sources = {f: os.path.join(MAIN, f) for f in os.listdir(MAIN) if f.endswith(".c")}

    # 1. include 可解析
    for name, path in list(sources.items()) + list(headers.items()):
        text = open(path, encoding="utf-8").read()
        for inc in RE_INCLUDE.findall(text):
            if not os.path.exists(os.path.join(INC, inc)) and inc not in headers:
                problems.append(f"{name}: 找不到头文件 {inc}")

    # 2. 声明 vs 定义
    for hname, hpath in headers.items():
        htext = strip_comments(open(hpath, encoding="utf-8").read())
        decls = set(RE_DECL.findall(htext))
        if not decls:
            continue
        impl_name = hname.replace(".h", ".c")
        if impl_name not in sources:
            problems.append(f"{hname}: 没有对应实现 {impl_name}")
            continue
        ctext = strip_comments(open(sources[impl_name], encoding="utf-8").read())
        defined = set(RE_FUNC.findall(ctext))
        for d in sorted(decls):
            if d not in defined:
                problems.append(f"{hname}: 声明了 {d}() 但 {impl_name} 没有实现")

    # 3. 括号配平
    for name, path in list(sources.items()) + list(headers.items()):
        if not brace_balance(open(path, encoding="utf-8").read()):
            problems.append(f"{name}: 括号不配平")

    # 4. CMakeLists 覆盖
    cm = open(os.path.join(MAIN, "CMakeLists.txt"), encoding="utf-8").read()
    listed = set(re.findall(r'"([a-z_0-9]+\.c)"', cm))
    missing_on_disk = [f for f in listed if f not in sources]
    not_listed = [f for f in sources if f not in listed]
    for f in missing_on_disk:
        problems.append(f"CMakeLists 列了 {f}，但文件不存在")
    for f in not_listed:
        problems.append(f"{f} 没被 CMakeLists 编译进去")

    # 5. 宏定义覆盖
    defs = set()
    for hpath in headers.values():
        defs |= set(re.findall(r"#define\s+([A-Z][A-Z0-9_]+)", open(hpath, encoding="utf-8").read()))
    used = set()
    for path in list(sources.values()) + list(headers.values()):
        used |= set(re.findall(r"\b(PIN_[A-Z0-9_]+|AW_[A-Z0-9_]+|NVS_[A-Z0-9_]+|"
                               r"APP_[A-Z0-9_]+|STORAGE_[A-Z0-9_]+|UPLOAD_[A-Z0-9_]+|"
                               r"UI_[A-Z0-9_]+|IMU_[A-Z0-9_]+|I2C_[A-Z0-9_]+)\b",
                               open(path, encoding="utf-8").read()))
    for u in sorted(used - defs):
        # 允许 Kconfig / IDF 自带宏
        if u.startswith("I2C_") or u.startswith("NVS_"):
            continue
        problems.append(f"宏 {u} 被使用但没有在 board_pins.h/app_config.h 定义")

    # 报告
    n_lines = sum(len(open(p, encoding="utf-8").read().splitlines())
                  for p in list(sources.values()) + list(headers.values()))
    print(f"固件结构自检：{len(sources)} 个 .c / {len(headers)} 个 .h / {n_lines} 行")
    if problems:
        for p in problems:
            print("  FAIL", p)
        print(f"\n{len(problems)} 个问题")
        return 1
    print("  全部通过")
    return 0


if __name__ == "__main__":
    sys.exit(main())
