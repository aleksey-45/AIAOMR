"""skeleton 层 assessment：dump 解析 + plan §6.3 指标/门。

dump 契约见 src/skeleton/api.cpp::to_json。C++ 的 meta/marks 字段是后接线的一部分，
本模块对缺失/默认值保持容忍：字段还没接线时指标标 `pending`（附原因），不崩溃、
也不假装通过；字段一旦出现非默认值，对应门自动生效。
"""
from __future__ import annotations

import hashlib
import json
import statistics
import struct
from dataclasses import dataclass, field
from pathlib import Path
from typing import Any

from . import expected as expected_loader

STATUS_PASS = "pass"
STATUS_FAIL = "fail"
STATUS_PENDING = "pending"
STATUS_ERROR = "error"

GATE_METRICS = (
    "measure_count",
    "structure_f1",
    "clef_key_time_ok",
    "multirest_exact",
    "crop_ok",
    "deterministic",
    "fatal_free",
)
RECORD_METRICS = ("system_count", "system_cells", "printed_coverage", "fatal_free_notes")
FALSE_CELL_DEG_RATIO = 3.0


class DumpError(RuntimeError):
    """skeleton dump 缺失/不可解析（工具或数据错误，退出码 2）。"""


@dataclass
class SkeletonDump:
    dump_dir: Path
    raw: dict[str, Any]
    systems: list[dict[str, Any]]
    measures: list[dict[str, Any]]
    meta: dict[str, Any]
    warnings: list[dict[str, Any]]
    wired: dict[str, bool] = field(default_factory=dict)
    pending: list[str] = field(default_factory=list)

    @property
    def marks(self) -> dict[str, Any]:
        return {
            "barlines": self.meta.get("barlines") or [],
            "repeat_counts": self.meta.get("repeat_counts") or [],
            "endings": self.meta.get("endings") or [],
            "multi_rests": self.meta.get("multi_rests") or [],
            "navigations": self.meta.get("navigations") or [],
        }


def _read_json(path: Path) -> Any:
    try:
        return json.loads(path.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError) as exc:
        raise DumpError(f"skeleton dump 读取失败: {path}: {exc}") from exc


def _as_list(value: Any) -> list[Any]:
    return value if isinstance(value, list) else []


def _as_dict(value: Any) -> dict[str, Any]:
    return value if isinstance(value, dict) else {}


def load_dump(dump_dir: Path) -> SkeletonDump | None:
    """读 <dump>/skeleton/skeleton.json；不存在返回 None。缺字段只记 pending。"""
    path = Path(dump_dir) / "skeleton.json"
    if not path.is_file():
        return None
    raw = _read_json(path)
    if not isinstance(raw, dict):
        raise DumpError(f"skeleton.json 顶层必须是 object: {path}")
    if raw.get("layer") not in (None, "skeleton"):
        raise DumpError(f"skeleton.json layer={raw.get('layer')!r} 不是 skeleton: {path}")

    systems = [system for system in _as_list(raw.get("systems")) if isinstance(system, dict)]
    measures = [measure for measure in _as_list(raw.get("measures")) if isinstance(measure, dict)]
    meta = _as_dict(raw.get("meta"))
    warnings = [warning for warning in _as_list(raw.get("warnings")) if isinstance(warning, dict)]

    raw_multi_rests = meta.get("multi_rests")
    wired = {
        "clef_key_time": (
            meta.get("clef") not in (None, "unknown")
            or meta.get("key") is not None
            or bool(_as_list(meta.get("time_signatures")))
            or bool(_as_list(meta.get("clef_changes")))
            or bool(_as_list(meta.get("key_changes")))
        ),
        "marks": any(bool(_as_list(meta.get(name))) for name in
                     ("barlines", "repeat_counts", "endings", "multi_rests", "navigations")),
        # 新 dump 即使没有多小节休止也会写 "multi_rests": []（字段已接线）；
        # 旧 dump 没有 meta，才判定为未接线。
        "multirest": (isinstance(raw_multi_rests, list)
                      or any(int(measure.get("multi_rest_count", 1) or 1) != 1
                             for measure in measures)),
        "printed": any(int(measure.get("printed", 0) or 0) != 0 for measure in measures),
        "header_clipped": any(bool(measure.get("header_clipped")) for measure in measures),
    }
    pending: list[str] = []
    if not wired["clef_key_time"]:
        pending.append(
            "clef_key_time_ok: dump meta 为默认值（clef=unknown/key=null/time_signatures=[]），"
            "C++ S4 未接线")
    if not wired["marks"]:
        pending.append(
            "structure_f1: dump meta.barlines/repeat_counts/endings/multi_rests/navigations 全空，"
            "C++ S3/S6 记号未接线")
    if not wired["multirest"]:
        pending.append(
            "multirest_exact: dump 所有 multi_rest_count=1，C++ S6 多小节休止未接线")
    if not wired["printed"]:
        pending.append(
            "printed_coverage: dump 所有 printed=0，C++ S5 印刷号链未接线（记录项，不硬门）")
    if not wired["header_clipped"]:
        pending.append(
            "crop_ok.header_clipped: C++ 未接 header 裁除（当前恒 false）；crop_ok 只校验非空/框合法")
    return SkeletonDump(dump_dir=Path(dump_dir), raw=raw, systems=systems, measures=measures,
                        meta=meta, warnings=warnings, wired=wired, pending=pending)


