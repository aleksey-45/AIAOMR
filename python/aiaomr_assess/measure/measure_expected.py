"""expected/measure.json：measure 层冻结的语义期望（硬门）+ 与 truth 对账。

设计约束（docs/archive/plan/20261117measure_plan.md §6.2）：

- 只存语义：每个显示格的 beats（tick/duration_ticks/rest/notes[string,fret,tie_in,tie_out,
  可选 slides/hammer]；可选 nominal `duration` 供 rest kind 派生，旧 expected 可缺省）、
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
        # 旧 expected 无 nominal duration 时允许缺省（rest 指标回退 ticks）；
        # expected 若已带 duration，则必须与 truth 一致。
        if left.get("duration") is not None and right.get("duration") is not None \
                and int(left["duration"]) != int(right["duration"]):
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
                              measure_truth: measure_truth_loader.MeasureTruth) -> list[str]:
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
    _check(int(expected["truth"].get("truth_measures", -1)) == len(measure_truth.measures),
           f"truth.truth_measures={expected['truth'].get('truth_measures')} 与 "
           f"{len(measure_truth.measures)} 不一致", errors)
    # 新冻结的 expected 带 truth_sha256；旧 expected 无此字段时保持兼容，不强行补。
    if "truth_sha256" in expected:
        declared_sha = expected.get("truth_sha256")
        _check(isinstance(declared_sha, str) and len(declared_sha) == 64
               and all(ch in "0123456789abcdef" for ch in declared_sha),
               f"truth_sha256={declared_sha!r} 必须是 64 位小写 hex", errors)
        _check(declared_sha == measure_truth.sha256,
               f"truth_sha256 与 truth 文件不一致（expected={declared_sha!r} "
               f"actual={measure_truth.sha256!r}；truth 变更后需重新冻结）", errors)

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
    return errors


def expected_cells(expected: dict[str, Any]) -> list[dict[str, Any]]:
    return list(expected.get("cells") or [])


def record_only(expected: dict[str, Any]) -> bool:
    return bool(expected.get("record_only"))


__all__ = [
    "LAYER",
    "MeasureExpectedError",
    "expected_cells",
    "expected_measure_path",
    "load_measure_expected",
    "record_only",
    "validate_measure_expected",
]
