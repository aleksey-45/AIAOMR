"""结构 dump 的 JSON 契约：nodes/edges 数组，与 P0 关系指标 harness 对齐。"""

from __future__ import annotations

import json
from pathlib import Path

from .graph import SymbolGraph, graphs_counts

#: dump 产物版本：nodes/edges 契约或截断口径变了就 +1。
DUMP_VERSION = 1


def structure_payload(
    graphs: list[SymbolGraph], *, corpus: str, inputs: dict | None = None
) -> dict:
    """页级图 → `structure-{corpus}.json` 载荷（含统计与不可得数据清单）。"""
    return {
        "version": DUMP_VERSION,
        "corpus": corpus,
        "inputs": dict(inputs or {}),
        "systems": [graph.to_metrics_json() for graph in graphs],
        "stats": graphs_counts(graphs),
        "unavailable": sorted({item for graph in graphs for item in graph.unavailable}),
    }


def write_structure_dump(path: str | Path, payload: dict) -> Path:
    """原子写 UTF-8 JSON（临时文件 + 改名；中文不转义）。"""
    target = Path(path)
    target.parent.mkdir(parents=True, exist_ok=True)
    temporary = target.with_name(target.name + ".tmp")
    temporary.write_text(
        json.dumps(payload, ensure_ascii=False, indent=1) + "\n", encoding="utf-8")
    temporary.replace(target)
    return target
