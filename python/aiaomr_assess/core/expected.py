"""expected/skeleton.json：骨架层冻结的语义期望（硬门）+ 真值交叉校验。

设计约束（docs/archive/plan/20261116skeleton_plan.md §6.2）：

- 只存语义结构：每页 systems 数、每系统显示格数、printed 序列、P0 marks、
  `sum(multi_rest_count)`、meta(clef/key/time)、truth_scope、notes/reason；
- 不存像素框（几何放 expected/skeleton_layout.json，诊断用，不进硬门）；
- 不确定处标 null + reason，不伪造（例如 barline 视觉种类 GP5 不编码 → null）。

显示格映射由 truth loader 按 `display_model` 重建，本模块负责把 expected 与 truth
对账：数量、printed 序列、多小节休止、拍号/调号必须能解释；对不上就是 expected 数据错误。
"""
from __future__ import annotations

import json
from pathlib import Path
from typing import Any

from ..truth import truth as truth_loader

SCHEMA_VERSION = 1
LAYER = "skeleton"


class ExpectedError(RuntimeError):
    """expected 文件缺失/格式错误/与 truth 对账失败（数据错误，退出码 2）。"""


def expected_path(unit_path: Path) -> Path:
    return unit_path / "expected" / "skeleton.json"


def load_expected(unit_path: Path) -> dict[str, Any] | None:
    """读 expected/skeleton.json；不存在返回 None（单元只做 smoke）。"""
    path = expected_path(unit_path)
    if not path.is_file():
        return None
    try:
        data = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError) as exc:
        raise ExpectedError(f"expected 读取失败: {path}: {exc}") from exc
    if not isinstance(data, dict):
        raise ExpectedError(f"expected 顶层必须是 object: {path}")
    if data.get("schema_version") != SCHEMA_VERSION:
        raise ExpectedError(
            f"expected schema_version={data.get('schema_version')!r} 不是 {SCHEMA_VERSION}: {path}")
    if data.get("layer") != LAYER:
        raise ExpectedError(f"expected layer={data.get('layer')!r} 不是 {LAYER}: {path}")
    required = ("unit", "class", "truth", "truth_scope", "display_model", "p0_marks", "meta")
    if not data.get("layout_pending"):
        required += ("pages", "systems")
    for key in required:
        if key not in data:
            raise ExpectedError(f"expected 缺字段 {key}: {path}")
    return data


def layout_pending(expected: dict[str, Any]) -> bool:
    """系统/每系统格数的图面布局是否尚未人工冻结（truth 语义已冻结）。"""
    return bool(expected.get("layout_pending"))


def _check(condition: bool, message: str, errors: list[str]) -> None:
    if not condition:
        errors.append(message)


def _system_cell_counts(expected: dict[str, Any]) -> list[int]:
    return [int(system["display_cells"]) for system in expected.get("systems", [])]


def _system_page(expected: dict[str, Any]) -> list[int]:
    return [int(system["page"]) for system in expected.get("systems", [])]


def derive_scope_cells(expected: dict[str, Any],
                       truth_source: truth_loader.TruthSource) -> list[dict[str, Any]]:
    """按 display_model 从 truth 重建显示格，并按 truth_scope 取出硬门范围。"""
    cells = truth_loader.build_display_cells(truth_source, expected["display_model"])
    return truth_loader.scoped_cells(cells, expected["truth_scope"])


