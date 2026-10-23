#!/usr/bin/env python
"""人工审核用：五线谱小节内节奏的真图验收（规格 §2.11 SP-09..SP-13）。

吃 `tests/fixtures/staff/` 的裁片与 `manifest.json` 里的逐拍真值，调用
`score/staff/rhythm.py::read_system_notes` 判出每个音符的时值，输出：

1. 逐盒表：系统 / 盒号 / 真值小节 / 真值拍序列 / 判出拍序列 / 逐音对错 / 状态；
2. 备注级汇总与验收门（分母都从样本数出来）：音符正确率（分母 = 判出时值的音符数）、
   音符覆盖率（分母 = 真值音符数）、逐盒全对（分母 = 单小节盒数）、多小节休止盒干净；
3. `--json` 时可把完整报告写到指定路径（默认不落盘）。

用法（在仓库根目录）：
    .venv/Scripts/python.exe tools/review/check_staff_rhythm.py
    .venv/Scripts/python.exe tools/review/check_staff_rhythm.py --system sys1
    .venv/Scripts/python.exe tools/review/check_staff_rhythm.py --json

退出码：0 = 音符级验收门全过；1 = 有门没过；2 = 被测模块还没实现。
这是审核工具，不进产品路径；打分逻辑只有这一份，语料测试直接 import 本脚本的
`evaluate_cases()`，避免两处各写一套口径。
"""

from __future__ import annotations

import argparse
import json
import sys
from collections import Counter
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
for _path in (str(ROOT / "src"), str(ROOT)):
    if _path not in sys.path:
        sys.path.insert(0, _path)

# 里程碑 A 的验收门（计划 Task 6；分母从样本数出来，不写死某一首歌）。
GATE_NOTE_ACCURACY = 1.0
GATE_NOTE_COVERAGE = 0.90
GATE_BOX_EXACT = 10
GATE_BOX_TOTAL = 13
GATE_MULTI_REST = 2

DEFAULT_JSON = ROOT / "out" / "review" / "check_staff_rhythm.json"


def _durations(box) -> list[str]:
    """真值拍序列的文字形式（时长 + 附点 + 休止），表里一行看得完。"""
    parts = []
    for beat in box.beats:
        text = beat.duration
        if beat.dots:
            text += "." * beat.dots
        if beat.rest:
            text += "r"
        parts.append(text)
    return parts


def _actual_durations(notes) -> list[str]:
    parts = []
    for note in notes:
        text = note.duration or "?"
        if note.dots:
            text += "." * note.dots
        parts.append(text)
    return parts