def _png_size(path: Path) -> tuple[int, int] | None:
    try:
        with path.open("rb") as stream:
            header = stream.read(26)
    except OSError:
        return None
    if len(header) < 26 or header[:8] != b"\x89PNG\r\n\x1a\n":
        return None
    width, height = struct.unpack(">II", header[16:24])
    return int(width), int(height)


def canonical_digest(dump_dir: Path) -> dict[str, Any]:
    """稳定 hash：skeleton.json 规范化 JSON + 全部裁片字节；用于 deterministic 门。"""
    dump_dir = Path(dump_dir)
    skeleton_path = dump_dir / "skeleton.json"
    if not skeleton_path.is_file():
        raise DumpError(f"skeleton.json 不存在: {skeleton_path}")
    raw = _read_json(skeleton_path)
    canonical = json.dumps(raw, sort_keys=True, separators=(",", ":"), ensure_ascii=False)
    digest = hashlib.sha256(canonical.encode("utf-8")).hexdigest()
    crops: list[tuple[str, str]] = []
    for crop in sorted(dump_dir.glob("measure_*.crop.png")):
        crops.append((crop.name, hashlib.sha256(crop.read_bytes()).hexdigest()))
    crops_digest = hashlib.sha256(
        "\n".join(f"{name}:{value}" for name, value in crops).encode("utf-8")).hexdigest()
    return {
        "skeleton_json_sha256": digest,
        "crops_sha256": crops_digest,
        "crop_count": len(crops),
        "combined_sha256": hashlib.sha256(
            f"{digest}\n{crops_digest}".encode()).hexdigest(),
    }


def _metric(status: str, *, gate: bool, actual: Any = None, expected: Any = None,
            detail: str = "", value: Any = None) -> dict[str, Any]:
    payload: dict[str, Any] = {"status": status, "gate": gate, "detail": detail}
    if actual is not None or expected is not None:
        payload["actual"] = actual
        payload["expected"] = expected
    if value is not None:
        payload["value"] = value
    return payload


def _measures_by_system(dump: SkeletonDump) -> dict[int, list[dict[str, Any]]]:
    grouped: dict[int, list[dict[str, Any]]] = {}
    for measure in sorted(dump.measures, key=lambda item: int(item.get("index", 0))):
        grouped.setdefault(int(measure.get("system", 0)), []).append(measure)
    return grouped


def _width(box: list[Any] | tuple[Any, ...] | None) -> int:
    if not isinstance(box, (list, tuple)) or len(box) != 4:
        return 0
    try:
        return max(0, int(box[2]) - int(box[0]))
    except (TypeError, ValueError):
        return 0


def _system_deg(dump: SkeletonDump) -> dict[int, float]:
    deg: dict[int, float] = {}
    for system in dump.systems:
        try:
            deg[int(system.get("index"))] = float(system.get("deg", 0.0) or 0.0)
        except (TypeError, ValueError):
            continue
    return deg