def validate_expected(expected: dict[str, Any],
                      truth_source: truth_loader.TruthSource) -> list[str]:
    """把 expected 与 GP5 truth 对账；返回错误列表（空 = 可解释）。"""
    errors: list[str] = []
    scope = expected.get("truth_scope") or {}
    model = expected.get("display_model") or {}

    expected_truth_path = Path(str(expected["truth"].get("path", "")))
    actual_truth_path = Path(truth_source.path)
    _check(expected_truth_path.parts[-2:] == actual_truth_path.parts[-2:],
           f"truth.path={expected['truth'].get('path')!r} 与实际 {truth_source.path!r} 不一致",
           errors)
    _check(int(expected["truth"].get("gp5_measures", -1)) == truth_source.gp5_measures,
           f"truth.gp5_measures={expected['truth'].get('gp5_measures')} 与 GP5 "
           f"{truth_source.gp5_measures} 不一致", errors)

    try:
        all_cells = truth_loader.build_display_cells(truth_source, model)
        scope_cells = truth_loader.scoped_cells(all_cells, scope)
    except truth_loader.TruthError as exc:
        errors.append(f"display_model/truth_scope 无法换算: {exc}")
        return errors

    scope_kind = scope.get("kind")
    if scope_kind not in truth_loader.TRUTH_SCOPE_KINDS:
        errors.append(f"truth_scope.kind={scope_kind!r} 非法")
        return errors

    expected_scope_cells = int(scope.get("display_cells", -1))
    expected_scope_sum = expected_measure_sum(expected)
    _check(expected_scope_cells == len(scope_cells),
           f"truth_scope.display_cells={expected_scope_cells} 与 truth 换算 {len(scope_cells)} 不一致",
           errors)
    _check(expected_scope_sum == truth_loader.display_measure_sum(scope_cells),
           f"truth_scope.sum_multi_rest={expected_scope_sum} 与 truth 换算 "
           f"{truth_loader.display_measure_sum(scope_cells)} 不一致", errors)

    pages = expected.get("pages") or []
    systems = expected.get("systems") or []
    if layout_pending(expected):
        # 图面布局未冻结：pages/systems 必须为 null，只对 truth 语义（显示格/计数格/printed 映射）对账。
        _check(not pages and not systems,
               "layout_pending=true 时 pages/systems 必须为 null（图面布局待人工冻结）", errors)
    else:
        _check(bool(pages) and bool(systems), "pages/systems 不能为空", errors)
        page_cells = sum(int(page.get("display_cells", 0)) for page in pages)
        system_cells = sum(_system_cell_counts(expected))
        _check(page_cells == system_cells,
               f"pages.display_cells 合计 {page_cells} != systems.display_cells 合计 {system_cells}",
               errors)
        _check([int(system["index"]) for system in systems] == list(range(1, len(systems) + 1)),
               "systems.index 必须 1..N 连续", errors)

        page_numbers = [int(page["page"]) for page in pages]
        _check(page_numbers == sorted(page_numbers) and page_numbers[0:1] == [1],
               f"pages.page 必须从 1 递增: {page_numbers}", errors)
        for system in systems:
            _check(int(system["page"]) in page_numbers,
                   f"system {system.get('index')} 的 page={system.get('page')} 不在 pages 里",
                   errors)
        for page in pages:
            per_page = [int(system["index"]) for system in systems
                        if int(system["page"]) == int(page["page"])]
            _check(len(per_page) == int(page.get("systems", -1)),
                   f"page {page.get('page')} systems={page.get('systems')} 与 systems 列表 "
                   f"{len(per_page)} 不一致", errors)

    if scope_kind == "full":
        if not layout_pending(expected):
            _check(len(all_cells) == system_cells,
                   f"display_model 换算 {len(all_cells)} 格 vs expected systems 合计 "
                   f"{system_cells} 格", errors)
            derived_printed = [cell["printed"] for cell in all_cells]
            actual_printed = [int(value) for system in systems
                              for value in system.get("printed") or []]
            _check(derived_printed == actual_printed,
                   f"systems.printed 序列与 truth 换算不一致（前 5 个: truth "
                   f"{derived_printed[:5]} expected {actual_printed[:5]}）", errors)
    elif not layout_pending(expected):
        scope_systems = [system for system in systems if system.get("truth_scope")]
        scope_cells_expected = sum(_system_cell_counts({"systems": scope_systems})) if scope_systems \
            else expected_scope_cells
        _check(scope_cells_expected == len(scope_cells),
               f"truth_scope 系统格数 {scope_cells_expected} vs truth 换算 {len(scope_cells)}", errors)
        derived_printed = [cell["printed"] for cell in scope_cells]
        actual_printed = [int(value) for system in scope_systems
                          for value in system.get("printed") or []]
        _check(derived_printed == actual_printed,
               f"truth_scope systems.printed 与 truth 换算不一致（truth {derived_printed[:5]} "
               f"expected {actual_printed[:5]}）", errors)

    expected_marks = _mark_list(expected, "multi_rests", scoped=(scope_kind != "full"))
    derived_marks = truth_loader.multi_rest_marks(scope_cells)
    derived_multi = [
        {"display_index": mark["display_index"], "printed": mark["printed"],
         "count": mark["count"]}
        for mark in derived_marks
    ]
    expected_multi = [
        {"display_index": int(mark.get("display_index", -1)), "printed": mark.get("printed"),
         "count": int(mark.get("count", 0))}
        for mark in expected_marks
    ]
    _check(derived_multi == expected_multi,
           f"p0_marks.multi_rests 与 truth 换算不一致（truth {derived_multi} "
           f"expected {expected_multi}）", errors)

    meta = expected.get("meta") or {}
    _check(meta.get("clef") in ("bass", "treble", "unknown"),
           f"meta.clef 非法: {meta.get('clef')!r}", errors)
    if truth_source.time_signatures and scope_kind == "full":
        _check(meta.get("time_signatures") == truth_source.time_signatures,
               f"meta.time_signatures={meta.get('time_signatures')} vs truth "
               f"{truth_source.time_signatures}", errors)
    if truth_source.key_changes and scope_kind == "full":
        key = meta.get("key") or {}
        first_key = truth_source.key_changes[0]
        _check(int(key.get("fifths", 99)) == first_key["fifths"]
               and bool(key.get("major")) == bool(first_key["major"]),
               f"meta.key={key} vs truth 首调 {first_key}", errors)

    pending = expected.get("pending")
    _check(isinstance(pending, list) and all(isinstance(item, str) for item in pending),
           "pending 必须是字符串列表", errors)
    return errors


