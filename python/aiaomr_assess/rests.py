"""休止符 assessment（R5）。

数据来源：

- actual：`<dump>/measure/rests.json`（C++ `to_json_rests`，每格 rests/evidence/abstain/warnings）
  + 可选 `annotations.rests.json`（消融 variant；C++ 目前只跑 template=no-op 的单一版本）。
- expected：`assessment/<class>/<unit>/expected/measure.json` 的 `cells[].beats[]`：
  `rest=true` 的 beat 按基类型映射，附点拍归到基类型（120=16、240=8、480=4、720=4、
  960=2、1440=2、1920=1）；单拍且 `duration_ticks == bar_ticks` 的休止按整小节记 whole；
  `multi_rest_count > 1` 的格不产生 expected rest（多小节休止条由 skeleton/M4 负责）。

指标按 expected 的 gated 状态决定：P 与显式 `gated=true` 的 V 单元（hanabi）进硬门；
无 truth/未 gated 的单元不评。阈值来自 `assessment/thresholds.toml [measure]` 的 rest_* 键
（缺省用本模块 DEFAULT_REST_THRESHOLDS）。`rest_ablation` 固定标 unavailable：模板匹配目前
是 no-op，不跑 A0/A1。
"""
from __future__ import annotations

import json
from collections import Counter
from dataclasses import dataclass, field
from pathlib import Path
from typing import Any

from . import measure_expected as measure_expected_loader
from . import skeleton as skeleton_mod

STATUS_RECORD = "record"
STATUS_PENDING = "pending"
STATUS_PASS = "pass"
STATUS_FAIL = "fail"

REST_ABLATION = "unavailable (template matcher is no-op)"

# tick 基准：四分音符 = 480 tick（与 expected/measure.json 一致）。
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

# C++ RestKind::kind_name 输出 whole/half/quarter/8th/16th/32nd/64th/unknown；
# 这里同时容忍等义词与未来可能的 dotted 后缀（附点归基类型）。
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
    "附点不单独判：720 tick 计 quarter、1440 tick 计 half，只看基类型。",
    "multi_rest_count>1 的格不产生 expected rest（多小节休止条由 skeleton/M4 负责）。",
    ("rests.json 的确定性未单独 hash：deterministic 指标只覆盖 measure.json；"
     "rest 层确定性只靠 C++ 契约与人工复核。"),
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

    def by_index(self) -> dict[int, dict[str, Any]]:
        return {int(cell["index"]): cell for cell in self.cells}


# ---------------------------------------------------------------------------
# 基类型映射
# ---------------------------------------------------------------------------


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


# ---------------------------------------------------------------------------
# loader
# ---------------------------------------------------------------------------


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
    """读 assessment/thresholds.toml [measure] 中的 rest_* 键；缺省回退默认值。"""
    base = Path(root) if root else Path(__file__).resolve().parents[2] / "assessment"
    path = base / "thresholds.toml"
    thresholds = dict(DEFAULT_REST_THRESHOLDS)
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
        for key in thresholds:
            if key in section:
                thresholds[key] = section[key]
    return thresholds


# ---------------------------------------------------------------------------
# expected 派生（expected/measure.json 的 beats -> 每格休止基类型多重集）
# ---------------------------------------------------------------------------


def expected_rest_cells(expected: dict[str, Any]) -> dict[int, dict[str, Any]]:
    """每显示格的 expected rests：基类型 + full_bar + 来源 tick/duration。"""
    cells: dict[int, dict[str, Any]] = {}
    for cell in measure_expected_loader.expected_cells(expected):
        index = int(cell.get("index", 0))
        multi_rest = int(cell.get("multi_rest_count", 1) or 1) > 1
        bar_ticks = int(cell.get("bar_ticks", 0) or 0)
        beats = [beat for beat in (cell.get("beats") or []) if isinstance(beat, dict)]
        rests: list[dict[str, Any]] = []
        if not multi_rest:
            rest_beats = [beat for beat in beats if bool(beat.get("rest"))]
            sole_rest = len(beats) == 1 and len(rest_beats) == 1
            for beat in rest_beats:
                duration = int(beat.get("duration_ticks", 0) or 0)
                if sole_rest and bar_ticks > 0 and duration == bar_ticks:
                    kind: str | None = "whole"
                    full_bar = True
                else:
                    kind = base_kind_from_ticks(duration)
                    full_bar = False
                rests.append({
                    "kind": kind,
                    "duration_ticks": duration,
                    "tick": int(beat.get("tick", 0) or 0),
                    "full_bar": full_bar,
                })
        cells[index] = {"rests": rests, "multi_rest": multi_rest, "bar_ticks": bar_ticks}
    return cells


