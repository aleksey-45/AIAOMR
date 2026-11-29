"""measure 层 assessment（M3-TAB：只评 TAB 读谱，不含节奏）。

dump 契约（是并行 C++ task-20 的目标 schema，见 include/aiaomr/measure/api.hpp）：

    <dump>/measure/measure.json = {
        schema_version, layer="measure",
        summary: {cells, columns, notes, abstained},
        measures: [{
            index,
            columns: [{x_ratio, notes: [{string, fret, tied, mute,
                                         slide_in?, slide_out?}], confidence}],
            evidence: [{kind, box, label, confidence, points?}],
            abstain: null | {reason},
            warnings: [...]
        }]
    }
    x_ratio = 列中心相对裁片宽度（0..1）；string 1 = 最低音弦（GP5）。
    slide_in/slide_out 为可选字符串（GP5 SlideType 名，如 intoFromBelow/outDownwards）；
    检测端未判定时省略字段。expected/measure.json 的 note 用可选 slides 列表表达同一语义。

方向变更：节奏不做（bar/onset/时值待重新设计），本模块只评 TAB：
- `tab_note_f1`：expected=truth 每显示格新弹响（tie_in=false）的 (cell,string,fret) 多重集；
  actual=检测的 tied=false 块；多重集 P/R/F1。
- `tab_tie_notes`（记录）：actual tied 块 vs truth tie_in 数量。
- `tab_slide_notes`（门）：滑音 (cell,string,fret,slide) 多重集；actual 取 dump note 的
  slide_in/slide_out，expected 取 expected note 的 slides 列表。expected>0 的单元要求完全
  匹配（P=R=1）；expected=0 的单元要求 0 误报。仅 expected.gated 单元生效。
- `tab_column_order_ok`（记录）：每格 expected 按 tick 分组的和弦（弦号序列）vs actual 按
  x_ratio 升序的列（组内弦号排序），完全相同的格数 / 总格数。
- `fabrication`（门=0）：actual 非 tied 音不在 expected 新弹响集合内的数量。
- `measure_coverage`（门=1.0）：非 abstain 显示格 / expected cells（空列/休止/多小节格也算 covered）。
- `abstain_rate`（记录）、`crop_ok`/`deterministic`/`fatal_free`（门）。

loader 容忍：若 measure.json 还是旧 rhythm schema（beats 字段）或字段缺失 → TAB 指标标 pending
（不崩、不造假），crop/deterministic/fatal_free 仍按实际 dump 评估。
"""
from __future__ import annotations

import hashlib
import json
from collections import Counter
from dataclasses import dataclass, field
from pathlib import Path
from typing import Any

from . import measure_expected as measure_expected_loader
from . import rests as rests_mod
from . import skeleton as skeleton_mod

STATUS_PASS = "pass"
STATUS_FAIL = "fail"
STATUS_PENDING = "pending"
STATUS_RECORD = "record"   # 非门指标（gate=false）：只记录，不进 pass/fail 汇总
STATUS_ERROR = "error"

GATE_METRICS = (
    "tab_note_f1",
    "tab_slide_notes",
    "fabrication",
    "measure_coverage",
    "crop_ok",
    "deterministic",
    "fatal_free",
)
RECORD_METRICS = ("tab_tie_notes", "tab_column_order_ok", "abstain_rate", "columns", "notes",
                  "rest_glyph_f1", "rest_cell_exact", "rest_fabrication",
                  "whole_half_confusion", "rest_tab_clear", "rest_coverage",
                  "rest_abstain_rate", "rests")

# M3-TAB 默认门；assessment/thresholds.toml [measure] 覆盖。
DEFAULT_THRESHOLDS: dict[str, Any] = {
    "tab_note_f1": 0.95,
    "fabrication": 0,
    "measure_coverage": 1.0,
}
SCHEMA_TAB = "tab_columns"
SCHEMA_LEGACY = "legacy_beats"
# measure 残差审计（<dump>/measure/audit.json，C++ coverage audit；只读观测、不参与判定）。
AUDIT_SCHEMA_VERSION = 1
AUDIT_GUESSES = ("head", "rest", "tab_digit", "other")
# 疑似漏检候选基线：P 单元与 hanabi 应为 0；da_shi 当前 1 个 TAB clef 误报（dev-review 待标定）。
AUDIT_CANDIDATES_BASELINE = 0


class MeasureDumpError(RuntimeError):
    """measure dump 缺失/不可解析（工具或数据错误，退出码 2）。"""


class AuditDumpError(RuntimeError):
    """measure 残差审计 dump 不可解析（调用方按 record/pending 处理，不中断评估）。"""


@dataclass
class MeasureDump:
    dump_dir: Path
    raw: dict[str, Any]
    measures: list[dict[str, Any]] = field(default_factory=list)
    summary: dict[str, Any] = field(default_factory=dict)
    schema: str = "unknown"
    wired: dict[str, bool] = field(default_factory=dict)
    pending: list[str] = field(default_factory=list)

    def by_index(self) -> dict[int, dict[str, Any]]:
        return {int(measure["index"]): measure for measure in self.measures}


@dataclass
class AuditDump:
    dump_dir: Path
    schema_version: int
    cells: list[dict[str, Any]] = field(default_factory=list)
    summary: dict[str, Any] = field(default_factory=dict)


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
    base = Path(root) if root else Path(__file__).resolve().parents[2] / "assessment"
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


# ---------------------------------------------------------------------------
# 残差审计（疑似漏检候选；record-only，不参与 verdict）
# ---------------------------------------------------------------------------


