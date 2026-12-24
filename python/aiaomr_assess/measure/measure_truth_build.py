"""expected measure 构造（从 measure_truth.py 拆出）。"""
from __future__ import annotations

from pathlib import Path
from typing import Any

from ..truth import truth as structure_truth
from .measure_truth_load import (
    LAYER,
    ROOT,
    MeasureTruth,
    MeasureTruthError,
    load_measure_truth,
    resolve_truth_path,
)


def build_expected_cells(measure_truth: MeasureTruth,
                         skeleton_expected: dict[str, Any],
                         structure: structure_truth.TruthSource | None = None) -> list[dict[str, Any]]:
    """按 skeleton expected 的 display_model/truth_scope 生成 measure 期望显示格。

    - 多小节休止格（multi_rest_count>1）：beats=[]（M3 只返回空 beats，M4 展开）；
    - 其余格：beats 取自对应 truth 小节；
    - old_man 只取 truth_scope=印刷 1–38 的 17 格。
    """
    if structure is None:
        if Path(measure_truth.path).suffix.lower() != ".gp":
            raise structure_truth.TruthError(
                "build_expected_cells 需要显式 structure truth（measure truth 不是 .gp）")
        structure = structure_truth.load_truth(ROOT / measure_truth.path)
    display_model = skeleton_expected.get("display_model") or {}
    truth_scope = skeleton_expected.get("truth_scope") or {}
    display_cells = structure_truth.build_display_cells(structure, display_model)
    scoped = structure_truth.scoped_cells(display_cells, truth_scope)
    cells: list[dict[str, Any]] = []
    for cell in scoped:
        first, last = cell["source_measures"]
        multi_rest_count = int(cell["multi_rest_count"])
        if multi_rest_count > 1:
            source_measure = measure_truth.measure(first)
            beats: list[dict[str, Any]] = []
            time_signature = dict(source_measure["time_signature"]) if source_measure else None
            bar_ticks = int(source_measure["bar_ticks"]) if source_measure else None
        else:
            source_measure = measure_truth.measure(first)
            if source_measure is None:
                raise MeasureTruthError(
                    f"display cell {cell['index']} 的来源小节 {first} 超出 truth 范围")
            beats = [dict(beat, notes=[dict(note) for note in beat.get("notes") or []])
                     for beat in source_measure["beats"]]
            time_signature = dict(source_measure["time_signature"])
            bar_ticks = int(source_measure["bar_ticks"])
        cells.append({
            "index": int(cell["index"]),
            "printed": int(cell["printed"]),
            "multi_rest_count": multi_rest_count,
            "source_measures": [int(first), int(last)],
            "time_signature": time_signature,
            "bar_ticks": bar_ticks,
            "beats": beats,
        })
    return cells


