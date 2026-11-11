"""dev-only：对给定页跑候选/符号图提取，写 `structure-{corpus}.json`（P1 结构层产物）。

不是产品 CLI 参数、不进 run 管线；输入用已冻结的 pageset（locate 产物）+ 页图（class-5
用拼页、class-3 用原页），TAB 块优先复用离线 `tab-geometry.json`（不重跑字形 kNN/模型）。

用法（class-5 拼页；输出必须写可写目录，例如 TEMP，不写仓库 out/）：

    python tools/structure_dump.py --corpus hanabi-4frames \
        --image out/tmp/e2e/v6c/class5-pages/page01.png \
        --pageset out/tmp/e2e/v6c/pageset.json --tab-geometry out/tmp/e2e/v6c/tab-geometry.json \
        --out "$env:TEMP/aiaomr-scratch/structure/structure-hanabi-4frames.json"
"""

from __future__ import annotations

import argparse
import hashlib
import json
import sys
from pathlib import Path

from PIL import Image

from aiaomr.kernel.contracts import PageSet
from aiaomr.score.structure.dump import structure_payload, write_structure_dump
from aiaomr.score.structure.pages import extract_page_graphs


def _sha256(path: str | None) -> str | None:
    if not path:
        return None
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def _load_pageset(path: str, page_index: int) -> PageSet:
    body = json.loads(Path(path).read_text(encoding="utf-8"))
    pageset = PageSet.model_validate({
        "pages": body["pages"],
        "class": body.get("class_", body.get("class")),
        "degGlobal": body["degGlobal"],
    })
    if not 0 <= page_index < len(pageset.pages):
        raise SystemExit(f"--page {page_index} 超出 pageset 页数 {len(pageset.pages)}")
    return PageSet(pages=[pageset.pages[page_index]], class_=pageset.class_,
                   degGlobal=pageset.degGlobal)


def _load_tab(path: str | None):
    """tab-geometry.json → 两遍原始载荷（pass1/pass2；块少的一遍由另一遍补齐）。"""
    if not path:
        return None
    payload = json.loads(Path(path).read_text(encoding="utf-8"))
    return [payload.get("tab1"), payload.get("tab2")]


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="结构层候选/关系图 dump（dev-only）")
    parser.add_argument("--corpus", required=True, help="产物名（如 hanabi-4frames）")
    parser.add_argument("--image", required=True, help="要提取的页图（class-5 拼页/原页）")
    parser.add_argument("--pageset", required=True, help="locate 产物 pageset.json")
    parser.add_argument("--page", type=int, default=0, help="pageset 里的页下标（默认 0）")
    parser.add_argument("--tab-geometry", help="可选：tab-geometry.json（复用 TAB 块）")
    parser.add_argument("--out", required=True, help="输出 JSON 路径")
    args = parser.parse_args(argv)

    pageset = _load_pageset(args.pageset, args.page)
    image = Image.open(args.image)
    graphs = extract_page_graphs(pageset, [image], tab=_load_tab(args.tab_geometry))
    payload = structure_payload(graphs, corpus=args.corpus, inputs={
        "image": args.image, "imageSha256": _sha256(args.image),
        "pageset": args.pageset, "pagesetSha256": _sha256(args.pageset),
        "tabGeometry": args.tab_geometry, "tabGeometrySha256": _sha256(args.tab_geometry),
        "page": args.page,
    })
    target = write_structure_dump(args.out, payload)
    summary = {"corpus": args.corpus, "out": str(target), **payload["stats"]}
    print(json.dumps(summary, ensure_ascii=False))
    return 0


if __name__ == "__main__":
    sys.exit(main())
