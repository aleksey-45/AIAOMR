#!/usr/bin/env python3
"""expected/skeleton.json 校验工具（不做无人值守的自动冻结）。

用法：
  python tools/assessment/make_expected.py --check
  python tools/assessment/make_expected.py --print-cells night_dancer

- `--check`：对 assessment/P/*/expected/skeleton.json 用 GP5 truth 对账
  （显示格数、sum(multi_rest_count)、printed 序列、拍号/调号、多小节休止），
  打印每个单元的可解释性结论；有错误返回 1。
- `--print-cells`：打印 truth 按 display_model 换算出的显示格（index/printed/count/来源小节），
  用于人工复核 expected。

expected 是硬门数据，只在人工读图确认后手改 JSON（expected_version +1）；本工具只检查、
不覆盖、不猜测。
"""
from __future__ import annotations

import argparse
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "python"))

from aiaomr_assess import expected as expected_loader
from aiaomr_assess import truth as truth_loader

ASSESSMENT = ROOT / "assessment"
CLASSES = ("P", "V", "S")


def truth_file(unit: Path) -> Path:
    return unit / "truth" / f"{unit.name}.gp5"


def iter_units(unit_id: str | None) -> list[Path]:
    units: list[Path] = []
    for cls in CLASSES:
        base = ASSESSMENT / cls
        if not base.is_dir():
            continue
        for unit in sorted(base.iterdir()):
            if not unit.is_dir():
                continue
            if unit_id and unit.name != unit_id:
                continue
            if expected_loader.expected_path(unit).is_file():
                units.append(unit)
    return units


def check_unit(unit: Path) -> int:
    expected = expected_loader.load_expected(unit)
    assert expected is not None
    truth_path = truth_file(unit)
    if not truth_path.is_file():
        print(f"FAIL {unit.name}: truth 缺失 {truth_path}")
        return 1
    try:
        truth_source = truth_loader.load_gp5(truth_path)
        errors = expected_loader.validate_expected(expected, truth_source)
    except (expected_loader.ExpectedError, truth_loader.TruthError) as exc:
        print(f"FAIL {unit.name}: {exc}")
        return 1
    scope = expected_loader.truth_scope(expected)
    systems = expected_loader.expected_systems(expected)
    print(f"{'ok  ' if not errors else 'FAIL'} {unit.name}: "
          f"gp5={truth_source.gp5_measures} systems={len(systems)} "
          f"pages={len(expected.get('pages') or [])} "
          f"truth_scope={scope.get('kind')} cells={scope.get('display_cells')} "
          f"sum={expected_loader.expected_measure_sum(expected)} "
          f"display_model={expected.get('display_model', {}).get('kind')}")
    for error in errors:
        print(f"  - {error}")
    return 0 if not errors else 1


def print_cells(unit_name: str) -> int:
    unit = None
    for cls in CLASSES:
        candidate = ASSESSMENT / cls / unit_name
        if candidate.is_dir():
            unit = candidate
            break
    if unit is None:
        print(f"unknown unit: {unit_name}", file=sys.stderr)
        return 1
    expected = expected_loader.load_expected(unit)
    if expected is None:
        print(f"missing expected: {expected_loader.expected_path(unit)}", file=sys.stderr)
        return 1
    truth_source = truth_loader.load_gp5(truth_file(unit))
    cells = truth_loader.build_display_cells(truth_source, expected["display_model"])
    scope = expected_loader.truth_scope(expected)
    scoped = {cell["index"] for cell in truth_loader.scoped_cells(cells, scope)}
    for cell in cells:
        mark = "*" if cell["index"] in scoped else " "
        print(f"{mark} cell {cell['index']:3d} printed={cell['printed']:4d} "
              f"count={cell['multi_rest_count']:2d} "
              f"src={cell['source_measures'][0]}..{cell['source_measures'][1]}")
    print(f"total cells={len(cells)} sum={truth_loader.display_measure_sum(cells)} "
          f"scope cells={len(scoped)}")
    return 0


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="check assessment expected/skeleton.json")
    parser.add_argument("--check", action="store_true", help="对账所有 P expected（默认动作）")
    parser.add_argument("--unit", default=None, help="只检查/打印一个 unit id")
    parser.add_argument("--print-cells", dest="print_cells", default=None,
                        metavar="UNIT", help="打印 truth 换算出的显示格")
    args = parser.parse_args(argv)
    if args.print_cells:
        return print_cells(args.print_cells)
    units = iter_units(args.unit)
    if not units:
        print("no expected/skeleton.json found", file=sys.stderr)
        return 1
    failed = 0
    for unit in units:
        failed += check_unit(unit)
    print(f"summary: units={len(units)} failed={failed}")
    return 0 if failed == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