def actual_rest_cells(rest_dump: RestDump) -> dict[int, dict[str, Any]]:
    """dump 的实际休止：每格 rests/abstain（kind 已归一化，无法识别记 None）。"""
    return {int(cell["index"]): cell for cell in rest_dump.cells}


# ---------------------------------------------------------------------------
# 几何（rest_tab_clear）
# ---------------------------------------------------------------------------


def _crop_geometry(skeleton_dump: skeleton_mod.SkeletonDump | None) -> dict[int, dict[str, Any]]:
    """每格休止裁片几何：宽（px）与 deg。宽度优先取裁片 PNG 实际宽。"""
    geometry: dict[int, dict[str, Any]] = {}
    if skeleton_dump is None:
        return geometry
    for measure in skeleton_dump.measures:
        try:
            index = int(measure.get("index", 0))
        except (TypeError, ValueError):
            continue
        width: int | None = None
        box = _box(measure.get("box"))
        if box is not None:
            width = box[2] - box[0]
        png = skeleton_dump.dump_dir / f"measure_{index}.crop.png"
        if png.is_file():
            size = skeleton_mod._png_size(png)
            if size is not None and size[0] > 0:
                width = int(size[0])
        deg: float | None
        try:
            deg = float(measure.get("deg"))
        except (TypeError, ValueError):
            deg = None
        geometry[index] = {"width": width, "deg": deg}
    return geometry


# ---------------------------------------------------------------------------
# 指标
# ---------------------------------------------------------------------------


def _metric(status: str, *, gate: bool = False, actual: Any = None, expected: Any = None,
            value: Any = None, observed: str | None = None,
            detail: str = "") -> dict[str, Any]:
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
    tp = sum(min(count, actual[key]) for key, count in expected.items())
    fn = sum(expected.values()) - tp
    fp = sum(actual.values()) - tp
    precision = tp / (tp + fp) if (tp + fp) else 1.0
    recall = tp / (tp + fn) if (tp + fn) else 1.0
    denominator = precision + recall
    f1 = (2 * precision * recall / denominator) if denominator else 0.0
    return f1, tp, fp, fn


def _ratio_observed(value: float, threshold: float, *, at_least: bool = True) -> str:
    ok = value >= float(threshold) if at_least else value <= float(threshold)
    return STATUS_PASS if ok else STATUS_FAIL


def _pending_metrics(detail: str, *, gated: bool) -> dict[str, dict[str, Any]]:
    metrics: dict[str, dict[str, Any]] = {}
    for name in ("rest_glyph_f1", "rest_cell_exact", "rest_fabrication",
                 "whole_half_confusion", "rest_tab_clear", "rest_coverage",
                 "rest_abstain_rate", "rests"):
        is_count = name == "rests"
        metrics[name] = _metric(
            STATUS_PENDING if gated and not is_count else STATUS_RECORD,
            gate=gated and not is_count, observed=STATUS_PENDING,
            detail=f"{detail}（pending）")
    return metrics