def build_measure_expected(unit: str, unit_path: Path,
                           skeleton_expected: dict[str, Any]) -> dict[str, Any]:
    """从 measure truth（`.gp` 或用户 JSON）+ skeleton expected 生成 expected/measure.json。

    - measure 音符/连音以 manifest.truth 声明的文件为准（hanabi 用手写 JSON：视频谱面真值）；
    - 显示格结构（小节数/多小节压缩/印刷号）取 skeleton expected 的 structure truth
      （`truth/<unit>.gp`）；JSON measure truth 单元与 actual truth 单元都如此。
    """
    truth_path = resolve_truth_path(unit_path)
    if not truth_path.is_file():
        raise MeasureTruthError(f"measure truth 缺失: {truth_path}")
    measure_truth = load_measure_truth(truth_path)
    structure_rel = (skeleton_expected.get("truth") or {}).get("path") or f"truth/{unit}.gp"
    structure_path = unit_path / structure_rel
    if not structure_path.is_file():
        raise MeasureTruthError(
            f"{unit}: 缺结构 truth {structure_rel}（显示格结构需要）")
    structure = structure_truth.load_truth(structure_path)
    cells = build_expected_cells(measure_truth, skeleton_expected, structure)
    scope = skeleton_expected.get("truth_scope") or {}
    note_count = measure_truth.note_count_in_scope(cells)
    expanded = sum(int(cell["multi_rest_count"]) for cell in cells)
    existing_expected = unit_path / "expected" / "measure.json"
    existing_gated: bool | None = None
    existing_conflicts: dict[str, Any] | None = None
    if existing_expected.is_file():
        try:
            import json

            existing_payload = json.loads(
                existing_expected.read_text(encoding="utf-8"))
            existing_gated = existing_payload.get("gated")
            existing_conflicts = existing_payload.get("truth_conflicts")
        except (OSError, ValueError, json.JSONDecodeError):  # 旧文件损坏时回退默认
            existing_gated = None
    gated_default = str(skeleton_expected.get("class", "P")) == "P"
    gated = bool(existing_gated) if existing_gated is not None else gated_default
    record_only = not gated
    pending: list[str] = []
    if record_only:
        pending.append("record-only：measure 指标只记录，不参与硬门（crop/deterministic/fatal_free 除外）")
    if measure_truth.multi_voice_measures:
        pending.append(
            "truth 有多声部小节（M3 计划要求三连音/多声部 abstain）：" +
            str(measure_truth.multi_voice_measures[:10]))
    if measure_truth.tie_in_total:
        pending.append(
            f"truth 有 {measure_truth.tie_in_total} 个 tie 延续音："
            "TAB 以 (n) 括号印出，预期检测为 tied 块（记录项 tab_tie_notes）")
    if measure_truth.slide_notes_total:
        pending.append(
            f"truth 有 {measure_truth.slide_notes_total} 个带 slide 的音："
            "TAB 斜线检测已接入（P 单元按 tab_slide_notes 硬门核对 expected slides；"
            "V truth 无滑音数据，只记录）")
    if measure_truth.hammer_notes_total:
        pending.append(
            f"truth 有 {measure_truth.hammer_notes_total} 个 hammer 音：检测尚未接入（记录）")
    if measure_truth.bar_mismatches:
        pending.append(f"truth 有 {len(measure_truth.bar_mismatches)} 个小节时值不自洽："
                       + str([item["measure"] for item in measure_truth.bar_mismatches[:8]]))
    full_page = skeleton_expected.get("full_page") or {}
    return {
        "schema_version": 2,
        "layer": LAYER,
        "unit": unit,
        "class": skeleton_expected.get("class", "P"),
        "expected_version": 1,
        "frozen_at": "2026-11-17",
        "gated": gated,
        "record_only": record_only,
        "truth_conflicts": existing_conflicts,
        "ticks_per_beat": measure_truth.ticks_per_beat,
        "truth": {
            "path": truth_path.relative_to(unit_path).as_posix(),
            "truth_measures": len(measure_truth.measures),
            "string_count": measure_truth.string_count,
            "notes_total": measure_truth.notes_total,
            "rest_beats": measure_truth.rest_beats,
            "tie_in_total": measure_truth.tie_in_total,
            "slide_notes_total": measure_truth.slide_notes_total,
            "hammer_notes_total": measure_truth.hammer_notes_total,
            "duration_histogram": dict(sorted(measure_truth.duration_histogram.items())),
            "bar_mismatches": [dict(item) for item in measure_truth.bar_mismatches],
        },
        "truth_scope": {
            "kind": scope.get("kind"),
            "printed_from": scope.get("printed_from"),
            "printed_to": scope.get("printed_to"),
            "display_cells": int(scope.get("display_cells", len(cells))),
            "sum_multi_rest": int(scope.get("sum_multi_rest", expanded)),
            "note_count": note_count,
        },
        "display_model": skeleton_expected.get("display_model"),
        "full_page": {
            "display_cells": full_page.get("display_cells"),
            "sum_multi_rest": full_page.get("sum_multi_rest"),
            "note_count": measure_truth.notes_total,
            "record_note": "整页超出 truth_scope 的部分不生成 expected cells；只记录 truth 覆盖面",
        },
        "cells": cells,
        "pending": pending,
        "notes": (
            f"tick 基准 ticks_per_beat={measure_truth.ticks_per_beat}（quarter）；弦号 1=最低音弦（TAB）。"
            f"truth 共 {len(measure_truth.measures)} 小节 / {measure_truth.notes_total} 音 / "
            f"{measure_truth.rest_beats} 个休止 beat；expected cells={len(cells)}、"
            f"展开小节={expanded}、scope 内音数={note_count}。" +
            ("" if not record_only else "本单元 class!=P：只记录，不硬门（crop/deterministic/fatal_free 除外）。")),
    }