def system_cell_table(dump: SkeletonDump) -> list[dict[str, Any]]:
    """每系统实际格数 + 假格候选（宽度 < k*deg 的碎格）。"""
    grouped = _measures_by_system(dump)
    deg = _system_deg(dump)
    table: list[dict[str, Any]] = []
    for system in dump.systems:
        index = int(system.get("index", 0))
        measures = grouped.get(index, [])
        widths = [_width(measure.get("box")) for measure in measures]
        system_deg = deg.get(index) or (
            float(measures[0].get("deg", 0.0) or 0.0) if measures else 0.0)
        threshold = FALSE_CELL_DEG_RATIO * system_deg if system_deg > 0 else 0.0
        suspect = [
            {"measure_index": int(measure.get("index", 0)), "width": width}
            for measure, width in zip(measures, widths)
            if threshold > 0 and width < threshold
        ]
        table.append({
            "system": index,
            "page": int(system.get("page", 0)) + 1,
            "cells": len(measures),
            "widths": widths,
            "median_width": int(statistics.median(widths)) if widths else 0,
            "deg": round(system_deg, 2),
            "suspect_cells": suspect,
        })
    return table


def _scope_measures(dump: SkeletonDump, expected: dict[str, Any]) -> list[dict[str, Any]]:
    measures = sorted(dump.measures, key=lambda item: int(item.get("index", 0)))
    scope = expected_loader.truth_scope(expected)
    if scope.get("kind") == "full":
        return measures
    count = expected_loader.expected_scope_display_cells(expected)
    return measures[:count]


def _multirest_counts(measures: list[dict[str, Any]]) -> list[int]:
    return [int(measure.get("multi_rest_count", 1) or 1) for measure in measures]


def _check_crops(dump: SkeletonDump, pages: list[dict[str, Any]]) -> dict[str, Any]:
    page_dims: dict[int, tuple[int, int]] = {}
    for index, page in enumerate(pages):
        try:
            page_dims[index] = (int(page.get("width", 0)), int(page.get("height", 0)))
        except (TypeError, ValueError):
            continue
    problems: list[str] = []
    measures = sorted(dump.measures, key=lambda item: int(item.get("index", 0)))
    if not measures:
        return {"status": STATUS_FAIL, "gate": True, "detail": "dump 没有任何 measure",
                "measure_count": 0, "crop_count": 0, "problems": ["no_measures"]}
    indices = [int(measure.get("index", 0)) for measure in measures]
    if indices != list(range(1, len(measures) + 1)):
        problems.append(f"measure.index 不是 1..N 连续: {indices[:8]}...")
    crop_count = 0
    for measure in measures:
        index = int(measure.get("index", 0))
        crop_path = dump.dump_dir / f"measure_{index}.crop.png"
        if not crop_path.is_file():
            problems.append(f"measure {index}: 缺裁片 {crop_path.name}")
            continue
        size = _png_size(crop_path)
        if size is None or size[0] <= 0 or size[1] <= 0:
            problems.append(f"measure {index}: 裁片非空图校验失败")
            continue
        crop_count += 1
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
            continue
        page = int(measure.get("page", 0))
        dims = page_dims.get(page)
        if dims and (x0 < 0 or y0 < 0 or x1 > dims[0] or y1 > dims[1]):
            problems.append(f"measure {index}: box {box!r} 超出页 {page + 1} {dims}")
    status = STATUS_PASS if not problems else STATUS_FAIL
    detail = (f"measures={len(measures)} crops={crop_count} problems={len(problems)}"
              if not problems else "; ".join(problems[:6]))
    return {"status": status, "gate": True, "detail": detail,
            "measure_count": len(measures), "crop_count": crop_count,
            "problems": problems}