def _tab_clear_check(expected_indexes: set[int], actual_by_index: dict[int, dict[str, Any]],
                     measure_dump, skeleton_dump) -> dict[str, Any]:
    """输出休止框 x±0.35deg 是否压到 TAB 列中心 / TAB evidence 框。"""
    violations: list[dict[str, Any]] = []
    total = 0
    columns_checked = 0
    evidence_checked = 0
    fully_verified = 0
    unverified_columns = 0
    geometry = _crop_geometry(skeleton_dump)
    measure_cells = measure_dump.by_index() if measure_dump is not None else {}
    for index in sorted(expected_indexes):
        cell = actual_by_index.get(index)
        if cell is None:
            continue
        measure_cell = measure_cells.get(index)
        geo = geometry.get(index) or {}
        width = geo.get("width")
        deg = geo.get("deg")
        for rest in cell["rests"]:
            total += 1
            box = rest.get("box")
            if box is None:
                unverified_columns += 1
                continue
            pad = TAB_PAD_DEG * deg if isinstance(deg, (int, float)) and deg > 0 else 0.0
            x0 = float(box[0]) - pad
            x1 = float(box[2]) + pad
            column_ok = isinstance(width, int) and width > 0 and measure_cell is not None
            evidence_ok = measure_cell is not None
            reasons: list[dict[str, Any]] = []
            if column_ok:
                columns_checked += 1
                for column in measure_cell["columns"]:
                    try:
                        column_x = float(column.get("x_ratio", 0.0) or 0.0) * width
                    except (TypeError, ValueError):
                        continue
                    if x0 <= column_x <= x1:
                        reasons.append({"reason": "tab_column",
                                        "column_x": round(column_x, 2)})
                        break
            else:
                unverified_columns += 1
            if evidence_ok:
                evidence_checked += 1
                for evidence in measure_cell["evidence"]:
                    evidence_box = _box(evidence.get("box"))
                    if evidence_box is None:
                        continue
                    if evidence_box[2] >= x0 and evidence_box[0] <= x1:
                        reasons.append({"reason": "tab_evidence",
                                        "evidence_box": evidence_box})
                        break
            if column_ok and evidence_ok:
                fully_verified += 1
            if reasons:
                violations.append({
                    "cell": index,
                    "rest_box": list(box),
                    "x_range": [round(x0, 2), round(x1, 2)],
                    "reasons": reasons,
                })
    limitation = ""
    if total and unverified_columns:
        limitation = (f"{unverified_columns}/{total} 个输出休止缺 crop 宽/裁片，列中心未验证"
                      "（只查了 evidence 重叠；不算 tab_clear 通过）")
    elif total == 0:
        limitation = "没有输出休止可检查"
    return {
        "violations": violations,
        "rests_total": total,
        "columns_checked": columns_checked,
        "evidence_checked": evidence_checked,
        "fully_verified": fully_verified,
        "unverified_columns": unverified_columns,
        "limitation": limitation,
    }