def _normalize_audit_candidate(raw: Any) -> dict[str, Any] | None:
    if not isinstance(raw, dict):
        return None
    guess = raw.get("guess")
    guess = guess if isinstance(guess, str) and guess else "other"
    try:
        area = int(raw.get("area", 0) or 0)
    except (TypeError, ValueError):
        area = 0
    try:
        ink_ratio = float(raw.get("ink_ratio", 0.0) or 0.0)
    except (TypeError, ValueError):
        ink_ratio = 0.0
    bbox: list[int] = []
    if isinstance(raw.get("bbox"), list):
        for value in raw["bbox"][:4]:
            try:
                bbox.append(int(value))
            except (TypeError, ValueError):
                bbox = []
                break
    return {"guess": guess, "area": area, "ink_ratio": ink_ratio, "bbox": bbox}


def load_audit_dump(dump_dir: Path) -> AuditDump | None:
    """读 <dump>/measure/audit.json；不存在返回 None，坏 JSON 抛 AuditDumpError（调用方转 record）。"""
    path = Path(dump_dir) / "audit.json"
    if not path.is_file():
        return None
    try:
        raw = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError) as exc:
        raise AuditDumpError(f"audit dump 读取失败: {path}: {exc}") from exc
    if not isinstance(raw, dict):
        raise AuditDumpError(f"audit.json 顶层必须是 object: {path}")
    try:
        schema_version = int(raw.get("schema_version", 0) or 0)
    except (TypeError, ValueError):
        schema_version = 0
    cells: list[dict[str, Any]] = []
    for item in _as_list(raw.get("cells")):
        if not isinstance(item, dict):
            continue
        try:
            index = int(item.get("index", 0) or 0)
        except (TypeError, ValueError):
            continue
        try:
            ratio = float(item.get("uncovered_ink_ratio", 0.0) or 0.0)
        except (TypeError, ValueError):
            ratio = 0.0
        candidates = [candidate for candidate in
                      (_normalize_audit_candidate(value)
                       for value in _as_list(item.get("candidates")))
                      if candidate is not None]
        warnings = [warning for warning in _as_list(item.get("warnings"))
                    if isinstance(warning, dict)]
        cells.append({"index": index, "uncovered_ink_ratio": ratio,
                      "candidates": candidates, "warnings": warnings})
    cells.sort(key=lambda cell: cell["index"])
    return AuditDump(dump_dir=Path(dump_dir), schema_version=schema_version,
                     cells=cells, summary=_as_dict(raw.get("summary")))


def audit_summary(audit: AuditDump | None, error: str = "") -> dict[str, Any]:
    """audit 观测摘要（evaluate 指标与 dev-only smoke 共用）；缺失/坏文件给 present=False。"""
    if audit is None:
        return {"present": False, "error": error, "schema_version": None, "cells": 0,
                "cells_with_candidates": 0, "candidates": 0,
                "candidates_removed": False,
                "by_guess": {guess: 0 for guess in AUDIT_GUESSES},
                "uncovered_ratio_max": 0.0, "warnings": 0}
    by_guess = {guess: 0 for guess in AUDIT_GUESSES}
    candidates_total = 0
    cells_with_candidates = 0
    warnings_total = 0
    ratio_max = 0.0
    for cell in audit.cells:
        if cell["candidates"]:
            cells_with_candidates += 1
        candidates_total += len(cell["candidates"])
        warnings_total += len(cell["warnings"])
        ratio_max = max(ratio_max, float(cell["uncovered_ink_ratio"]))
        for candidate in cell["candidates"]:
            guess = candidate["guess"]
            by_guess[guess] = by_guess.get(guess, 0) + 1
    summary = audit.summary or {}
    return {"present": True, "error": error, "schema_version": audit.schema_version,
            "cells": len(audit.cells), "cells_with_candidates": cells_with_candidates,
            "candidates": candidates_total,
            "candidates_removed": bool(summary.get("candidates_removed", False)),
            "by_guess": by_guess,
            "uncovered_ratio_max": round(ratio_max, 6), "warnings": warnings_total}


