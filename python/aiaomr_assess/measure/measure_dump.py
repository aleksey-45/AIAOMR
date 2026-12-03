"""measure.json 读取与规范化（从 measure.py 拆出）。"""
from __future__ import annotations

import hashlib
import json
from pathlib import Path
from typing import Any

from .measure_common import (
    DEFAULT_THRESHOLDS,
    SCHEMA_LEGACY,
    SCHEMA_TAB,
    MeasureDump,
    MeasureDumpError,
)


def _read_json(path: Path) -> Any:
    try:
        return json.loads(path.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError) as exc:
        raise MeasureDumpError(f"measure dump 读取失败: {path}: {exc}") from exc


def _as_list(value: Any) -> list[Any]:
    return value if isinstance(value, list) else []


def _as_dict(value: Any) -> dict[str, Any]:
    return value if isinstance(value, dict) else {}


def load_measure_thresholds(root: Path | None = None) -> dict[str, Any]:
    """读 assessment/thresholds.toml [measure]；缺省回退 DEFAULT_THRESHOLDS。"""
    base = Path(root) if root else Path(__file__).resolve().parents[3] / "assessment"
    path = base / "thresholds.toml"
    thresholds = dict(DEFAULT_THRESHOLDS)
    try:
        import tomli  # Python 3.10 无 tomllib
    except ImportError:  # pragma: no cover - venv 已装 tomli
        return thresholds
    try:
        data = tomli.loads(path.read_text(encoding="utf-8"))
    except (OSError, ValueError):
        return thresholds
    section = data.get("measure") if isinstance(data, dict) else None
    if isinstance(section, dict):
        for key, value in section.items():
            if key in thresholds:
                thresholds[key] = value
    return thresholds


def _normalize_abstain(value: Any) -> str | None:
    if value is None:
        return None
    if isinstance(value, str):
        return value
    if isinstance(value, dict):
        return str(value.get("reason") or "abstain")
    return str(value)


def _normalize_slide(value: Any) -> str | None:
    """dump 的 slide_in/slide_out：可选字符串（GP5 SlideType 名）；非法/空值当未检测。"""
    return value if isinstance(value, str) and value else None


def _normalize_tab_note(raw: Any) -> dict[str, Any] | None:
    if isinstance(raw, dict):
        try:
            string = int(raw.get("string", 0) or 0)
            fret = int(raw.get("fret", 0) or 0)
        except (TypeError, ValueError):
            return None
        return {
            "string": string,
            "fret": fret,
            "tied": bool(raw.get("tied")),
            "mute": bool(raw.get("mute")),
            "slide_in": _normalize_slide(raw.get("slide_in")),
            "slide_out": _normalize_slide(raw.get("slide_out")),
        }
    if isinstance(raw, (list, tuple)) and len(raw) >= 2:
        try:
            return {"string": int(raw[0]), "fret": int(raw[1]),
                    "tied": False, "mute": False,
                    "slide_in": None, "slide_out": None}
        except (TypeError, ValueError):
            return None
    return None


def _normalize_columns(raw_columns: Any) -> list[dict[str, Any]]:
    columns: list[dict[str, Any]] = []
    for raw in _as_list(raw_columns):
        if not isinstance(raw, dict):
            continue
        notes = []
        for raw_note in _as_list(raw.get("notes")):
            note = _normalize_tab_note(raw_note)
            if note is not None:
                notes.append(note)
        notes.sort(key=lambda note: (note["string"], note["fret"]))
        try:
            x_ratio = float(raw.get("x_ratio", 0.0) or 0.0)
        except (TypeError, ValueError):
            x_ratio = 0.0
        columns.append({
            "x_ratio": x_ratio,
            "notes": notes,
            "confidence": float(raw.get("confidence", 0.0) or 0.0),
        })
    columns.sort(key=lambda column: (column["x_ratio"], tuple(
        (note["string"], note["fret"]) for note in column["notes"])))
    return columns


def _normalize_measure(raw: dict[str, Any], position: int) -> dict[str, Any]:
    index = raw.get("index")
    if index is None:
        index = position + 1
    return {
        "index": int(index),
        "abstain": _normalize_abstain(raw.get("abstain")),
        "columns": _normalize_columns(raw.get("columns")),
        "evidence": [item for item in _as_list(raw.get("evidence")) if isinstance(item, dict)],
        "warnings": [item for item in _as_list(raw.get("warnings")) if isinstance(item, dict)],
        "raw": raw,
    }


def load_measure_dump(dump_dir: Path) -> MeasureDump | None:
    """读 <dump>/measure/measure.json；不存在返回 None。兼容 TAB-only 与旧 rhythm schema。"""
    path = Path(dump_dir) / "measure.json"
    if not path.is_file():
        return None
    raw = _read_json(path)
    if isinstance(raw, list):
        raw = {"measures": raw}
    if not isinstance(raw, dict):
        raise MeasureDumpError(f"measure.json 顶层必须是 object/list: {path}")
    if raw.get("layer") not in (None, "measure"):
        raise MeasureDumpError(f"measure.json layer={raw.get('layer')!r} 不是 measure: {path}")
    raw_measures = _as_list(raw.get("measures"))
    measures: list[dict[str, Any]] = []
    for position, item in enumerate(raw_measures):
        if isinstance(item, dict):
            measures.append(_normalize_measure(item, position))
    if measures and min(measure["index"] for measure in measures) == 0:
        for measure in measures:
            measure["index"] += 1
    measures.sort(key=lambda measure: measure["index"])

    has_columns = any("columns" in measure["raw"] for measure in measures)
    has_beats = any("beats" in measure["raw"] for measure in measures)
    has_abstain = any("abstain" in measure["raw"] for measure in measures)
    if has_columns:
        schema = SCHEMA_TAB
    elif has_beats:
        schema = SCHEMA_LEGACY
    else:
        schema = "unknown"
    wired = {
        "tab": schema == SCHEMA_TAB,
        "fields": has_columns or has_abstain,
        "columns": any(bool(measure["columns"]) for measure in measures),
    }
    pending: list[str] = []
    if schema == SCHEMA_LEGACY:
        pending.append(
            "measure.json 仍是旧 rhythm schema（含 beats、无 columns）：TAB 指标 pending，"
            "等 task-20 TAB-only 落地后复跑")
    elif schema == "unknown":
        pending.append("measure.json 既无 columns 也无 beats：契约未接线，TAB 指标 pending")
    return MeasureDump(dump_dir=Path(dump_dir), raw=raw, measures=measures,
                       summary=_as_dict(raw.get("summary")), schema=schema,
                       wired=wired, pending=pending)


def canonical_digest(dump_dir: Path) -> dict[str, Any]:
    """稳定 hash：measure.json 规范化 JSON（单格 overlay 已废弃，不参与 hash）。"""
    dump_dir = Path(dump_dir)
    path = dump_dir / "measure.json"
    if not path.is_file():
        raise MeasureDumpError(f"measure.json 不存在: {path}")
    raw = _read_json(path)
    canonical = json.dumps(raw, sort_keys=True, separators=(",", ":"), ensure_ascii=False)
    digest = hashlib.sha256(canonical.encode()).hexdigest()
    return {"measure_json_sha256": digest, "combined_sha256": digest}
