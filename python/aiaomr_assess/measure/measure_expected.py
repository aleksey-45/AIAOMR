"""expected/measure.json：measure 层冻结的语义期望（硬门）+ 与 GP5 truth 对账。

设计约束（docs/archive/plan/20261117measure_plan.md §6.2）：

- 只存语义：每个显示格的 beats（tick/duration_ticks/rest/notes[string,fret,tie_in,tie_out,
  可选 slides/hammer]）、
  `truth_scope`/`sum(multi_rest_count)`、ticks_per_beat；不存像素框。
- 多小节休止格（`multi_rest_count>1`）按计划 §4.4：M3 只返回空 beats，展开由 M4 负责 →
  expected 里该格 `beats: []`，展开小节数记在 `multi_rest_count`。
- old_man_and_sea 的 truth 只覆盖印刷 1–38（skeleton 的 truth_scope）→ expected cells 只取 17 格。
- V/hanabi 显式 `gated: true`（truth 门）；无 truth 的 V 单元不建 expected，只 smoke。
  非 gated 单元才标 `record_only: true`。
"""
from __future__ import annotations

import json
from pathlib import Path
from typing import Any

from ..truth import truth as structure_truth
from . import measure_truth as measure_truth_loader

SCHEMA_VERSION = 2
LAYER = "measure"


class MeasureExpectedError(RuntimeError):
    """expected/measure.json 缺失/格式错误/与 truth 对账失败（数据错误，退出码 2）。"""


def expected_measure_path(unit_path: Path) -> Path:
    return unit_path / "expected" / "measure.json"


def load_measure_expected(unit_path: Path) -> dict[str, Any] | None:
    path = expected_measure_path(unit_path)
    if not path.is_file():
        return None
    try:
        data = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError) as exc:
        raise MeasureExpectedError(f"expected/measure 读取失败: {path}: {exc}") from exc
    if not isinstance(data, dict):
        raise MeasureExpectedError(f"expected/measure 顶层必须是 object: {path}")
    if data.get("schema_version") != SCHEMA_VERSION:
        raise MeasureExpectedError(
            f"expected/measure schema_version={data.get('schema_version')!r} 不是 "
            f"{SCHEMA_VERSION}: {path}")
    if data.get("layer") != LAYER:
        raise MeasureExpectedError(f"expected/measure layer={data.get('layer')!r} 不是 {LAYER}: {path}")
    for key in ("unit", "class", "truth", "truth_scope", "ticks_per_beat", "cells"):
        if key not in data:
            raise MeasureExpectedError(f"expected/measure 缺字段 {key}: {path}")
    return data


def _check(condition: bool, message: str, errors: list[str]) -> None:
    if not condition:
        errors.append(message)


def _beats_equal(actual: list[dict[str, Any]], expected: list[dict[str, Any]]) -> bool:
    if len(actual) != len(expected):
        return False
    for left, right in zip(actual, expected):
        if int(left.get("tick", -1)) != int(right.get("tick", -2)):
            return False
        if int(left.get("duration_ticks", -1)) != int(right.get("duration_ticks", -2)):
            return False
        if bool(left.get("rest")) != bool(right.get("rest")):
            return False
        left_notes = [
            (int(note.get("string", -1)), int(note.get("fret", -1)),
             bool(note.get("tie_in")), bool(note.get("tie_out")),
             tuple(note.get("slides") or []), bool(note.get("hammer")))
            for note in left.get("notes") or []
        ]
        right_notes = [
            (int(note.get("string", -1)), int(note.get("fret", -1)),
             bool(note.get("tie_in")), bool(note.get("tie_out")),
             tuple(note.get("slides") or []), bool(note.get("hammer")))
            for note in right.get("notes") or []
        ]
        if left_notes != right_notes:
            return False
    return True