def _structure_f1(dump: SkeletonDump, expected: dict[str, Any]) -> dict[str, Any]:
    """P0 marks 逐项匹配（只 gate expected 里人工确认过的项）。

    - barlines：expected 只列人工核对过的 special barline（source=page）；plain `single`
      不逐项 gate；actual 只取 expected 出现过的 kind（未确认 kind 只记录不判失败）。
    - repeat_counts（xN）/ endings / navigations：expected 为 null 表示「不冻结、不进硬门」。
    - multi_rests：expected 来自 truth 换算；printed_range 单元按范围过滤。
    """
    if not dump.wired["marks"]:
        return _metric(STATUS_PENDING, gate=True,
                       detail="C++ meta 记号全空（S3/S6 未接线），structure_f1 无法计算")
    scope = expected_loader.truth_scope(expected)
    scoped = scope.get("kind") != "full"
    scope_cells = expected_loader.expected_scope_display_cells(expected) if scoped else 0
    printed_to = int(scope.get("printed_to") or scope_cells or 0) if scoped else 0

    def in_scope(index: int) -> bool:
        return not scoped or index <= scope_cells

    def in_printed_scope(printed: int) -> bool:
        return not scoped or printed <= printed_to

    expected_marks = expected.get("p0_marks") or {}
    marks = dump.marks
    tp = fp = fn = 0
    details: list[str] = []

    def accumulate(name: str, expected_set: set, actual_set: set) -> None:
        nonlocal tp, fp, fn
        matched = expected_set & actual_set
        tp += len(matched)
        fn += len(expected_set - matched)
        fp += len(actual_set - matched)
        if expected_set != actual_set:
            missing = sorted(expected_set - matched)
            extra = sorted(actual_set - matched)
            details.append(f"{name}: missing={missing[:8]} extra={extra[:8]}")

    expected_bars = expected_marks.get("barlines")
    if expected_bars is not None:
        expected_set = {(int(mark["display_index"]), str(mark["kind"]))
                        for mark in expected_bars if in_scope(int(mark["display_index"]))}
        confirmed_kinds = {kind for _, kind in expected_set}
        actual_set = {
            (int(mark.get("measure", -1)), str(mark.get("kind", "")))
            for mark in marks.get("barlines") or []
            if in_scope(int(mark.get("measure", -1)))
            and str(mark.get("kind", "")) in confirmed_kinds
        }
        accumulate("barlines", expected_set, actual_set)

    if expected_marks.get("repeat_counts") is not None:
        expected_set = {(int(mark.get("measure", -1)), int(mark.get("times", 0)))
                        for mark in expected_marks["repeat_counts"]
                        if in_scope(int(mark.get("measure", -1)))}
        actual_set = {(int(mark.get("measure", -1)), int(mark.get("times", 0)))
                      for mark in marks.get("repeat_counts") or []
                      if in_scope(int(mark.get("measure", -1)))}
        accumulate("repeat_counts", expected_set, actual_set)

    if expected_marks.get("endings") is not None:
        expected_set = {(int(mark.get("measure", -1)), int(mark.get("pass", 0)))
                        for mark in expected_marks["endings"]
                        if in_scope(int(mark.get("measure", -1)))}
        actual_set = {(int(mark.get("to_measure", mark.get("measure", -1))),
                       int(mark.get("pass", 0)))
                      for mark in marks.get("endings") or []
                      if in_scope(int(mark.get("to_measure", mark.get("measure", -1))))}
        accumulate("endings", expected_set, actual_set)

    if expected_marks.get("multi_rests") is not None:
        # C++ MultiRestMark.first_measure 是印刷号（P 语料实测 1/14/30…）；expected 按 printed 匹配。
        expected_set = {(int(mark.get("printed", -1)), int(mark.get("count", 0)))
                        for mark in expected_marks["multi_rests"]
                        if (not scoped or mark.get("truth_scope", True))
                        and in_printed_scope(int(mark.get("printed", -1)))}
        actual_set = {(int(mark.get("first_measure", -1)), int(mark.get("count", 0)))
                      for mark in marks.get("multi_rests") or []
                      if in_printed_scope(int(mark.get("first_measure", -1)))}
        accumulate("multi_rests", expected_set, actual_set)

    if expected_marks.get("navigations") is not None:
        expected_set = {(int(mark.get("measure", -1)), str(mark.get("kind", "")))
                        for mark in expected_marks["navigations"]}
        actual_set = {(int(mark.get("measure", -1)), str(mark.get("kind", "")))
                      for mark in marks.get("navigations") or []}
        accumulate("navigations", expected_set, actual_set)

    denominator = 2 * tp + fp + fn
    f1 = (2.0 * tp / denominator) if denominator else 1.0
    status = STATUS_PASS if (fp == 0 and fn == 0) else STATUS_FAIL
    detail = (f"tp={tp} fp={fp} fn={fn} f1={f1:.3f}" +
              ("; " + "; ".join(details[:4]) if details else ""))
    return _metric(status, gate=True, value=round(f1, 4), detail=detail)