def _mark_list(expected: dict[str, Any], name: str, scoped: bool) -> list[dict[str, Any]]:
    marks = (expected.get("p0_marks") or {}).get(name)
    if marks is None:
        return []
    if scoped:
        return [mark for mark in marks if mark.get("truth_scope", True)]
    return list(marks)


def expected_meta(expected: dict[str, Any]) -> dict[str, Any]:
    return dict(expected.get("meta") or {})


def expected_systems(expected: dict[str, Any]) -> list[dict[str, Any]]:
    return list(expected.get("systems") or [])


def truth_scope(expected: dict[str, Any]) -> dict[str, Any]:
    return dict(expected.get("truth_scope") or {})


def scope_is_full(expected: dict[str, Any]) -> bool:
    return (expected.get("truth_scope") or {}).get("kind") == "full"


def expected_measure_sum(expected: dict[str, Any]) -> int:
    """硬门目标：truth_scope 内 sum(multi_rest_count)。"""
    scope = expected.get("truth_scope") or {}
    if "sum_multi_rest" in scope:
        return int(scope["sum_multi_rest"])
    return int(scope.get("measure_sum", 0))


def expected_scope_display_cells(expected: dict[str, Any]) -> int:
    return int((expected.get("truth_scope") or {}).get("display_cells", 0))


def expected_full_page(expected: dict[str, Any]) -> dict[str, Any]:
    """整页记录块（仅 printed_range 单元有）；没有返回空 dict。"""
    return dict(expected.get("full_page") or {})


__all__ = [
    "ExpectedError",
    "derive_scope_cells",
    "expected_full_page",
    "expected_measure_sum",
    "expected_meta",
    "expected_path",
    "expected_scope_display_cells",
    "expected_systems",
    "load_expected",
    "scope_is_full",
    "truth_scope",
    "validate_expected",
]