def _audit_metrics(audit: AuditDump | None,
                   error: str = "") -> tuple[dict[str, dict[str, Any]], dict[str, Any]]:
    """residual audit 的 record-only 指标（不设门、不进 fail/pending 汇总）。"""
    info = audit_summary(audit, error)
    if not info["present"]:
        reason = ("audit.json 不可解析：" + error) if error else "audit.json 缺失（未 dump）"
        detail = (f"{reason}；audit 是疑似漏检提示，record-only，当前 pending；"
                  "阈值标定后再开门（P/hanabi 基线候选 0）")
        metrics: dict[str, dict[str, Any]] = {}
        for name in ("audit_candidates", "audit_cells_with_candidates",
                     "audit_uncovered_ratio_max", "audit_candidates_by_guess",
                     "audit_warnings"):
            metrics[name] = _metric(STATUS_RECORD, gate=False,
                                    observed=STATUS_PENDING, detail=detail)
        metrics["audit_candidates"].update({"actual": None,
                                            "expected": AUDIT_CANDIDATES_BASELINE})
        return metrics, info
    candidates = int(info["candidates"])
    by_guess = info["by_guess"]
    observed = STATUS_PASS if candidates <= AUDIT_CANDIDATES_BASELINE else STATUS_FAIL
    by_guess_text = ", ".join(f"{guess}={by_guess.get(guess, 0)}"
                              for guess in AUDIT_GUESSES)
    detail = (f"疑似漏检候选={candidates}（cells_with_candidates="
              f"{info['cells_with_candidates']}；by_guess[{by_guess_text}]；"
              f"uncovered_ratio_max={info['uncovered_ratio_max']:.4f}；"
              f"warnings={info['warnings']}）；record-only，阈值标定后再开门；"
              "基线 P/hanabi 候选=0，da_shi 有已知候选（历史 TAB clef 误报，dev-review 待标定，不 fail）")
    metrics = {
        "audit_candidates": {
            **_metric(STATUS_RECORD, gate=False, observed=observed,
                      actual=candidates, expected=AUDIT_CANDIDATES_BASELINE,
                      detail=detail),
            "cells_with_candidates": int(info["cells_with_candidates"]),
            "by_guess": dict(by_guess),
            "uncovered_ratio_max": info["uncovered_ratio_max"],
            "warnings": int(info["warnings"]),
        },
        "audit_cells_with_candidates": _metric(
            STATUS_RECORD, gate=False, observed=observed,
            actual=int(info["cells_with_candidates"]),
            detail=(f"有候选的格={info['cells_with_candidates']}/{info['cells']}"
                    "（记录项，疑似漏检提示）")),
        "audit_uncovered_ratio_max": _metric(
            STATUS_RECORD, gate=False, observed=observed,
            actual=info["uncovered_ratio_max"], value=info["uncovered_ratio_max"],
            detail=(f"残差墨迹/有效字形墨迹占比最大={info['uncovered_ratio_max']:.4f}"
                    "（只看最大格，记录项）")),
        "audit_candidates_by_guess": {
            **_metric(STATUS_RECORD, gate=False, observed=observed,
                      actual=candidates,
                      detail=(f"按 guess 分类：{by_guess_text}（head/rest/tab_digit/other，"
                              "记录项）")),
            **{guess: int(by_guess.get(guess, 0)) for guess in AUDIT_GUESSES},
        },
        "audit_warnings": _metric(
            STATUS_RECORD, gate=False, actual=int(info["warnings"]),
            detail=(f"audit warnings={info['warnings']}"
                    "（含 multi-rest skip 等，记录项）")),
    }
    return metrics, info


def _metric(status: str, *, gate: bool, actual: Any = None, expected: Any = None,
            detail: str = "", value: Any = None,
            observed: str | None = None) -> dict[str, Any]:
    payload: dict[str, Any] = {"status": status, "gate": gate, "detail": detail}
    if observed is not None:
        payload["observed"] = observed
    if actual is not None or expected is not None:
        payload["actual"] = actual
        payload["expected"] = expected
    if value is not None:
        payload["value"] = value
    return payload


def _prf_multiset(expected: Counter, actual: Counter) -> tuple[float, int, int, int]:
    """多重集 P/R/F1：tp=sum(min(count))。"""
    tp = sum(min(count, actual[key]) for key, count in expected.items())
    fn = sum(expected.values()) - tp
    fp = sum(actual.values()) - tp
    precision = tp / (tp + fp) if (tp + fp) else 1.0
    recall = tp / (tp + fn) if (tp + fn) else 1.0
    denominator = precision + recall
    f1 = (2 * precision * recall / denominator) if denominator else 0.0
    return f1, tp, fp, fn


def _slide_entries(counter: Counter, limit: int = 4) -> str:
    """滑音多重集差量的人类可读摘要：cell{index}/s{string}:{fret}:{slide}×count。"""
    items = sorted(counter.items())
    parts = [f"cell{key[0]}/s{key[1]}:{key[2]}:{key[3]}×{count}"
             for key, count in items[:limit]]
    if len(items) > limit:
        parts.append("…")
    return "[" + ", ".join(parts) + "]"


# ---------------------------------------------------------------------------
# expected 派生（expected/measure.json 保持 truth 语义 beats；这里派生 TAB 期望）
# ---------------------------------------------------------------------------


def expected_tab_cells(expected: dict[str, Any]) -> dict[int, dict[str, Any]]:
    """从 expected/measure.json 派生每格 TAB 期望：新弹响多重集 / tie 音 / 滑音 / 列（弦号）序列。"""
    cells: dict[int, dict[str, Any]] = {}
    for cell in measure_expected_loader.expected_cells(expected):
        index = int(cell.get("index", 0))
        multi_rest = int(cell.get("multi_rest_count", 1)) > 1
        new_notes: list[tuple[int, int]] = []
        tie_notes: list[tuple[int, int]] = []
        slides: list[tuple[int, int, str]] = []
        column_sequence: list[tuple[int, ...]] = []
        if not multi_rest:
            ticks: dict[int, list[dict[str, Any]]] = {}
            for beat in cell.get("beats") or []:
                tick = int(beat.get("tick", 0))
                ticks.setdefault(tick, []).extend(beat.get("notes") or [])
            for tick in sorted(ticks):
                notes = [note for note in ticks[tick]
                         if int(note.get("string", 0)) > 0]
                if not notes:
                    continue  # 休止 beat 在 TAB 上没有列
                strings = tuple(sorted(int(note.get("string", 0)) for note in notes))
                column_sequence.append(strings)
                for note in notes:
                    pair = (int(note.get("string", 0)), int(note.get("fret", 0)))
                    if bool(note.get("tie_in")):
                        tie_notes.append(pair)
                    else:
                        new_notes.append(pair)
                    for slide in _as_list(note.get("slides")):
                        if isinstance(slide, str) and slide:
                            slides.append((pair[0], pair[1], slide))
        cells[index] = {
            "printed": int(cell.get("printed", 0) or 0),
            "multi_rest_count": int(cell.get("multi_rest_count", 1)),
            "new_notes": new_notes,
            "tie_notes": tie_notes,
            "slides": slides,
            "column_sequence": tuple(column_sequence),
            "empty": multi_rest or not column_sequence,
        }
    return cells


