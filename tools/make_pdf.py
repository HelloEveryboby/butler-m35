#!/usr/bin/env python3
"""把 Markdown 设计文档渲染成 A4 PDF：pandoc → HTML → WeasyPrint。

用法：
    python3 tools/make_pdf.py PCB设计说明.md Butler_M35_PCB设计说明.pdf
    python3 tools/make_pdf.py --all        # 重出全部成册文档

这样做的好处是文档和板子一样可重跑：改了 md 就能出同版式 PDF，
不需要手工排版，也不会出现 md 已更新、PDF 还是上一版的情况。
"""
from __future__ import annotations

import os
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent

CSS = """
@page {
  size: A4;
  margin: 16mm 14mm 16mm 14mm;
  @bottom-center { content: counter(page) " / " counter(pages);
                   font: 8.5pt "Noto Sans CJK SC"; color: #64748b; }
}
body { font-family: "Noto Sans CJK SC", sans-serif; font-size: 9.6pt; line-height: 1.55;
       color: #1f2937; }
h1 { font-size: 19pt; color: #0f172a; border-bottom: 2.2pt solid #0f172a;
     padding-bottom: 4pt; margin: 0 0 10pt; }
h2 { font-size: 13.5pt; color: #0f172a; margin: 16pt 0 6pt;
     border-left: 4pt solid #2563eb; padding-left: 6pt; }
h3 { font-size: 11pt; color: #1e293b; margin: 11pt 0 4pt; }
p, li { text-align: justify; }
table { border-collapse: collapse; width: 100%; margin: 7pt 0 10pt; font-size: 8.8pt; }
th { background: #eef2f7; color: #0f172a; font-weight: 600; }
th, td { border: 0.6pt solid #cbd5e1; padding: 3.2pt 5pt; vertical-align: top; }
tr:nth-child(even) td { background: #f8fafc; }
code { font-family: "Noto Sans Mono CJK SC", monospace; font-size: 8.6pt;
       background: #f1f5f9; padding: 0 2pt; border-radius: 2pt; }
pre { background: #f8fafc; border: 0.6pt solid #e2e8f0; border-radius: 3pt;
      padding: 6pt 8pt; font-size: 8.2pt; line-height: 1.4; white-space: pre-wrap; }
pre code { background: none; padding: 0; }
img { max-width: 100%; }
blockquote { margin: 6pt 0; padding: 4pt 8pt; border-left: 3pt solid #94a3b8;
             background: #f8fafc; color: #334155; }
hr { border: none; border-top: 0.7pt solid #cbd5e1; margin: 10pt 0; }
a { color: #1d4ed8; text-decoration: none; }
"""


def build(md: Path, pdf: Path) -> None:
    if not md.exists():
        raise SystemExit(f"找不到 {md}")
    build_dir = ROOT / ".build-docs"
    build_dir.mkdir(exist_ok=True)
    html = build_dir / (md.stem + ".html")
    css = build_dir / "doc.css"
    css.write_text(CSS, encoding="utf-8")
    # md 里的图片是相对仓库根目录的路径，所以 HTML 也要落在根目录下（.build-docs/），
    # 否则 WeasyPrint 会按 /tmp 去解析 images/*.png。
    subprocess.run(
        ["pandoc", str(md), "-f", "markdown", "-t", "html5", "--standalone",
         "--metadata", f"title={md.stem}", "--css", str(css), "-o", str(html)],
        check=True, cwd=ROOT)
    subprocess.run(["weasyprint", "-u", str(ROOT) + "/", str(html), str(pdf)],
                   check=True, cwd=ROOT)
    print(f"{md.name} -> {pdf.name}  {pdf.stat().st_size // 1024} KB")


DOCS = [("PCB设计说明.md", "Butler_M35_PCB设计说明.pdf")]


def main(argv: list[str]) -> int:
    if len(argv) == 2 and argv[1] == "--all":
        for src, dst in DOCS:
            build(ROOT / src, ROOT / dst)
        return 0
    if len(argv) != 3:
        print(__doc__)
        return 2
    build(Path(argv[1]).resolve(), Path(argv[2]).resolve())
    return 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv))