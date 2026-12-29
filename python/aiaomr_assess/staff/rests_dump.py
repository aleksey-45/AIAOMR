"""rests.json 读取与规范化（从 rests.py 拆出）。"""
from __future__ import annotations

import json
from dataclasses import dataclass, field
from pathlib import Path
from typing import Any

from ..measure.measure_common import load_threshold_toml

STATUS_RECORD = "record"


STATUS_PENDING = "pending"


STATUS_PASS = "pass"


STATUS_FAIL = "fail"


STATUS_NA = "N/A"   # 0/0 无样本：不写 1.0、不计 pass/fail


REST_ABLATION = "unavailable (template matcher is no-op)"


BASE_TICKS: dict[str, int] = {
    "whole": 1920,
    "half": 960,
    "quarter": 480,
    "8th": 240,
    "16th": 120,
    "32nd": 60,
    "64th": 30,
}


TICK_TO_KIND: dict[int, str] = {ticks: kind for kind, ticks in BASE_TICKS.items()}

# GP duration enum（alphaTab truth 的 raw duration / PyGuitarPro Duration.value）-> 基类型；
# 附点/连音不改变 glyph 基类型，nominal duration 才是 rest kind 的稳定来源。
DURATION_TO_KIND: dict[int, str] = {
    1: "whole", 2: "half", 4: "quarter", 8: "8th",
    16: "16th", 32: "32nd", 64: "64th",
}


TAB_PAD_DEG = 0.55


DEFAULT_REST_THRESHOLDS: dict[str, Any] = {
    "rest_glyph_f1": 0.95,
    "rest_cell_exact": 0.90,
    "rest_fabrication": 0,
    "whole_half_confusion": 0,
    "rest_tab_clear": 0,
    "rest_coverage": 1.0,
    "rest_abstain_rate": 0.05,
}


_KIND_ALIASES: dict[str, str] = {
    "whole": "whole", "semibreve": "whole", "wholerest": "whole",
    "half": "half", "minim": "half", "2nd": "half", "halfnote": "half",
    "quarter": "quarter", "crotchet": "quarter", "4th": "quarter",
    "8th": "8th", "eighth": "8th", "quaver": "8th", "eighthrest": "8th",
    "16th": "16th", "sixteenth": "16th", "semiquaver": "16th",
    "32nd": "32nd", "thirtysecond": "32nd", "demisemiquaver": "32nd",
    "64th": "64th", "sixtyfourth": "64th", "hemidemisemiquaver": "64th",
}


_LIMITATIONS = [
    "rest 指标按 expected.gated 进硬门：P 与显式 gated V 单元（hanabi）参与 pass/fail；无 truth 单元不评。",
    ("expected rest kind 优先用 truth nominal duration（1/2/4/8/16/32/64 -> whole..64th；"
     "tuplet/grace/附点不改变基类型）；旧 expected 无 duration 时回退 duration_ticks 反推"
     "（附点 720 tick 计 quarter、1440 tick 计 half）。duration_ticks 仍用于 full-bar/拍位。"),
    "multi_rest_count>1 的格不产生 expected rest（多小节休止条由 skeleton/M4 负责）。",
    ("deterministic 指标在 measure.json 之外，两跑都有可解析 rests.json 时一并比 rests hash；"
     "缺文件/不可解析时只比 measure.json，并在 deterministic detail 标明 rests 未双跑可比。"),
    ("rest_glyph_f1 的 actual 用 C++ 已分类休止；判不准的候选只进 evidence，不按 kind 计分。"),
    ("rest_tab_clear 列中心检查依赖 crop 宽+deg：宽度优先取 skeleton 裁片 PNG 宽，"
     "否则取 measure box 宽；缺宽度时只查 TAB evidence，列检查记 unverified（不算通过）。"),
    f"rest_ablation={REST_ABLATION}：模板匹配未实现，未跑 A0/A1 双版本。",
]


class RestDumpError(RuntimeError):
    """rests.json 缺失/不可解析（数据错误；由调用方决定是否降级为 pending）。"""


@dataclass
class RestDump:
    dump_dir: Path
    raw: dict[str, Any]
    cells: list[dict[str, Any]] = field(default_factory=list)
    summary: dict[str, Any] = field(default_factory=dict)
    schema_version: Any = None
    pending: list[str] = field(default_factory=list)


def base_kind_from_ticks(duration_ticks: Any) -> str | None:
    """休止时值 tick -> 基类型；附点/其它时值取不超过它的最大基类型。"""
    try:
        ticks = int(duration_ticks)
    except (TypeError, ValueError):
        return None
    if ticks <= 0:
        return None
    if ticks in TICK_TO_KIND:
        return TICK_TO_KIND[ticks]
    best: str | None = None
    for kind, base in sorted(BASE_TICKS.items(), key=lambda item: item[1]):
        if base <= ticks:
            best = kind
    return best


def nominal_kind_from_duration(duration: Any) -> str | None:
    """GP nominal duration enum -> 基类型；缺失/非法返回 None（调用方回退 ticks）。"""
    try:
        value = int(duration)
    except (TypeError, ValueError):
        return None
    return DURATION_TO_KIND.get(value)


def normalize_actual_kind(raw: Any) -> str | None:
    """C++ kind 名 -> 基类型；无法识别返回 None（由调用方记 unknown/evidence）。"""
    if not isinstance(raw, str):
        return None
    text = raw.strip().lower()
    if not text:
        return None
    text = text.removeprefix("rest_")
    for suffix in ("_dotted", "_dot", "dotted", "_with_dot", " dot", "."):
        text = text.removesuffix(suffix)
    key = text.replace(" ", "").replace("-", "").replace("_", "")
    return _KIND_ALIASES.get(key)