# ---------------------------------------------------------------------------
# 实际 dump 派生
# ---------------------------------------------------------------------------


def actual_tab_cells(dump: MeasureDump) -> dict[int, dict[str, Any]]:
    cells: dict[int, dict[str, Any]] = {}
    for measure in dump.measures:
        index = int(measure["index"])
        if measure["abstain"]:
            cells[index] = {"abstain": measure["abstain"], "new_notes": [],
                            "tie_notes": [], "slides": [], "column_sequence": (),
                            "columns": 0}
            continue
        new_notes: list[tuple[int, int]] = []
        tie_notes: list[tuple[int, int]] = []
        slides: list[tuple[int, int, str]] = []
        column_sequence: list[tuple[int, ...]] = []
        for column in measure["columns"]:
            strings = tuple(sorted(note["string"] for note in column["notes"]))
            column_sequence.append(strings)
            for note in column["notes"]:
                pair = (int(note["string"]), int(note["fret"]))
                if note["tied"]:
                    tie_notes.append(pair)
                else:
                    new_notes.append(pair)
                for side in ("slide_in", "slide_out"):
                    slide = note.get(side)
                    if slide:
                        slides.append((pair[0], pair[1], slide))
        cells[index] = {
            "abstain": None,
            "new_notes": new_notes,
            "tie_notes": tie_notes,
            "slides": slides,
            "column_sequence": tuple(column_sequence),
            "columns": len(measure["columns"]),
        }
    return cells


# ---------------------------------------------------------------------------
# 保留的通用检查
# ---------------------------------------------------------------------------


def _check_crops(skeleton_dump: skeleton_mod.SkeletonDump | None,
                 expected: dict[str, Any]) -> dict[str, Any]:
    cells = measure_expected_loader.expected_cells(expected)
    if skeleton_dump is None:
        return _metric(STATUS_FAIL, gate=True,
                       detail="skeleton dump 缺失，无法校验 measure 输入裁片")
    problems: list[str] = []
    measures = sorted(skeleton_dump.measures, key=lambda item: int(item.get("index", 0)))
    if len(measures) < len(cells):
        problems.append(f"skeleton measures={len(measures)} < expected cells={len(cells)}")
    crop_count = 0
    for measure in measures:
        index = int(measure.get("index", 0))
        crop = skeleton_dump.dump_dir / f"measure_{index}.crop.png"
        if not crop.is_file():
            problems.append(f"measure {index}: 缺裁片 {crop.name}")
            continue
        size = skeleton_mod._png_size(crop)
        if size is None or size[0] <= 0 or size[1] <= 0:
            problems.append(f"measure {index}: 裁片非空图校验失败")
            continue
        box = measure.get("box")
        if not isinstance(box, (list, tuple)) or len(box) != 4:
            problems.append(f"measure {index}: box 非法 {box!r}")
            continue
        try:
            x0, y0, x1, y1 = (int(value) for value in box)
        except (TypeError, ValueError):
            problems.append(f"measure {index}: box 非整数 {box!r}")
            continue
        if x1 <= x0 or y1 <= y0:
            problems.append(f"measure {index}: box 为空 {box!r}")
        crop_count += 1
    status = STATUS_PASS if not problems else STATUS_FAIL
    detail = (f"skeleton 裁片 {crop_count}/{len(measures)} 非空/框合法，"
              f"覆盖 expected cells {len(cells)}"
              if not problems else "; ".join(problems[:6]))
    return _metric(status, gate=True, actual=crop_count, expected=len(measures), detail=detail)


def _deterministic(dump: MeasureDump, second_dump_dir: Path | None,
                   enabled: bool) -> dict[str, Any]:
    first = canonical_digest(dump.dump_dir)
    if not enabled:
        return _metric(STATUS_PENDING, gate=True, value=first,
                       detail="--no-deterministic：跳过第二跑 hash 对比")
    if second_dump_dir is None:
        return _metric(STATUS_PENDING, gate=True, value=first,
                       detail="没有第二跑 measure dump")
    second = canonical_digest(second_dump_dir)
    if first["combined_sha256"] == second["combined_sha256"]:
        return _metric(STATUS_PASS, gate=True, value=first,
                       detail=f"两跑 hash 一致 combined={first['combined_sha256'][:16]}…")
    return _metric(STATUS_FAIL, gate=True, actual=second, expected=first,
                   detail=f"两跑 hash 不一致: run1={first['combined_sha256'][:16]}… "
                          f"run2={second['combined_sha256'][:16]}…")


def _fatal_free(dump: MeasureDump, exit_code: int,
                events: list[dict[str, Any]]) -> dict[str, Any]:
    problems: list[str] = []
    if exit_code != 0:
        problems.append(f"CLI exit={exit_code}")
    failed = [event for event in events if event.get("event") == "run.failed"]
    if failed:
        codes = [str((event.get("data") or {}).get("code")) for event in failed]
        problems.append(f"run.failed {codes}")
    if not dump.measures:
        problems.append("measure.json measures=0")
    status = STATUS_PASS if not problems else STATUS_FAIL
    return _metric(status, gate=True, actual=exit_code, expected=0,
                   detail="无 E_MEASURE_FAILED/崩溃" if status == STATUS_PASS
                   else "; ".join(problems))


