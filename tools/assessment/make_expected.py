#!/usr/bin/env python3
"""expected/{skeleton,measure} 校验/冻结工具（冻结需显式 --freeze-measure）。

用法：
  python tools/assessment/make_expected.py --check
  python tools/assessment/make_expected.py --print-cells night_dancer
  python tools/assessment/make_expected.py --freeze-measure --reason "..." [--unit night_dancer]
  python tools/assessment/make_expected.py --backfill-trace --reason "..." [--unit night_dancer]

- `--check`：对 assessment/*/*/expected/skeleton.json 与 expected/measure.json 用 truth 对账：
  skeleton（显示格数/sum/printed/拍号调号/多小节休止）+ measure（逐格 beats/tick/duration/
  rest/note/tie、ticks_per_beat、truth_scope、展开小节数）；有错误返回 1。
- `--print-cells`：打印 truth 按 display_model 换算出的显示格，用于人工复核 expected。
- `--freeze-measure`：从 truth + 已冻结的 skeleton expected（display_model/truth_scope/
  class）生成/覆盖 expected/measure.json。
  必须给 `--reason`（写入 change_reason）；每次冻结 expected_version+1、写真实
  frozen_at 与 measure truth 文件的 truth_sha256；gated/truth_conflicts 沿用旧文件。
  这是唯一会写 expected 的入口；skeleton expected 不会被自动改写。
- `--backfill-trace`：只回填现有 expected/measure.json 的 expected_version/frozen_at/
  truth_sha256/change_reason，不重算 cells/notes/gated/pending；回填前按 truth 对账，
  内容漂移则拒绝。同样必须给 `--reason`。用于未改语义的历史 expected 一次性补溯源。
"""
from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "python"))
sys.path.insert(0, str(Path(__file__).resolve().parent))

from aiaomr_assess.core import expected as expected_loader
from aiaomr_assess.measure import measure_expected as measure_expected_loader
from aiaomr_assess.measure import measure_truth as measure_truth_loader
from aiaomr_assess.truth import truth as truth_loader
from check_units import duplicate_unit_ids

ASSESSMENT = ROOT / "assessment"
CLASSES = ("P", "V", "S")
INSTRUMENTS = ("bass", "piano", "guitar", "clarinet")


def truth_file(unit: Path) -> Path:
    """结构 truth 路径：优先 expected/skeleton truth.path，否则 truth/<unit>.gp。"""
    expected = expected_loader.load_expected(unit)
    rel = ((expected or {}).get("truth") or {}).get("path")
    if rel:
        return unit / rel
    return unit / "truth" / f"{unit.name}.gp"


def iter_units(unit_id: str | None, *, need_skeleton: bool = True) -> list[Path]:
    units: list[Path] = []
    for cls in CLASSES:
        for instrument in INSTRUMENTS:
            base = ASSESSMENT / cls / instrument
            if not base.is_dir():
                continue
            for unit in sorted(p for p in base.iterdir() if p.is_dir()):
                if unit_id and unit.name != unit_id:
                    continue
                if need_skeleton and not expected_loader.expected_path(unit).is_file():
                    continue
                if (not need_skeleton
                        and not measure_expected_loader.expected_measure_path(unit).is_file()):
                    continue
                units.append(unit)
    duplicates = duplicate_unit_ids(units)
    if duplicates:
        for result in duplicates:
            print(f"FAIL {result.unit}: {result.detail}", file=sys.stderr)
        return []
    return units


def _check_skeleton(unit: Path) -> int:
    expected = expected_loader.load_expected(unit)
    if expected is None:
        return 0
    truth_path = truth_file(unit)
    if not truth_path.is_file():
        print(f"FAIL {unit.name}: truth 缺失 {truth_path}")
        return 1
    try:
        truth_source = truth_loader.load_truth(truth_path)
        errors = expected_loader.validate_expected(expected, truth_source)
    except (expected_loader.ExpectedError, truth_loader.TruthError) as exc:
        print(f"FAIL {unit.name}: {exc}")
        return 1
    scope = expected_loader.truth_scope(expected)
    systems = expected_loader.expected_systems(expected)
    print(f"{'ok  ' if not errors else 'FAIL'} skeleton/{unit.name}: "
          f"truth={truth_source.truth_measures} systems={len(systems)} "
          f"pages={len(expected.get('pages') or [])} "
          f"truth_scope={scope.get('kind')} cells={scope.get('display_cells')} "
          f"sum={expected_loader.expected_measure_sum(expected)} "
          f"display_model={expected.get('display_model', {}).get('kind')}")
    for error in errors:
        print(f"  - {error}")
    return 0 if not errors else 1


def _check_measure(unit: Path) -> int:
    expected = measure_expected_loader.load_measure_expected(unit)
    if expected is None:
        return 0
    truth_path = measure_truth_loader.resolve_truth_path(unit)
    if not truth_path.is_file():
        print(f"FAIL measure/{unit.name}: truth 缺失 {truth_path}")
        return 1
    try:
        measure_truth = measure_truth_loader.load_measure_truth(truth_path)
        errors = measure_expected_loader.validate_measure_expected(expected, measure_truth)
    except (measure_expected_loader.MeasureExpectedError,
            measure_truth_loader.MeasureTruthError) as exc:
        print(f"FAIL measure/{unit.name}: {exc}")
        return 1
    scope = expected.get("truth_scope") or {}
    print(f"{'ok  ' if not errors else 'FAIL'} measure/{unit.name}: "
          f"cells={len(expected.get('cells') or [])} expanded={scope.get('sum_multi_rest')} "
          f"notes={scope.get('note_count')} tpb={expected.get('ticks_per_beat')} "
          f"record_only={bool(expected.get('record_only'))} "
          f"tie={expected.get('truth', {}).get('tie_in_total')} "
          f"bar_mismatch={len(expected.get('truth', {}).get('bar_mismatches') or [])}")
    for error in errors:
        print(f"  - {error}")
    return 0 if not errors else 1