def _clef_key_time_ok(dump: SkeletonDump, expected: dict[str, Any],
                      gate: bool = True) -> dict[str, Any]:
    if not dump.wired["clef_key_time"]:
        return _metric(STATUS_PENDING, gate=gate,
                       detail="dump meta 为默认值（S4 未接线），clef/key/time 无法校验")
    meta = expected_loader.expected_meta(expected)
    actual_meta = dump.meta
    problems: list[str] = []
    actual_clef = actual_meta.get("clef", "unknown")
    if actual_clef != meta.get("clef"):
        problems.append(f"clef actual={actual_clef} expected={meta.get('clef')}")
    expected_key = meta.get("key")
    actual_key = actual_meta.get("key")
    if expected_key is not None:
        if not isinstance(actual_key, dict):
            problems.append(f"key actual={actual_key!r} expected={expected_key}")
        elif (int(actual_key.get("fifths", 99)) != int(expected_key.get("fifths", 0))
              or bool(actual_key.get("major")) != bool(expected_key.get("major"))):
            problems.append(f"key actual={actual_key} expected={expected_key}")
    expected_times = meta.get("time_signatures") or []
    actual_times = actual_meta.get("time_signatures") or []
    if expected_times:
        if not actual_times:
            problems.append(f"time_signatures actual=[] expected={expected_times}")
        else:
            first_ok = (int(actual_times[0].get("beats", -1)) ==
                        int(expected_times[0].get("beats", -2)) and
                        int(actual_times[0].get("beat_type", -1)) ==
                        int(expected_times[0].get("beat_type", -2)))
            if not first_ok:
                problems.append(f"time_signatures actual={actual_times} expected={expected_times}")
            elif expected_loader.scope_is_full(expected) and len(actual_times) != len(expected_times):
                problems.append(f"time_signatures 数量 actual={len(actual_times)} "
                                f"expected={len(expected_times)}")
    status = STATUS_PASS if not problems else STATUS_FAIL
    if not gate:
        problems.append("（非 P class：clef/key/time 只记录，不进硬门）")
    return _metric(status, gate=gate,
                   detail="; ".join(problems) if problems else
                   f"clef={actual_clef} key={actual_key} time={actual_times[:1]}")


def _multirest_metric(dump: SkeletonDump, expected: dict[str, Any],
                      scope_measures: list[dict[str, Any]],
                      truth_source: Any) -> dict[str, Any]:
    expected_counts = [int(cell["multi_rest_count"])
                       for cell in expected_loader.derive_scope_cells(expected, truth_source)]
    actual_counts = _multirest_counts(scope_measures)
    if not dump.wired["multirest"]:
        detail = (f"dump 全部 multi_rest_count=1；expected scope counts 合计="
                  f"{sum(expected_counts)}（C++ S6 多小节休止未接线）")
        return _metric(STATUS_PENDING, gate=True, detail=detail)
    status = STATUS_PASS if actual_counts == expected_counts else STATUS_FAIL
    detail = (f"counts match（{len(expected_counts)} 格）" if status == STATUS_PASS else
              f"前 {min(len(actual_counts), len(expected_counts))} 格 "
              f"actual={actual_counts[:12]} expected={expected_counts[:12]}")
    return _metric(status, gate=True, actual=actual_counts, expected=expected_counts,
                   detail=detail)


def _printed_metric(dump: SkeletonDump, expected: dict[str, Any],
                    scope_measures: list[dict[str, Any]],
                    truth_source: Any) -> dict[str, Any]:
    printed = [int(measure.get("printed", 0) or 0) for measure in scope_measures]
    coverage = (sum(1 for value in printed if value != 0) / len(printed)) if printed else 0.0
    expected_printed = [int(cell["printed"])
                        for cell in expected_loader.derive_scope_cells(expected, truth_source)]
    if dump.wired["printed"]:
        narrowed = expected_printed[:len(printed)]
        matched = sum(1 for actual, wanted in zip(printed, narrowed) if actual == wanted)
        status = STATUS_PASS if matched == len(narrowed) else STATUS_FAIL
        return _metric(status, gate=False, value=round(coverage, 4),
                       actual=f"{matched}/{len(narrowed)}", expected="printed==truth",
                       detail=f"printed_coverage={coverage:.3f}；C++ 印刷号链记录项（不硬门）")
    return _metric(STATUS_PENDING, gate=False, value=round(coverage, 4),
                   detail=f"printed_coverage={coverage:.3f}；C++ S5 未接线（记录项，不硬门）")