# ---------------------------------------------------------------------------
# 评估
# ---------------------------------------------------------------------------


def evaluate_measure(expected: dict[str, Any], *,
                     dump: MeasureDump,
                     skeleton_dump: skeleton_mod.SkeletonDump | None,
                     second_dump_dir: Path | None,
                     deterministic_enabled: bool,
                     exit_code: int,
                     events: list[dict[str, Any]],
                     thresholds: dict[str, Any] | None = None,
                     rest_dump: rests_mod.RestDump | None = None,
                     rest_annotations: dict[str, Any] | None = None) -> dict[str, Any]:
    """计算 M3-TAB 指标与门（无节奏/时值）+ R5 休止指标（按 expected.gated）。

    rest_dump/rest_annotations 缺省时自动从 `<dump>/measure/rests.json` 与
    `annotations.rests.json` 读取；不存在则 rest 指标 pending，不影响 TAB 硬门。
    """
    thresholds = thresholds or load_measure_thresholds()
    record_only = measure_expected_loader.record_only(expected)
    unit_class = str(expected.get("class") or "")
    # V 视频帧有真实印刷滑音，但 GP truth 转写缺 slide 记录（slide_notes_total=0）；
    # 对 V 用“expected=0 → 0 误报”会把正确检测判失败，属 truth 缺口，故 slide 维度只记录。
    slides_record_only = unit_class == "V"
    expected_cells = expected_tab_cells(expected)
    actual_cells = actual_tab_cells(dump)
    expected_indexes = set(expected_cells)
    total_cells = len(expected_cells)
    # truth/page 冲突格：视频 TAB 与 GP truth 不一致时在 expected 里显式登记并排除出准确率；
    # coverage 仍按全部 expected cells 计算（这些格仍被读取/审核）。
    conflicts = (expected.get("truth_conflicts") or {}).get("cells") or []
    excluded = {int(cell) for cell in conflicts}
    metrics: dict[str, dict[str, Any]] = {}

    expected_new: Counter = Counter()
    expected_ties: Counter = Counter()
    expected_slides: Counter = Counter()
    for cell_index, cell in expected_cells.items():
        if cell_index in excluded:
            continue
        for pair in cell["new_notes"]:
            expected_new[(cell_index, pair[0], pair[1])] += 1
        for pair in cell["tie_notes"]:
            expected_ties[(cell_index, pair[0], pair[1])] += 1
        for string, fret, slide in cell["slides"]:
            expected_slides[(cell_index, string, fret, slide)] += 1
    actual_new: Counter = Counter()
    actual_ties: Counter = Counter()
    actual_slides: Counter = Counter()
    for cell_index, cell in actual_cells.items():
        if cell_index not in expected_indexes or cell_index in excluded:
            continue
        for pair in cell["new_notes"]:
            actual_new[(cell_index, pair[0], pair[1])] += 1
        for pair in cell["tie_notes"]:
            actual_ties[(cell_index, pair[0], pair[1])] += 1
        for string, fret, slide in cell["slides"]:
            actual_slides[(cell_index, string, fret, slide)] += 1

    # 冲突/总量计数（review 用）：所有 expected 范围内实际检测 vs 排除冲突后被评分的部分。
    conflict_meta = expected.get("truth_conflicts") or {}
    conflict_cells = sorted(excluded)
    conflict_printed = [int(expected_cells[cell].get("printed", 0) or 0)
                        for cell in conflict_cells if cell in expected_cells]
    total_notes = 0
    total_ties = 0
    total_columns = 0
    excluded_conflict_notes = 0
    excluded_conflict_ties = 0
    excluded_conflict_columns = 0
    scored_columns = 0
    conflict_details: list[dict[str, Any]] = []
    for cell_index in sorted(expected_indexes):
        cell = actual_cells.get(cell_index) or {}
        cell_notes = len(cell.get("new_notes") or [])
        cell_ties = len(cell.get("tie_notes") or [])
        cell_columns = int(cell.get("columns", 0) or 0)
        total_notes += cell_notes
        total_ties += cell_ties
        total_columns += cell_columns
        if cell_index in excluded:
            excluded_conflict_notes += cell_notes
            excluded_conflict_ties += cell_ties
            excluded_conflict_columns += cell_columns
        else:
            scored_columns += cell_columns
    for cell_index in conflict_cells:
        if cell_index not in expected_cells:
            continue
        expected_cell = expected_cells[cell_index]
        actual_cell = actual_cells.get(cell_index) or {}
        conflict_details.append({
            "cell": cell_index,
            "printed": int(expected_cell.get("printed", 0) or 0),
            "expected_new": [list(pair) for pair in expected_cell["new_notes"]],
            "expected_ties": [list(pair) for pair in expected_cell["tie_notes"]],
            "actual_new": [list(pair) for pair in (actual_cell.get("new_notes") or [])],
            "actual_ties": [list(pair) for pair in (actual_cell.get("tie_notes") or [])],
            "actual_columns": int(actual_cell.get("columns", 0) or 0),
        })

    actual_slides_total = 0
    if not dump.wired["tab"]:
        for name in ("tab_note_f1", "tab_slide_notes", "fabrication", "measure_coverage"):
            slide_record = name == "tab_slide_notes" and slides_record_only
            metrics[name] = _metric(
                STATUS_PENDING, gate=(not record_only) and not slide_record,
                detail=dump.pending[0] if dump.pending else "measure.json TAB 字段缺失")
    else:
        f1, tp, fp, fn = _prf_multiset(expected_new, actual_new)
        note_status = STATUS_PASS if f1 >= float(thresholds["tab_note_f1"]) else STATUS_FAIL
        metrics["tab_note_f1"] = _metric(
            note_status, gate=not record_only, value=round(f1, 4),
            actual=sum(actual_new.values()), expected=sum(expected_new.values()),
            detail=(f"tab_note_f1={f1:.3f} tp={tp} fp={fp} fn={fn}"
                    f"（新弹响 (cell,string,fret) 多重集；actual={sum(actual_new.values())} "
                    f"expected={sum(expected_new.values())}）"
                    f"{'（非 gated，仅记录）' if record_only else ''}"))
        slide_f1, slide_tp, slide_fp, slide_fn = _prf_multiset(
            expected_slides, actual_slides)
        expected_slides_total = sum(expected_slides.values())
        actual_slides_total = sum(actual_slides.values())
        # 硬门口径：有 truth 的单元要求完全匹配（P=R=1），无 truth 的单元要求 0 误报；
        # 中间地带（部分命中）一律 fail，避免漏检靠“精确率 1.0”混过。
        if expected_slides_total > 0:
            slides_ok = (slide_tp == expected_slides_total
                         and actual_slides_total == expected_slides_total)
        else:
            slides_ok = actual_slides_total == 0
        slide_precision = (slide_tp / (slide_tp + slide_fp)) if (slide_tp + slide_fp) else 1.0
        slide_recall = (slide_tp / (slide_tp + slide_fn)) if (slide_tp + slide_fn) else 1.0
        slide_detail = (
            f"slide P/R/F1={slide_precision:.3f}/{slide_recall:.3f}/{slide_f1:.3f} "
            f"matched={slide_tp} actual={actual_slides_total} "
            f"expected={expected_slides_total}（(cell,string,fret,slide) 多重集；"
            f"expected>0 须完全匹配、expected=0 须 0 误报）"
            f"{'（非 gated，仅记录）' if record_only else ''}")
        if not slides_ok:
            slide_detail += (f"；缺 {_slide_entries(expected_slides - actual_slides)}"
                             f" 多 {_slide_entries(actual_slides - expected_slides)}")
        if slides_record_only:
            slide_detail += ("；V truth 无 slide 记录（GP 转写缺），画面存在真实斜线；"
                             "slide 门只记录，等 truth 补齐再开硬门")
            metrics["tab_slide_notes"] = _metric(
                STATUS_RECORD, gate=False,
                observed=STATUS_PASS if slides_ok else STATUS_FAIL,
                value=round(slide_f1, 4), actual=actual_slides_total,
                expected=expected_slides_total, detail=slide_detail)
        else:
            metrics["tab_slide_notes"] = _metric(
                STATUS_PASS if slides_ok else STATUS_FAIL, gate=not record_only,
                value=round(slide_f1, 4), actual=actual_slides_total,
                expected=expected_slides_total, detail=slide_detail)
        fabrication = sum((actual_new - expected_new).values())
        fabric_status = STATUS_PASS if fabrication <= int(thresholds["fabrication"]) \
            else STATUS_FAIL
        metrics["fabrication"] = _metric(
            fabric_status, gate=not record_only, actual=fabrication,
            expected=int(thresholds["fabrication"]),
            detail=(f"非 tied 假音数={fabrication}（actual 新弹响不在 expected 的个数）"
                    f"{'（非 gated，仅记录）' if record_only else ''}"))
        covered = 0
        for cell_index in expected_indexes:
            cell = actual_cells.get(cell_index)
            if cell is not None and not cell.get("abstain"):
                covered += 1
        coverage = (covered / total_cells) if total_cells else 0.0
        coverage_status = STATUS_PASS if coverage >= float(thresholds["measure_coverage"]) \
            else STATUS_FAIL
        metrics["measure_coverage"] = _metric(
            coverage_status, gate=not record_only, value=round(coverage, 4),
            actual=covered, expected=total_cells,
            detail=(f"非 abstain 显示格 {covered}/{total_cells}（空列/休止/多小节格也算 covered）"
                    f"{'（非 gated，仅记录）' if record_only else ''}"))

    # tie（记录项）：actual tied 块 vs truth tie_in 数量；status=record，observed 给参考
    if not dump.wired["tab"]:
        metrics["tab_tie_notes"] = _metric(
            STATUS_RECORD, gate=False, observed=STATUS_PENDING,
            detail=(dump.pending[0] if dump.pending else "measure.json TAB 字段缺失")
            + "（记录项）")
    else:
        matched_ties = sum(min(count, actual_ties[key]) for key, count in expected_ties.items())
        tie_observed = STATUS_PASS if (
            sum(actual_ties.values()) == sum(expected_ties.values())
            and matched_ties == sum(expected_ties.values())) else STATUS_FAIL
        metrics["tab_tie_notes"] = _metric(
            STATUS_RECORD, gate=False, observed=tie_observed,
            actual=sum(actual_ties.values()),
            expected=sum(expected_ties.values()),
            detail=(f"tied 块 actual={sum(actual_ties.values())} "
                    f"truth tie_in={sum(expected_ties.values())} matched={matched_ties}"
                    "（记录项；V 视频尺度可能不读 tie）"))

    # 列顺序（记录项）：expected tick 分组弦号序列 vs actual x_ratio 升序列弦号序列
    if not dump.wired["tab"]:
        metrics["tab_column_order_ok"] = _metric(
            STATUS_RECORD, gate=False, observed=STATUS_PENDING,
            detail=(dump.pending[0] if dump.pending else "measure.json TAB 字段缺失")
            + "（记录项）")
    else:
        order_ok = 0
        order_compared = 0
        order_bad: list[int] = []
        for cell_index in sorted(expected_indexes):
            expected_cell = expected_cells[cell_index]
            actual_cell = actual_cells.get(cell_index)
            if actual_cell is None or actual_cell.get("abstain"):
                order_compared += 1
                continue
            order_compared += 1
            if expected_cell["column_sequence"] == actual_cell["column_sequence"]:
                order_ok += 1
            else:
                order_bad.append(cell_index)
        value = (order_ok / order_compared) if order_compared else 0.0
        metrics["tab_column_order_ok"] = _metric(
            STATUS_RECORD, gate=False,
            observed=STATUS_FAIL if order_bad else STATUS_PASS,
            value=round(value, 4), actual=f"{order_ok}/{order_compared}",
            expected="1.0",
            detail=(f"列顺序一致 {order_ok}/{order_compared} 格（expected 按 tick 分组、actual 按 "
                    f"x_ratio 升序；组内按弦号排序）"
                    + (f"；不一致格 {order_bad[:8]}" if order_bad else "")
                    + "（记录项）"))

    # abstain（记录）
    abstained = sum(1 for cell_index in expected_indexes
                    if (actual_cells.get(cell_index) or {}).get("abstain"))
    reasons: Counter = Counter()
    for cell_index in expected_indexes:
        cell = actual_cells.get(cell_index) or {}
        if cell.get("abstain"):
            reasons[str(cell["abstain"])] += 1
    abstain_rate = (abstained / total_cells) if total_cells else 0.0
    abstain_observed = (
        STATUS_PENDING if reasons.get("not_implemented") and abstained == total_cells
        else (STATUS_PASS if abstain_rate <= 0.05 else STATUS_FAIL))
    metrics["abstain_rate"] = _metric(
        STATUS_RECORD, gate=False, observed=abstain_observed,
        value=round(abstain_rate, 4), actual=abstained,
        expected=total_cells,
        detail=(f"abstain={abstained}/{total_cells}（{abstain_rate:.1%}）"
                + (f"；原因 {dict(sorted(reasons.items()))}" if reasons else "")
                + "；计划 >5% 视为退化（记录项）"))

    # crop / deterministic / fatal（门保留）
    metrics["crop_ok"] = _check_crops(skeleton_dump, expected)
    metrics["deterministic"] = _deterministic(dump, second_dump_dir, deterministic_enabled)
    metrics["fatal_free"] = _fatal_free(dump, exit_code, events)
    actual_columns = sum(int(cell.get("columns", 0) or 0)
                         for index, cell in actual_cells.items() if index in expected_indexes)
    metrics["columns"] = _metric(
        STATUS_RECORD, gate=False,
        observed=STATUS_PASS if dump.wired["tab"] else STATUS_PENDING,
        actual=actual_columns, expected=None,
        detail=(f"dump 检测列数 {actual_columns}（其中冲突格 {excluded_conflict_columns}、"
                f"参与评分 {scored_columns}；记录项）"))
    metrics["notes"] = _metric(
        STATUS_RECORD, gate=False,
        observed=STATUS_PASS if dump.wired["tab"] else STATUS_PENDING,
        actual=total_notes + total_ties, expected=None,
        detail=(f"dump 检测音数 {total_notes + total_ties}（新弹响 {total_notes} + tied "
                f"{total_ties}；其中冲突格 {excluded_conflict_notes + excluded_conflict_ties}；"
                "记录项）"))

    # residual audit（record-only）：疑似漏检候选提示；缺失/坏文件只记 pending，不中断评估。
    audit: AuditDump | None = None
    audit_error = ""
    try:
        audit = load_audit_dump(dump.dump_dir)
    except AuditDumpError as exc:
        audit_error = str(exc)
    audit_metrics, audit_info = _audit_metrics(audit, audit_error)
    metrics.update(audit_metrics)

    # R5 休止：rests.json 缺省时自动从 dump 目录读；指标 gate 由 expected.gated 决定，
    # 无 truth 单元不评；缺失只记 pending 详情。
    if rest_dump is None:
        try:
            rest_dump = rests_mod.load_rest_dump(dump.dump_dir)
        except rests_mod.RestDumpError as exc:
            rest_dump = None
            rest_load_error = str(exc)
        else:
            rest_load_error = ""
    else:
        rest_load_error = ""
    if rest_annotations is None:
        try:
            rest_annotations = rests_mod.load_rest_annotations(dump.dump_dir)
        except rests_mod.RestDumpError:
            rest_annotations = None
    rest_evaluation = rests_mod.evaluate_rests(
        expected, rest_dump=rest_dump, rest_annotations=rest_annotations,
        measure_dump=dump, skeleton_dump=skeleton_dump)
    if rest_load_error:
        rest_evaluation["warnings"].append(f"rests.json 不可解析：{rest_load_error}")
    metrics.update(rest_evaluation["metrics"])

    failures: list[str] = []
    pending: list[str] = []
    for name, metric in metrics.items():
        if not metric.get("gate"):
            continue
        status = metric.get("status")
        if status == STATUS_FAIL:
            failures.append(
                f"{name}: actual={metric.get('actual', metric.get('value'))} "
                f"expected={metric.get('expected')} :: {metric.get('detail', '')}")
        elif status == STATUS_PENDING:
            pending.append(f"{name}: {metric.get('detail', '')}")
    if failures:
        status = STATUS_FAIL
    elif pending:
        status = STATUS_PENDING
    else:
        status = STATUS_PASS

    # 真实差异格（TAB 音维度 + 滑音维度，前 5；truth_conflicts 冲突格已排除）
    diff_cells: list[int] = []
    for cell_index in sorted(expected_indexes):
        if cell_index in excluded:
            continue
        expected_cell = expected_cells[cell_index]
        actual_cell = actual_cells.get(cell_index) or {}
        notes_differ = (Counter(expected_cell["new_notes"])
                        != Counter(actual_cell.get("new_notes") or []))
        slides_differ = (Counter(expected_cell["slides"])
                         != Counter(actual_cell.get("slides") or []))
        if notes_differ or slides_differ:
            diff_cells.append(cell_index)
    diff_cells = diff_cells[:5]

    pending_all = list(pending)
    for item in dump.pending:
        if item not in pending_all:
            pending_all.append(item)
    if slides_record_only and actual_slides_total > 0:
        pending_all.append(
            "tab_slide_notes: V truth 无 slide 记录（GP 转写缺），画面存在真实斜线；"
            f"检测到 {actual_slides_total} 条只记录、不参与 fail，等 truth 补齐再开硬门"
            "（记录项，不影响 verdict）")
    return {
        "status": status,
        "metrics": metrics,
        "failures": failures,
        "pending": pending_all,
        "record_only": record_only,
        "schema": dump.schema,
        "expected_cells": total_cells,
        "expected_notes": sum(expected_new.values()),
        "expected_ties": sum(expected_ties.values()),
        "actual_notes": sum(actual_new.values()),
        "actual_ties": sum(actual_ties.values()),
        "actual_columns": actual_columns,
        "truth_conflicts": {
            "cells": conflict_cells,
            "printed": conflict_printed,
            "kind": conflict_meta.get("kind"),
            "reason": conflict_meta.get("reason"),
            "excluded_from": list(conflict_meta.get("excluded_from") or []),
        },
        "conflicts_detail": conflict_details,
        "total_notes": total_notes,
        "total_ties": total_ties,
        "total_columns": total_columns,
        "excluded_conflict_notes": excluded_conflict_notes,
        "excluded_conflict_ties": excluded_conflict_ties,
        "excluded_conflict_columns": excluded_conflict_columns,
        "scored_columns": scored_columns,
        "abstained": abstained,
        "abstain_reasons": dict(sorted(reasons.items())),
        "readable_cells": total_cells - abstained,
        "diff_cells": diff_cells,
        "rests": rest_evaluation,
        "rest_ablation": rest_evaluation.get("rest_ablation"),
        "audit": audit_info,
        "summary": dict(dump.summary),
    }


