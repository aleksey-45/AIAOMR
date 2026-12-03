"""骨架层指标工具（从 skeleton.py 拆出）。"""
from __future__ import annotations

from pathlib import Path
from typing import Any

from ..core import expected as expected_loader
from .skeleton_dump import (
    STATUS_FAIL,
    STATUS_PASS,
    STATUS_PENDING,
    SkeletonDump,
    _metric,
    _png_size,
    canonical_digest,
)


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