def print_cells(unit_name: str) -> int:
    matches: list[Path] = []
    for cls in CLASSES:
        for instrument in INSTRUMENTS:
            candidate = ASSESSMENT / cls / instrument / unit_name
            if candidate.is_dir():
                matches.append(candidate)
    if not matches:
        print(f"unknown unit: {unit_name}", file=sys.stderr)
        return 1
    duplicates = duplicate_unit_ids(matches)
    if duplicates:
        for result in duplicates:
            print(f"FAIL {result.unit}: {result.detail}", file=sys.stderr)
        return 1
    unit = matches[0]
    expected = expected_loader.load_expected(unit)
    if expected is None:
        print(f"missing expected: {expected_loader.expected_path(unit)}", file=sys.stderr)
        return 1
    truth_source = truth_loader.load_truth(truth_file(unit))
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


def freeze_measure(unit_id: str | None, reason: str) -> int:
    units = iter_units(unit_id, need_skeleton=True)
    if not units:
        print("no units with skeleton expected", file=sys.stderr)
        return 1
    failed = 0
    for unit in units:
        skeleton_expected = expected_loader.load_expected(unit)
        assert skeleton_expected is not None
        if skeleton_expected.get("unit") != unit.name:
            print(f"FAIL {unit.name}: skeleton expected unit 不一致", file=sys.stderr)
            failed += 1
            continue
        try:
            payload = measure_truth_loader.build_measure_expected(unit.name, unit,
                                                                  skeleton_expected,
                                                                  change_reason=reason)
        except (measure_truth_loader.MeasureTruthError, truth_loader.TruthError) as exc:
            print(f"FAIL {unit.name}: {exc}", file=sys.stderr)
            failed += 1
            continue
        path = _write_measure_payload(unit, payload)
        scope = payload["truth_scope"]
        print(f"wrote measure/{unit.name}: cells={len(payload['cells'])} "
              f"expanded={scope['sum_multi_rest']} notes={scope['note_count']} "
              f"record_only={payload['record_only']} version={payload['expected_version']} "
              f"sha256={payload['truth_sha256'][:12]}… "
              f"-> {path.relative_to(ROOT).as_posix()}")
    return 0 if failed == 0 else 1


def backfill_trace(unit_id: str | None, reason: str) -> int:
    units = [unit for unit in iter_units(unit_id, need_skeleton=True)
             if measure_expected_loader.expected_measure_path(unit).is_file()]
    if not units:
        print("no units with existing expected/measure.json", file=sys.stderr)
        return 1
    failed = 0
    for unit in units:
        try:
            payload = measure_truth_loader.backfill_measure_expected_trace(
                unit.name, unit, change_reason=reason)
        except (measure_truth_loader.MeasureTruthError, truth_loader.TruthError) as exc:
            print(f"FAIL {unit.name}: {exc}", file=sys.stderr)
            failed += 1
            continue
        path = _write_measure_payload(unit, payload)
        print(f"backfilled measure/{unit.name}: version={payload['expected_version']} "
              f"sha256={payload['truth_sha256'][:12]}… "
              f"-> {path.relative_to(ROOT).as_posix()}")
    return 0 if failed == 0 else 1


def _write_measure_payload(unit: Path, payload: dict) -> Path:
    path = measure_expected_loader.expected_measure_path(unit)
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps(payload, indent=2, ensure_ascii=False) + "\n",
                    encoding="utf-8")
    return path


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(
        description="check/freeze assessment expected/{skeleton,measure}.json")
    parser.add_argument("--check", action="store_true", help="对账 skeleton+measure expected（默认）")
    parser.add_argument("--unit", default=None, help="只检查/打印一个 unit id")
    parser.add_argument("--print-cells", dest="print_cells", default=None,
                        metavar="UNIT", help="打印 truth 换算出的显示格")
    parser.add_argument("--freeze-measure", dest="freeze_measure", action="store_true",
                        help="从 truth+skeleton expected 生成 expected/measure.json（唯一写入口）")
    parser.add_argument("--backfill-trace", dest="backfill_trace", action="store_true",
                        help="仅回填现有 expected/measure.json 的溯源字段（不重算 cells；需 --reason）")
    parser.add_argument("--reason", default=None,
                        help="--freeze-measure/--backfill-trace 的变更理由（必填，写入 change_reason）")
    args = parser.parse_args(argv)
    if args.print_cells:
        return print_cells(args.print_cells)
    if args.freeze_measure and args.backfill_trace:
        print("--freeze-measure 与 --backfill-trace 只能二选一", file=sys.stderr)
        return 3
    if args.backfill_trace:
        reason = (args.reason or "").strip()
        if not reason:
            print("--backfill-trace 需要 --reason（变更理由，写入 change_reason）",
                  file=sys.stderr)
            return 3
        return backfill_trace(args.unit, reason)
    if args.freeze_measure:
        reason = (args.reason or "").strip()
        if not reason:
            print("--freeze-measure 需要 --reason（变更理由，写入 change_reason）",
                  file=sys.stderr)
            return 3
        return freeze_measure(args.unit, reason)
    units = iter_units(args.unit, need_skeleton=True)
    measure_units = iter_units(args.unit, need_skeleton=False)
    if not units:
        print("no expected/skeleton.json found", file=sys.stderr)
        return 1
    failed = 0
    for unit in units:
        failed += _check_skeleton(unit)
    for unit in measure_units:
        failed += _check_measure(unit)
    print(f"summary: skeleton={len(units)} measure={len(measure_units)} failed={failed}")
    return 0 if failed == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