def validate_measure_expected(expected: dict[str, Any],
                              measure_truth: measure_truth_loader.MeasureTruth,
                              structure: structure_truth.TruthSource | None = None) -> list[str]:
    errors: list[str] = []
    scope = expected.get("truth_scope") or {}
    cells = expected.get("cells") or []

    _check(int(expected.get("ticks_per_beat", -1)) == measure_truth.ticks_per_beat,
           f"ticks_per_beat={expected.get('ticks_per_beat')} 与 truth 口径 "
           f"{measure_truth.ticks_per_beat} 不一致", errors)

    expected_truth_path = Path(str(expected["truth"].get("path", "")))
    actual_truth_path = Path(measure_truth.path)
    _check(expected_truth_path.parts[-2:] == actual_truth_path.parts[-2:],
           f"truth.path={expected['truth'].get('path')!r} 与实际 {measure_truth.path!r} 不一致",
           errors)
    _check(int(expected["truth"].get("gp5_measures", -1)) == len(measure_truth.measures),
           f"truth.gp5_measures={expected['truth'].get('gp5_measures')} 与 "
           f"{len(measure_truth.measures)} 不一致", errors)

    _check(bool(cells), "cells 不能为空", errors)
    _check([int(cell.get("index", 0)) for cell in cells] == list(range(1, len(cells) + 1)),
           "cells.index 必须 1..N 连续", errors)
    expanded = 0
    previous_last = 0
    for cell in cells:
        source = cell.get("source_measures") or [0, 0]
        first, last = int(source[0]), int(source[1])
        count = int(cell.get("multi_rest_count", 0))
        expanded += count
        _check(count >= 1, f"cell {cell.get('index')}: multi_rest_count={count} 非法", errors)
        _check(last - first + 1 == count,
               f"cell {cell.get('index')}: source_measures={source} 与 count={count} 不一致", errors)
        _check(first == previous_last + 1,
               f"cell {cell.get('index')}: source_measures 不连续（first={first} "
               f"上一格 last={previous_last}）", errors)
        previous_last = last
        measure = measure_truth.measure(first)
        if measure is None:
            errors.append(f"cell {cell.get('index')}: 来源小节 {first} 超出 truth 范围")
            continue
        beats = cell.get("beats") or []
        if count > 1:
            _check(beats == [],
                   f"cell {cell.get('index')}: multi_rest_count={count} 应 beats=[]（M3 不展开）",
                   errors)
        else:
            _check(_beats_equal(measure["beats"], beats),
                   f"cell {cell.get('index')} (m{first}): beats 与 truth 不一致"
                   f"（truth {len(measure['beats'])} beat / expected {len(beats)} beat）", errors)
        _check(int(cell.get("bar_ticks", -1)) == int(measure["bar_ticks"]),
               f"cell {cell.get('index')}: bar_ticks={cell.get('bar_ticks')} 与 truth "
               f"{measure['bar_ticks']} 不一致", errors)
        _check((cell.get("time_signature") or {}) == measure["time_signature"],
               f"cell {cell.get('index')}: time_signature 与 truth 不一致", errors)

    display_cells = int(scope.get("display_cells", -1))
    sum_multi_rest = int(scope.get("sum_multi_rest", -1))
    _check(display_cells == len(cells),
           f"truth_scope.display_cells={display_cells} 与 cells 数 {len(cells)} 不一致", errors)
    _check(sum_multi_rest == expanded,
           f"truth_scope.sum_multi_rest={sum_multi_rest} 与 cells 展开 {expanded} 不一致", errors)
    note_count = sum(
        len(note)
        for cell in cells
        for beat in cell.get("beats") or []
        for note in [beat.get("notes") or []])
    _check(int(scope.get("note_count", -1)) == note_count,
           f"truth_scope.note_count={scope.get('note_count')} 与 cells 音数 {note_count} 不一致",
           errors)
    # gated=true 表示该单元参加 truth 硬门（默认仅 P；V/hanabi 经用户要求也可 gated）。
    gated = bool(expected.get("gated", str(expected.get("class")) == "P"))
    _check(bool(expected.get("record_only")) == (not gated),
           "record_only 必须等于 not gated（gated 默认仅 P；V 单元可显式 gated=true）", errors)
    pending = expected.get("pending")
    _check(isinstance(pending, list) and all(isinstance(item, str) for item in pending),
           "pending 必须是字符串列表", errors)
    conflicts = expected.get("truth_conflicts")
    if conflicts is not None:
        _check(isinstance(conflicts, dict), "truth_conflicts 必须是对象", errors)
        if isinstance(conflicts, dict):
            cells_conf = conflicts.get("cells")
            _check(isinstance(cells_conf, list) and
                   all(isinstance(item, int) for item in cells_conf),
                   "truth_conflicts.cells 必须是 int 列表", errors)
            if isinstance(cells_conf, list):
                cell_indexes = {int(cell.get("index", 0)) for cell in cells}
                _check(all(int(item) in cell_indexes for item in cells_conf),
                       "truth_conflicts.cells 必须都存在于 expected cells", errors)
            _check(isinstance(conflicts.get("reason"), str) and bool(conflicts.get("reason")),
                   "truth_conflicts.reason 不能为空（要说明 page/truth 冲突证据）", errors)
            excluded = conflicts.get("excluded_from")
            _check(isinstance(excluded, list) and all(isinstance(item, str) for item in excluded),
                   "truth_conflicts.excluded_from 必须是字符串列表", errors)
    del structure  # display_model 已在 skeleton expected 校验；这里不重复像素/结构校验
    return errors