def smoke_measure_dump(dump_dir: Path, min_cells: int = 1) -> dict[str, Any]:
    """dev-only smoke（无 truth）：只校验 schema + 记录计数，不评准确率。"""
    dump = load_measure_dump(dump_dir)
    problems: list[str] = []
    if dump is None:
        return {"ok": False, "problems": ["measure.json 缺失"], "schema": "missing",
                "cells": 0, "columns": 0, "notes": 0, "abstained": 0,
                "audit": audit_summary(None)}
    if dump.schema != SCHEMA_TAB:
        problems.append(f"measure.json schema={dump.schema}（期望 {SCHEMA_TAB}）")
    if len(dump.measures) < min_cells:
        problems.append(f"measures={len(dump.measures)} < {min_cells}")
    columns = sum(len(measure.get("columns") or []) for measure in dump.measures)
    notes = sum(len(column["notes"]) for measure in dump.measures
                for column in measure.get("columns") or [])
    abstained = sum(1 for measure in dump.measures if measure["abstain"])
    if not dump.measures:
        problems.append("measures=0")
    rest_dump = None
    try:
        rest_dump = rests_mod.load_rest_dump(dump.dump_dir)
    except rests_mod.RestDumpError as exc:
        problems.append(f"rests.json 不可解析: {exc}")
    rests = sum(len(cell["rests"]) for cell in rest_dump.cells) if rest_dump else 0
    rest_abstained = (sum(1 for cell in rest_dump.cells if cell["abstain"])
                      if rest_dump else 0)
    audit: AuditDump | None = None
    audit_error = ""
    try:
        audit = load_audit_dump(dump.dump_dir)
    except AuditDumpError as exc:
        audit_error = str(exc)
    return {
        "ok": not problems,
        "problems": problems,
        "schema": dump.schema,
        "cells": len(dump.measures),
        "columns": columns,
        "notes": notes,
        "abstained": abstained,
        "rests": rests,
        "rest_abstained": rest_abstained,
        "rest_dump_present": rest_dump is not None,
        "rest_schema_version": rest_dump.schema_version if rest_dump else None,
        "audit": audit_summary(audit, audit_error),
    }


__all__ = [
    "AUDIT_GUESSES",
    "AUDIT_SCHEMA_VERSION",
    "DEFAULT_THRESHOLDS",
    "GATE_METRICS",
    "SCHEMA_LEGACY",
    "SCHEMA_TAB",
    "AuditDump",
    "AuditDumpError",
    "MeasureDump",
    "MeasureDumpError",
    "actual_tab_cells",
    "audit_summary",
    "canonical_digest",
    "evaluate_measure",
    "expected_tab_cells",
    "load_audit_dump",
    "load_measure_dump",
    "load_measure_thresholds",
    "smoke_measure_dump",
]