def evaluate_cases(cases: list) -> dict:
    """对样本逐盒打分（音符级，里程碑 A）。导入懒做：模块没实现时抛 ImportError。"""
    from aiaomr.score.staff.rhythm import read_system_notes  # noqa: PLC0415

    systems: list[dict] = []
    totals = {
        "expectedNotes": 0,
        "producedNotes": 0,
        "determinedNotes": 0,
        "correctNotes": 0,
        "boxes": 0,
        "boxExact": 0,
        "multiRestBoxes": 0,
        "multiRestClean": 0,
        "extraNotes": 0,
        "abstains": Counter(),
        "mismatches": [],
        "errors": [],
    }

    for case in cases:
        try:
            note_sets = read_system_notes(case.arr, case.system, case.deg)
        except Exception as exc:  # noqa: BLE001 - 审核工具要如实记录失败，不阻断其它系统
            totals["errors"].append(f"{case.name}: read_system_notes 失败：{type(exc).__name__}: {exc}")
            systems.append({"name": case.name, "error": f"{type(exc).__name__}: {exc}",
                            "boxes": []})
            continue
        by_measure = {note_set.measure: note_set for note_set in note_sets}
        expected_by_box = {measure.index: measure for measure in case.measures}
        boxes: list[dict] = []
        system_abstains: Counter = Counter()
        for sys_box in case.system.measures:
            expected = expected_by_box[sys_box.index]
            note_set = by_measure.get(sys_box.index)
            notes = list(note_set.notes) if note_set is not None else []
            truth = _durations(expected)
            actual = _actual_durations(notes)
            determined = [note for note in notes if note.duration is not None]
            correct = 0
            for index, note in enumerate(notes):
                if note.duration is None or index >= len(expected.note_beats):
                    continue
                beat = expected.note_beats[index]
                if note.duration == beat.duration and note.dots == beat.dots:
                    correct += 1
            exact = len(notes) == len(expected.note_beats) and correct == len(notes)
            box = {
                "system": case.name,
                "box": sys_box.index,
                "truthMeasures": list(expected.truth_measures),
                "multiRest": int(expected.multi_rest),
                "expected": truth,
                "actual": actual,
                "determined": len(determined),
                "correct": correct,
                "exact": exact,
                "abstain": note_set.abstain if note_set is not None else None,
            }
            boxes.append(box)
            totals["producedNotes"] += len(notes)
            if expected.multi_rest > 1:
                totals["multiRestBoxes"] += 1
                totals["multiRestClean"] += int(not notes)
                continue
            totals["expectedNotes"] += len(expected.note_beats)
            totals["determinedNotes"] += len(determined)
            totals["correctNotes"] += correct
            totals["boxes"] += 1
            totals["boxExact"] += int(exact)
            if len(notes) > len(expected.note_beats):
                totals["extraNotes"] += 1
                totals["mismatches"].append({
                    "system": case.name, "box": sys_box.index,
                    "kind": "extra", "expected": truth, "actual": actual,
                })
            elif not exact and determined:
                totals["mismatches"].append({
                    "system": case.name, "box": sys_box.index,
                    "kind": "value", "expected": truth, "actual": actual,
                })
            if note_set is not None and note_set.abstain is not None:
                system_abstains[note_set.abstain] += 1
        totals["abstains"].update(system_abstains)
        systems.append({
            "name": case.name,
            "boxes": boxes,
            "abstains": dict(sorted(system_abstains.items())),
        })

    expected_notes = totals["expectedNotes"]
    determined = totals["determinedNotes"]
    accuracy = totals["correctNotes"] / determined if determined else 0.0
    coverage = determined / expected_notes if expected_notes else 0.0
    gates = {
        "noteAccuracy": {
            "value": round(accuracy, 4),
            "numerator": totals["correctNotes"],
            "denominator": determined,
            "required": GATE_NOTE_ACCURACY,
            "pass": determined > 0 and totals["correctNotes"] == determined,
        },
        "noteCoverage": {
            "value": round(coverage, 4),
            "numerator": determined,
            "denominator": expected_notes,
            "required": GATE_NOTE_COVERAGE,
            "pass": expected_notes > 0 and coverage >= GATE_NOTE_COVERAGE,
        },
        "boxExact": {
            "value": totals["boxExact"],
            "denominator": totals["boxes"],
            "required": GATE_BOX_EXACT,
            "pass": totals["boxExact"] >= GATE_BOX_EXACT,
        },
        "multiRestClean": {
            "value": totals["multiRestClean"],
            "denominator": totals["multiRestBoxes"],
            "required": GATE_MULTI_REST,
            "pass": totals["multiRestClean"] == totals["multiRestBoxes"],
        },
    }
    return {
        "systems": systems,
        "overall": {
            "expectedNotes": expected_notes,
            "producedNotes": totals["producedNotes"],
            "determinedNotes": determined,
            "correctNotes": totals["correctNotes"],
            "boxes": totals["boxes"],
            "boxExact": totals["boxExact"],
            "multiRestBoxes": totals["multiRestBoxes"],
            "multiRestClean": totals["multiRestClean"],
            "extraNotes": totals["extraNotes"],
            "abstains": dict(sorted(totals["abstains"].items())),
            "mismatches": totals["mismatches"],
            "errors": totals["errors"],
        },
        "gates": gates,
    }