def expected_cells(expected: dict[str, Any]) -> list[dict[str, Any]]:
    return list(expected.get("cells") or [])


def scope_display_cells(expected: dict[str, Any]) -> int:
    return int((expected.get("truth_scope") or {}).get("display_cells", 0))


def expected_expanded_sum(expected: dict[str, Any]) -> int:
    return int((expected.get("truth_scope") or {}).get("sum_multi_rest", 0))


def expected_note_count(expected: dict[str, Any]) -> int:
    return int((expected.get("truth_scope") or {}).get("note_count", 0))


def expected_ticks_per_beat(expected: dict[str, Any]) -> int:
    return int(expected.get("ticks_per_beat", measure_truth_loader.TICKS_PER_BEAT))


def record_only(expected: dict[str, Any]) -> bool:
    return bool(expected.get("record_only"))


def expected_note_set(expected: dict[str, Any]) -> set[tuple[int, int, int, int]]:
    """(cell_index, tick, string, fret)：note_f1 的匹配键。"""
    notes: set[tuple[int, int, int, int]] = set()
    for cell in expected_cells(expected):
        cell_index = int(cell.get("index", 0))
        for beat in cell.get("beats") or []:
            tick = int(beat.get("tick", 0))
            for note in beat.get("notes") or []:
                notes.add((cell_index, tick, int(note.get("string", 0)),
                           int(note.get("fret", 0))))
    return notes


def expected_onset_set(expected: dict[str, Any]) -> set[tuple[int, int]]:
    """(cell_index, tick)：onset_f1 的匹配键（忽略时值/弦/品）。"""
    onsets: set[tuple[int, int]] = set()
    for cell in expected_cells(expected):
        cell_index = int(cell.get("index", 0))
        for beat in cell.get("beats") or []:
            onsets.add((cell_index, int(beat.get("tick", 0))))
    return onsets


def expected_bar_ticks(expected: dict[str, Any]) -> dict[int, int]:
    bars: dict[int, int] = {}
    for cell in expected_cells(expected):
        if int(cell.get("multi_rest_count", 1)) > 1:
            continue
        bars[int(cell.get("index", 0))] = int(cell.get("bar_ticks", 0))
    return bars


__all__ = [
    "LAYER",
    "MeasureExpectedError",
    "expected_bar_ticks",
    "expected_cells",
    "expected_expanded_sum",
    "expected_measure_path",
    "expected_note_count",
    "expected_note_set",
    "expected_onset_set",
    "expected_ticks_per_beat",
    "load_measure_expected",
    "record_only",
    "scope_display_cells",
    "validate_measure_expected",
]