def _deterministic(dump: SkeletonDump, second_dump_dir: Path | None,
                   enabled: bool) -> dict[str, Any]:
    first = canonical_digest(dump.dump_dir)
    if not enabled:
        return _metric(STATUS_PENDING, gate=True, value=first,
                       detail="--no-deterministic：跳过第二跑 hash 对比")
    if second_dump_dir is None:
        return _metric(STATUS_PENDING, gate=True, value=first,
                       detail="没有第二跑 dump（工具未跑两跑）")
    second = canonical_digest(second_dump_dir)
    if first["combined_sha256"] == second["combined_sha256"]:
        return _metric(STATUS_PASS, gate=True, value=first,
                       detail=f"两跑 hash 一致 combined={first['combined_sha256'][:16]}…")
    return _metric(STATUS_FAIL, gate=True, actual=second, expected=first,
                   detail=f"两跑 hash 不一致: run1={first['combined_sha256'][:16]}… "
                          f"run2={second['combined_sha256'][:16]}…")


def _fatal_free(dump: SkeletonDump, exit_code: int, events: list[dict[str, Any]]) -> dict[str, Any]:
    errors = [event for event in events if event.get("event") == "run.failed"]
    problems: list[str] = []
    if exit_code != 0:
        problems.append(f"CLI exit={exit_code}")
    if errors:
        codes = [str((event.get("data") or {}).get("code")) for event in errors]
        problems.append(f"run.failed {codes}")
    if not dump.measures:
        problems.append("measures=0")
    if not dump.systems:
        problems.append("systems=0")
    status = STATUS_PASS if not problems else STATUS_FAIL
    detail = "无 E_SKELETON_FAILED/崩溃" if status == STATUS_PASS else "; ".join(problems)
    return _metric(status, gate=True, actual=exit_code, expected=0, detail=detail)