def _print_table(report: dict) -> None:
    header = f"{'系统':<16} {'盒':>3} {'真值小节':<10} {'真值拍序列':<34} {'判出拍序列':<34} 状态"
    print(header)
    print("-" * len(header))
    for system in report["systems"]:
        if system.get("error"):
            print(f"{system['name']:<16} 调用失败：{system['error']}")
            continue
        for box in system["boxes"]:
            truth = ",".join(str(number) for number in box["truthMeasures"]) or "-"
            expected = " ".join(box["expected"]) or "-"
            actual = " ".join(box["actual"]) or "-"
            if box["multiRest"] > 1:
                status = "OK(多小节休止)" if not box["actual"] else "多检音符"
            elif box["exact"]:
                status = "OK"
            elif box["determined"] == 0 and box["actual"]:
                status = f"全 abstain({box['abstain']})"
            else:
                status = f"对 {box['correct']}/{len(box['expected'])} abstain={box['abstain']}"
            print(f"{box['system']:<16} {box['box']:>3} {truth:<10} {expected:<34} {actual:<34} {status}")


def _print_summary(report: dict) -> None:
    overall, gates = report["overall"], report["gates"]
    print("\n== 汇总 ==")
    accuracy = gates["noteAccuracy"]
    print(f"音符时值正确率：{accuracy['numerator']}/{accuracy['denominator']} = {accuracy['value']:.4f}"
          f"（要求判出的全对，{'通过' if accuracy['pass'] else '未通过'}）")
    coverage = gates["noteCoverage"]
    print(f"音符覆盖率：{coverage['numerator']}/{coverage['denominator']} = {coverage['value']:.4f}"
          f"（要求 ≥ {GATE_NOTE_COVERAGE}，{'通过' if coverage['pass'] else '未通过'}）")
    box_exact = gates["boxExact"]
    print(f"逐盒全对：{box_exact['value']}/{box_exact['denominator']}"
          f"（要求 ≥ {GATE_BOX_EXACT}，{'通过' if box_exact['pass'] else '未通过'}）")
    multi = gates["multiRestClean"]
    print(f"多小节休止盒干净：{multi['value']}/{multi['denominator']}"
          f"（要求 {GATE_MULTI_REST}，{'通过' if multi['pass'] else '未通过'}）")
    print(f"多检音符的盒：{overall['extraNotes']}；abstain：{overall['abstains']}")
    for mismatch in overall["mismatches"]:
        print(f"  不一致：{mismatch['system']} 盒{mismatch['box']} "
              f"期望 {' '.join(mismatch['expected'])} / 判出 {' '.join(mismatch['actual'])}")
    for error in overall["errors"]:
        print(f"错误：{error}")
    passed = all(gate["pass"] for gate in gates.values())
    print(f"\n验收门：{'全部通过' if passed else '未全部通过'}")


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="五线谱小节内节奏的真图验收（真值 = manifest 的逐拍时值）")
    parser.add_argument("--system", action="append", default=None,
                        help="只跑名字包含该子串的系统，可重复（如 --system sys1）")
    parser.add_argument("--json", nargs="?", const=str(DEFAULT_JSON), default=None,
                        help=f"把完整报告写到该路径（不带值时写 {DEFAULT_JSON}）")
    args = parser.parse_args(argv)

    from tests.fixtures.staff import load_cases  # noqa: PLC0415

    all_cases = load_cases()
    if not all_cases:
        print("没有样本：tests/fixtures/staff/manifest.json 不存在", file=sys.stderr)
        return 2
    cases = all_cases
    if args.system:
        cases = [case for case in cases if any(token in case.name for token in args.system)]
        if not cases:
            print(f"--system 没匹配到样本：{args.system}", file=sys.stderr)
            return 2

    try:
        report = evaluate_cases(cases)
    except ImportError as exc:
        print(f"被测模块还没实现（等 staff-rhythm）：{exc}", file=sys.stderr)
        return 2
    except FileNotFoundError as exc:
        print(f"样本文件缺失：{exc}", file=sys.stderr)
        return 2

    _print_table(report)
    _print_summary(report)
    if args.json:
        path = Path(args.json)
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(json.dumps(report, ensure_ascii=False, indent=1), encoding="utf-8")
        print(f"\n完整报告：{path}")
    return 0 if all(gate["pass"] for gate in report["gates"].values()) else 1


if __name__ == "__main__":
    raise SystemExit(main())