def _box(value: Any) -> list[int] | None:
    if not isinstance(value, (list, tuple)) or len(value) != 4:
        return None
    try:
        x0, y0, x1, y1 = (int(item) for item in value)
    except (TypeError, ValueError):
        return None
    if x1 < x0 or y1 < y0:
        return None
    return [x0, y0, x1, y1]


def _normalize_abstain(value: Any) -> str | None:
    if value is None:
        return None
    if isinstance(value, str):
        return value
    if isinstance(value, dict):
        return str(value.get("reason") or "abstain")
    return str(value)


def _read_json(path: Path) -> Any:
    try:
        return json.loads(path.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError) as exc:
        raise RestDumpError(f"{path.name} 读取失败: {path}: {exc}") from exc


def _normalize_actual_rest(raw: Any) -> dict[str, Any] | None:
    if not isinstance(raw, dict):
        return None
    kind = normalize_actual_kind(raw.get("kind"))
    box = _box(raw.get("box"))
    return {
        "kind": kind,
        "raw_kind": raw.get("kind"),
        "box": box,
        "x_ratio": raw.get("x_ratio"),
        "line_index": raw.get("line_index"),
        "anchor_line": raw.get("anchor_line"),
        "full_bar": bool(raw.get("full_bar")),
        "hook_boxes": [hook for hook in (raw.get("hook_boxes") or [])
                       if _box(hook) is not None],
        "confidence": raw.get("confidence"),
    }


def _normalize_actual_cell(raw: dict[str, Any], position: int) -> dict[str, Any]:
    index = raw.get("index")
    if index is None:
        index = position + 1
    rests: list[dict[str, Any]] = []
    for item in raw.get("rests") or []:
        normalized = _normalize_actual_rest(item)
        if normalized is not None:
            rests.append(normalized)
    return {
        "index": int(index),
        "rests": rests,
        "evidence": [item for item in (raw.get("evidence") or [])
                     if isinstance(item, dict)],
        "abstain": _normalize_abstain(raw.get("abstain")),
        "warnings": [item for item in (raw.get("warnings") or [])
                     if isinstance(item, dict)],
        "raw": raw,
    }


def load_rest_dump(dump_dir: Path) -> RestDump | None:
    """读 `<dump>/measure/rests.json`；不存在返回 None（C++ 未接线时降级 pending）。"""
    path = Path(dump_dir) / "rests.json"
    if not path.is_file():
        return None
    raw = _read_json(path)
    if isinstance(raw, list):
        raw = {"rests": raw}
    if not isinstance(raw, dict):
        raise RestDumpError(f"rests.json 顶层必须是 object/list: {path}")
    if raw.get("layer") not in (None, "measure"):
        raise RestDumpError(f"rests.json layer={raw.get('layer')!r} 不是 measure: {path}")
    raw_cells = raw.get("rests")
    if not isinstance(raw_cells, list):
        raw_cells = raw.get("measures")
    cells: list[dict[str, Any]] = []
    for position, item in enumerate(raw_cells or []):
        if isinstance(item, dict):
            cells.append(_normalize_actual_cell(item, position))
    if cells and min(cell["index"] for cell in cells) == 0:
        for cell in cells:
            cell["index"] += 1
    cells.sort(key=lambda cell: cell["index"])
    pending: list[str] = []
    schema_version = raw.get("schema_version")
    if schema_version is None:
        pending.append("rests.json 缺 schema_version（按当前契约解析，字段缺失容忍）")
    summary = raw.get("summary")
    return RestDump(
        dump_dir=Path(dump_dir),
        raw=raw,
        cells=cells,
        summary=summary if isinstance(summary, dict) else {},
        schema_version=schema_version,
        pending=pending,
    )


def load_rest_annotations(dump_dir: Path) -> dict[str, Any] | None:
    """读 `<dump>/measure/annotations.rests.json`；不存在返回 None。"""
    path = Path(dump_dir) / "annotations.rests.json"
    if not path.is_file():
        return None
    raw = _read_json(path)
    if not isinstance(raw, dict):
        raise RestDumpError(f"annotations.rests.json 顶层必须是 object: {path}")
    return raw


def annotation_variants(annotations: dict[str, Any] | None,
                        expected_indexes: set[int]) -> dict[str, Any]:
    """从 annotations.rests.json 取 variant：顶层 variant + 逐格 variant 列表。"""
    if not isinstance(annotations, dict):
        return {"variant": None, "cell_variants": {}}
    variant = annotations.get("variant")
    top = str(variant) if variant is not None else None
    cell_variants: dict[int, list[str]] = {}
    for item in annotations.get("items") or []:
        if not isinstance(item, dict) or item.get("kind") != "rest":
            continue
        try:
            cell = int(item.get("measure"))
        except (TypeError, ValueError):
            continue
        if cell not in expected_indexes:
            continue
        item_variant = item.get("variant")
        if item_variant is None:
            continue
        text = str(item_variant)
        values = cell_variants.setdefault(cell, [])
        if text not in values:
            values.append(text)
    return {
        "variant": top,
        "cell_variants": {cell: sorted(values) for cell, values in sorted(cell_variants.items())},
    }


def load_rest_thresholds(root: Path | None = None) -> dict[str, Any]:
    """读 assessment/thresholds.toml [measure] 中的 rest_* 键；缺失/坏文件/缺键直接报错。"""
    base = Path(root) if root else Path(__file__).resolve().parents[3] / "assessment"
    return load_threshold_toml(base / "thresholds.toml", DEFAULT_REST_THRESHOLDS, "measure")