def evaluate_rests(expected: dict[str, Any], *,
                   rest_dump: RestDump | None,
                   rest_annotations: dict[str, Any] | None = None,
                   measure_dump=None,
                   skeleton_dump: skeleton_mod.SkeletonDump | None = None,
                   thresholds: dict[str, Any] | None = None) -> dict[str, Any]:
    """计算 rest 指标；expected.gated=true 的单元进硬门，其余不评。"""
    thresholds = thresholds or load_rest_thresholds()
    # rests.json 缺失时不把整格判失败：先记 pending，避免把“未接线”伪装成质量失败。
    gated = (not measure_expected_loader.record_only(expected)) and rest_dump is not None
    expected_cells = expected_rest_cells(expected)
    expected_indexes = set(expected_cells)
    conflicts = (expected.get("truth_conflicts") or {}).get("cells") or []
    excluded = {int(cell) for cell in conflicts}
    annotations = annotation_variants(rest_annotations, expected_indexes)

    result: dict[str, Any] = {
        "rest_ablation": REST_ABLATION,
        "gated": gated,
        "dump_present": rest_dump is not None,
        "schema": (rest_dump.schema_version if rest_dump is not None else None),
        "variant": annotations["variant"],
        "cell_variants": annotations["cell_variants"],
        "excluded_cells": sorted(excluded),
        "limitations": list(_LIMITATIONS),
        "warnings": [],
        "expected_rest_cells": len([1 for cell in expected_cells.values() if cell["rests"]]),
        "expected_rest_glyphs": sum(len(cell["rests"]) for cell in expected_cells.values()),
        "actual_rest_glyphs": 0,
        "cell_exact_ok": 0,
        "cell_exact_total": 0,
        "fabrication": 0,
        "whole_half_confusion": 0,
        "tab_clear_violations": 0,
        "abstained": 0,
        "tab_clear": {},
        "unmapped_expected": [],
        "unmapped_actual": {},
        "out_of_scope_actual_rests": 0,
        "missing_actual_cells": [],
    }
    if rest_dump is None:
        result["metrics"] = _pending_metrics(
            "rests.json 缺失（C++ rest dump 未接线/未写）；rest 指标 pending", gated=gated)
        return result

    actual_by_index = actual_rest_cells(rest_dump)
    expected_counter: Counter = Counter()
    expected_per_cell: dict[int, Counter] = {}
    for index, cell in expected_cells.items():
        per_cell: Counter = Counter()
        for rest in cell["rests"]:
            kind = rest["kind"]
            if kind is None:
                result["unmapped_expected"].append({
                    "cell": index, "duration_ticks": rest["duration_ticks"]})
                continue
            per_cell[kind] += 1
            if index not in excluded:
                expected_counter[(index, kind)] += 1
        expected_per_cell[index] = per_cell

    actual_counter: Counter = Counter()
    actual_per_cell: dict[int, Counter] = {}
    all_actual_rests = 0
    for index, cell in actual_by_index.items():
        if index not in expected_indexes:
            result["out_of_scope_actual_rests"] += len(cell["rests"])
            continue
        all_actual_rests += len(cell["rests"])
        if index in excluded:
            continue
        per_cell = Counter()
        for rest in cell["rests"]:
            kind = rest["kind"]
            if kind is None:
                raw = str(rest.get("raw_kind") or "unknown")
                result["unmapped_actual"][raw] = result["unmapped_actual"].get(raw, 0) + 1
                kind = f"unknown:{raw}"
            per_cell[kind] += 1
            actual_counter[(index, kind)] += 1
        actual_per_cell[index] = per_cell

    expected_rest_indexes = {index for index, cell in expected_cells.items() if cell["rests"]}
    scored_expected_cells = [index for index in sorted(expected_rest_indexes)
                             if index not in excluded]
    scored_expected_glyphs = sum(expected_counter.values())
    scored_actual_glyphs = sum(actual_counter.values())
    f1, tp, fp, fn = _prf_multiset(expected_counter, actual_counter)
    fabrication = sum((actual_counter - expected_counter).values())

    exact_ok = 0
    for index in scored_expected_cells:
        if expected_per_cell.get(index, Counter()) == actual_per_cell.get(index, Counter()):
            exact_ok += 1
    exact_total = len(scored_expected_cells)
    exact_value = (exact_ok / exact_total) if exact_total else 1.0

    confusion = 0
    for index in sorted(expected_indexes - excluded):
        exp = expected_per_cell.get(index, Counter())
        act = actual_per_cell.get(index, Counter())
        confusion += min(exp.get("whole", 0), act.get("half", 0))
        confusion += min(exp.get("half", 0), act.get("whole", 0))

    covered = 0
    for index in sorted(expected_rest_indexes):
        cell = actual_by_index.get(index)
        if cell is not None and cell["abstain"] is None:
            covered += 1
    coverage = (covered / len(expected_rest_indexes)) if expected_rest_indexes else 1.0

    abstained = sum(1 for index in expected_indexes
                    if (actual_by_index.get(index) or {}).get("abstain") is not None)
    total_cells = len(expected_indexes)
    abstain_rate = (abstained / total_cells) if total_cells else 0.0
    result["missing_actual_cells"] = sorted(index for index in expected_indexes
                                            if index not in actual_by_index)

    tab_clear = _tab_clear_check(expected_indexes, actual_by_index, measure_dump, skeleton_dump)
    tab_clear_violations = len(tab_clear["violations"])
    if tab_clear["rests_total"] and not tab_clear["columns_checked"] \
            and not tab_clear["evidence_checked"]:
        tab_clear_observed = STATUS_PENDING
    else:
        tab_clear_observed = STATUS_PASS if tab_clear_violations == 0 else STATUS_FAIL
    if tab_clear["limitation"]:
        result["warnings"].append(tab_clear["limitation"])

    result.update({
        "actual_rest_glyphs": all_actual_rests,
        "scored_actual_rest_glyphs": scored_actual_glyphs,
        "scored_expected_rest_glyphs": scored_expected_glyphs,
        "cell_exact_ok": exact_ok,
        "cell_exact_total": exact_total,
        "fabrication": fabrication,
        "whole_half_confusion": confusion,
        "tab_clear_violations": tab_clear_violations,
        "tab_clear": tab_clear,
        "abstained": abstained,
    })

    glyph_detail = (f"rest_glyph_f1={f1:.3f} tp={tp} fp={fp} fn={fn}"
                    f"（(cell, 基类型) 多重集；actual 评分={scored_actual_glyphs} "
                    f"expected={scored_expected_glyphs}；附点归基类型）")
    cell_detail = (f"休止基类型多重集完全一致的格 {exact_ok}/{exact_total}"
                   "（分母=有 expected 休止且非 truth_conflicts 的格）")
    fabrication_detail = (f"actual 有而 expected 无的休止数={fabrication}"
                          "（含 truth 无休止格上的输出；不含 truth_conflicts 格）")
    confusion_detail = (f"全/二互换数={confusion}"
                        "（同格 expected whole↔actual half / expected half↔actual whole）")
    coverage_detail = (f"有 expected 休止且非 abstain 的格 {covered}/{len(expected_rest_indexes)}")
    abstain_detail = (f"rest abstain={abstained}/{total_cells}（{abstain_rate:.1%}）")
    tab_clear_detail = (f"输出休止压 TAB 列/evidence 的个数={tab_clear_violations}"
                        f"（共 {tab_clear['rests_total']} 个输出休止；列检查 "
                        f"{tab_clear['columns_checked']}、evidence 检查 "
                        f"{tab_clear['evidence_checked']}、列未验证 "
                        f"{tab_clear['unverified_columns']}）")
    if tab_clear["limitation"]:
        tab_clear_detail += f"；限制：{tab_clear['limitation']}"

    metrics: dict[str, dict[str, Any]] = {
        "rest_glyph_f1": _metric(
            _ratio_observed(f1, thresholds["rest_glyph_f1"]) if gated else STATUS_RECORD,
            gate=gated, value=round(f1, 4),
            actual=scored_actual_glyphs, expected=scored_expected_glyphs,
            observed=_ratio_observed(f1, thresholds["rest_glyph_f1"]),
            detail=glyph_detail),
        "rest_cell_exact": _metric(
            _ratio_observed(exact_value, thresholds["rest_cell_exact"]) if gated else STATUS_RECORD,
            gate=gated, value=round(exact_value, 4),
            actual=exact_ok, expected=exact_total,
            observed=_ratio_observed(exact_value, thresholds["rest_cell_exact"]),
            detail=cell_detail),
        "rest_fabrication": _metric(
            (STATUS_PASS if fabrication <= int(thresholds["rest_fabrication"])
             else STATUS_FAIL) if gated else STATUS_RECORD,
            gate=gated, actual=fabrication,
            expected=int(thresholds["rest_fabrication"]),
            observed=(STATUS_PASS if fabrication <= int(thresholds["rest_fabrication"])
                      else STATUS_FAIL),
            detail=fabrication_detail),
        "whole_half_confusion": _metric(
            (STATUS_PASS if confusion <= int(thresholds["whole_half_confusion"])
             else STATUS_FAIL) if gated else STATUS_RECORD,
            gate=gated, actual=confusion,
            expected=int(thresholds["whole_half_confusion"]),
            observed=(STATUS_PASS if confusion <= int(thresholds["whole_half_confusion"])
                      else STATUS_FAIL),
            detail=confusion_detail),
        "rest_tab_clear": _metric(
            tab_clear_observed if gated else STATUS_RECORD,
            gate=gated, actual=tab_clear_violations,
            expected=int(thresholds["rest_tab_clear"]), observed=tab_clear_observed,
            detail=tab_clear_detail),
        "rest_coverage": _metric(
            _ratio_observed(coverage, thresholds["rest_coverage"]) if gated else STATUS_RECORD,
            gate=gated, value=round(coverage, 4),
            actual=covered, expected=len(expected_rest_indexes),
            observed=_ratio_observed(coverage, thresholds["rest_coverage"]),
            detail=coverage_detail),
        "rest_abstain_rate": _metric(
            _ratio_observed(abstain_rate, thresholds["rest_abstain_rate"],
                            at_least=False) if gated else STATUS_RECORD,
            gate=gated, value=round(abstain_rate, 4),
            actual=abstained, expected=total_cells,
            observed=_ratio_observed(abstain_rate, thresholds["rest_abstain_rate"],
                                     at_least=False),
            detail=abstain_detail),
        "rests": _metric(
            STATUS_RECORD, gate=False, actual=all_actual_rests,
            expected=sum(len(cell["rests"]) for cell in expected_cells.values()),
            detail=(f"dump 输出休止 {all_actual_rests}（含 truth_conflicts 格 "
                    f"{all_actual_rests - scored_actual_glyphs}、scope 外 "
                    f"{result['out_of_scope_actual_rests']}）；计数项")),
    }
    metrics["rest_tab_clear"].update({
        "rests_total": tab_clear["rests_total"],
        "columns_checked": tab_clear["columns_checked"],
        "evidence_checked": tab_clear["evidence_checked"],
        "fully_verified": tab_clear["fully_verified"],
        "unverified_columns": tab_clear["unverified_columns"],
        "limitation": tab_clear["limitation"],
    })
    result["metrics"] = metrics
    return result


__all__ = [
    "BASE_TICKS",
    "DEFAULT_REST_THRESHOLDS",
    "REST_ABLATION",
    "TAB_PAD_DEG",
    "RestDump",
    "RestDumpError",
    "actual_rest_cells",
    "annotation_variants",
    "base_kind_from_ticks",
    "evaluate_rests",
    "expected_rest_cells",
    "load_rest_annotations",
    "load_rest_dump",
    "load_rest_thresholds",
    "normalize_actual_kind",
]