def evaluate_skeleton(expected: dict[str, Any], *,
                      truth_source: Any,
                      dump: SkeletonDump,
                      second_dump_dir: Path | None,
                      deterministic_enabled: bool,
                      exit_code: int,
                      events: list[dict[str, Any]],
                      pages: list[dict[str, Any]]) -> dict[str, Any]:
    """计算 plan §6.3 指标与门；返回 {metrics, failures, pending, status, ...}。"""
    scope = expected_loader.truth_scope(expected)
    is_p_class = str(expected.get("class", "P")) == "P"
    scope_measures = _scope_measures(dump, expected)
    actual_sum = sum(_multirest_counts(scope_measures))
    expected_sum = expected_loader.expected_measure_sum(expected)
    actual_cells = len(scope_measures)
    scope_kind = scope.get("kind")
    if scope_kind == "full":
        count_detail = (f"scope=full cells={actual_cells} "
                        f"sum(multi_rest_count)={actual_sum} expected={expected_sum}")
    else:
        count_detail = (f"scope=printed {scope.get('printed_from')}–"
                        f"{scope.get('printed_to')} cells={actual_cells} "
                        f"sum={actual_sum} expected={expected_sum}")
    measure_count_status = STATUS_PASS if actual_sum == expected_sum else STATUS_FAIL
    metrics: dict[str, dict[str, Any]] = {
        "measure_count": _metric(measure_count_status, gate=True,
                                 actual=actual_sum, expected=expected_sum,
                                 detail=count_detail),
    }

    expected_systems = expected_loader.expected_systems(expected)
    if not expected_systems:
        pending_count_detail = ("expected 图面布局未冻结（pages/systems=null，等人工逐系统表）；"
                                "system_count 只记录 dump 值")
        metrics["system_count"] = _metric(
            STATUS_PENDING, gate=False, actual=len(dump.systems), expected=None,
            detail=f"dump systems={len(dump.systems)}；{pending_count_detail}")
        metrics["system_cells"] = _metric(
            STATUS_PENDING, gate=False,
            actual=[int(system["cells"]) for system in system_cell_table(dump)],
            expected=None,
            detail=f"{pending_count_detail}（dump 格数合计={len(dump.measures)}）")
        mismatches: list[dict[str, Any]] = []
        table = system_cell_table(dump)
    else:
        metrics["system_count"] = _metric(
            STATUS_PASS if len(dump.systems) == len(expected_systems) else STATUS_FAIL,
            gate=False, actual=len(dump.systems), expected=len(expected_systems),
            detail=f"dump systems={len(dump.systems)} expected={len(expected_systems)}（记录项）")
        table = system_cell_table(dump)
        mismatches = []
        for actual_system, expected_system in zip(table, expected_systems):
            actual_count = int(actual_system["cells"])
            expected_count = int(expected_system["display_cells"])
            if actual_count != expected_count:
                delta = actual_count - expected_count
                mismatches.append({
                    "system": int(actual_system["system"]),
                    "page": int(actual_system["page"]),
                    "actual": actual_count,
                    "expected": expected_count,
                    "delta": delta,
                    "kind": "over_cut" if delta > 0 else "under_cut",
                    "suspect_cells": actual_system["suspect_cells"],
                })
        metrics["system_cells"] = _metric(
            STATUS_PASS if not mismatches else STATUS_FAIL, gate=False,
            actual=[int(system["cells"]) for system in table],
            expected=[int(system["display_cells"]) for system in expected_systems],
            detail=(f"逐系统格数一致（{len(table)} 系统）" if not mismatches else
                    f"{len(mismatches)} 个系统格数不符: " + ", ".join(
                        f"sys{item['system']} {item['actual']}vs{item['expected']}"
                        f"({item['delta']:+d})" for item in mismatches[:8])))

    metrics["structure_f1"] = _structure_f1(dump, expected)
    metrics["clef_key_time_ok"] = _clef_key_time_ok(dump, expected, gate=is_p_class)
    metrics["multirest_exact"] = _multirest_metric(dump, expected, scope_measures, truth_source)
    metrics["crop_ok"] = _check_crops(dump, pages)
    metrics["deterministic"] = _deterministic(dump, second_dump_dir, deterministic_enabled)
    metrics["fatal_free"] = _fatal_free(dump, exit_code, events)
    metrics["printed_coverage"] = _printed_metric(dump, expected, scope_measures, truth_source)

    # 整页记录项（不进硬门）：printed_range 单元的 truth 只覆盖一段，整页差异只记录。
    full_page = expected_loader.expected_full_page(expected)
    layout_systems = expected_loader.expected_systems(expected)
    if not layout_systems and scope_kind == "full":
        # 图面布局未冻结时，整页格数目标仍可由 truth 语义给出（显示格总数）。
        full_cells_expected = expected_loader.expected_scope_display_cells(expected)
        full_sum_expected = expected_sum
    elif scope_kind == "full":
        full_cells_expected = (sum(int(system["display_cells"]) for system in layout_systems)
                               if layout_systems else full_page.get("display_cells"))
        full_sum_expected = expected_sum
    else:
        full_cells_expected = full_page.get("display_cells")
        full_sum_expected = full_page.get("sum_multi_rest", full_page.get("measure_sum"))
    full_cells_actual = len(dump.measures)
    full_sum_actual = sum(_multirest_counts(dump.measures))
    metrics["full_page_display_cells"] = _metric(
        STATUS_PASS if full_cells_actual == full_cells_expected else STATUS_FAIL, gate=False,
        actual=full_cells_actual, expected=full_cells_expected,
        detail=f"整页显示格 dump={full_cells_actual} expected={full_cells_expected}（记录项）")
    metrics["full_page_measure_sum"] = _metric(
        STATUS_PASS if full_sum_actual == full_sum_expected else STATUS_FAIL, gate=False,
        actual=full_sum_actual, expected=full_sum_expected,
        detail=f"整页 sum(multi_rest_count) dump={full_sum_actual} "
               f"expected={full_sum_expected}（记录项，不进硬门）")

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

    false_cells = [
        {"system": mismatch["system"], "measure_index": cell["measure_index"],
         "width": cell["width"]}
        for mismatch in mismatches
        for cell in mismatch["suspect_cells"]
    ]
    return {
        "status": status,
        "metrics": metrics,
        "failures": failures,
        "pending": pending + list(dump.pending),
        "system_cells": table,
        "system_cell_mismatches": mismatches,
        "false_cells": false_cells,
        "printed_coverage": metrics["printed_coverage"].get("value", 0.0),
        "marks": {
            "barlines": len(dump.marks.get("barlines") or []),
            "repeat_counts": len(dump.marks.get("repeat_counts") or []),
            "endings": len(dump.marks.get("endings") or []),
            "multi_rests": len(dump.marks.get("multi_rests") or []),
            "navigations": len(dump.marks.get("navigations") or []),
        },
        "wired": dict(dump.wired),
        "pages": len(pages) if pages else len({int(system.get("page", 0)) for system in dump.systems}),
        "systems": len(dump.systems),
        "measures": len(dump.measures),
    }


__all__ = [
    "GATE_METRICS",
    "DumpError",
    "SkeletonDump",
    "canonical_digest",
    "evaluate_skeleton",
    "load_dump",
    "system_cell_table",
]
