"""用 gallery 真值核对 staff.json 的小节内临时记号与附点。

真值：`archive/aiaomr-python-v0/tests/fixtures/staff/gallery/truth.json`（GP 转出的
逐小节 keySignature / writtenPitch / beats.dots）。本脚本按调号推导渲染出的临时记号：
降号调取降号拼写、同拍同字母只印一个；key signature 本身不算小节内记号。

注意输入图：必须用 `assessment/P/staff_gallery/images/page_003.png`（与真值同一套
GP8 导出）；`archive/.../gallery/export/` 是另一套导出，裁片不同，bar 映射会偏。

用法（默认检查 truth 里的全部小节；`--bar-start/--bar-end` 仅在显式传参时生效）：
    build/ninja/src/cli/aiaomr.exe run --input assessment/P/staff_gallery/images/page_003.png \\
        --out build/tmp/gallery_p3/out --dump build/tmp/gallery_p3 \\
        --until staff --class P --strings 4
    python tools/check_gallery_accidentals_truth.py --dump build/tmp/gallery_p3
    python tools/check_gallery_accidentals_truth.py --dump build/tmp/gallery_p3 \\
        --bar-start 60 --bar-end 66

输出逐小节 expected/detected kind 计数与 dotted 数；任一不一致返回 1。
cell index 到打印小节号用 skeleton.json 的 `printed` 锚点顺序推。
返回码：0 全部一致；1 有不一致；2 检查范围内没有任何小节（dump 与 truth 不对应，
结果不可判定，不能当通过）。
"""

from __future__ import annotations

import argparse
import json
import sys
from collections import Counter
from pathlib import Path

BASE = {"C": 0, "D": 2, "E": 4, "F": 5, "G": 7, "A": 9, "B": 11}


def key_letters(fifths: int) -> dict[str, int]:
    order_sharps = ["F", "C", "G", "D", "A", "E", "B"]
    order_flats = ["B", "E", "A", "D", "G", "C", "F"]
    acc = {name: 0 for name in "ABCDEFG"}
    if fifths > 0:
        for name in order_sharps[:fifths]:
            acc[name] = 1
    else:
        for name in order_flats[:-fifths]:
            acc[name] = -1
    return acc


def spell(pc: int, fifths: int) -> tuple[str, int]:
    candidates = []
    for letter, base in BASE.items():
        for delta in (-1, 0, 1):
            if (base + delta) % 12 == pc:
                candidates.append((letter, delta))
    key = key_letters(fifths)
    preference = -1 if fifths < 0 else 1

    def rank(item: tuple[str, int]) -> tuple[int, int, int]:
        letter, delta = item
        return (abs(delta - key[letter]), 0 if delta == 0 else 1,
                0 if delta == preference else 1)

    candidates.sort(key=rank)
    return candidates[0]


def expected_signs(bar: dict) -> Counter:
    """GP8 口径：记号状态按“字母+八度”位置延续；同拍同位置同音簇只画一个记号。"""
    fifths = bar["keySignature"]
    key = key_letters(fifths)
    state: dict[tuple[str, int], int] = {}
    signs: Counter = Counter()
    for beat in bar["beats"]:
        seen: set[tuple[str, int]] = set()
        for note in beat["notes"]:
            pitch = int(note["writtenPitch"])
            letter, delta = spell(pitch % 12, fifths)
            position = (letter, pitch // 12 - 1)
            if position in seen:
                continue
            seen.add(position)
            was = state.get(position, key[letter])
            if delta == was:
                continue
            if delta == 0 and was != 0:
                signs["natural"] += 1
            elif delta - was == 1:
                signs["sharp"] += 1
            elif was - delta == 1:
                signs["flat"] += 1
            state[position] = delta
    return signs


def cell_to_bar(skeleton: dict) -> dict[int, int]:
    mapping: dict[int, int] = {}
    previous = 0
    for measure in sorted(skeleton["measures"], key=lambda item: item["index"]):
        printed = measure.get("printed") or 0
        bar = int(printed) if printed else previous + 1
        mapping[measure["index"]] = bar
        previous = bar
    return mapping


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--dump", required=True, help="CLI --dump 输出目录（含 skeleton/staff）")
    parser.add_argument("--truth", default=None, help="gallery truth.json 路径")
    parser.add_argument("--bar-start", type=int, default=None,
                        help="起始小节号（默认不设下限，检查全部）")
    parser.add_argument("--bar-end", type=int, default=None,
                        help="结束小节号（默认不设上限，检查全部）")
    args = parser.parse_args()

    dump = Path(args.dump)
    truth_path = Path(args.truth) if args.truth else Path(
        "archive/aiaomr-python-v0/tests/fixtures/staff/gallery/truth.json")
    truth = json.loads(truth_path.read_text(encoding="utf-8"))
    skeleton = json.loads((dump / "skeleton" / "skeleton.json").read_text(encoding="utf-8"))
    staff = json.loads((dump / "staff" / "staff.json").read_text(encoding="utf-8"))
    bars = cell_to_bar(skeleton)
    cells = {cell["index"]: cell for cell in staff["cells"]}

    failed = 0
    checked = 0
    for bar in truth["bars"]:
        number = bar["index"]
        if args.bar_start is not None and number < args.bar_start:
            continue
        if args.bar_end is not None and number > args.bar_end:
            continue
        cell_index = next((cell for cell, value in bars.items() if value == number), None)
        cell = cells.get(cell_index) if cell_index is not None else None
        if cell is None:
            print(f"bar {number}: cell missing")
            failed += 1
            continue
        expected = expected_signs(bar)
        detected = Counter(item["kind"] for item in (cell.get("accidentals") or []))
        expected_dots = sum(beat.get("dots", 0) for beat in bar["beats"])
        detected_dots = len(cell.get("dots") or [])
        ok = expected == detected and expected_dots == detected_dots
        checked += 1
        if not ok:
            failed += 1
        print(f"bar {number:3d} cell {cell_index:3d} expected={dict(expected)} "
              f"dots={expected_dots} detected={dict(detected)} dots={detected_dots} "
              f"{'PASS' if ok else 'FAIL'}")
    print(f"checked {checked} bars, failed {failed}")
    if checked == 0:
        start = args.bar_start if args.bar_start is not None else "-inf"
        end = args.bar_end if args.bar_end is not None else "+inf"
        print(f"error: 检查范围 [{start}, {end}] 内没有任何小节匹配到 dump 的 cell；"
              "dump 与 truth 可能不是同一页/编号已偏移，结果不可判定", file=sys.stderr)
        return 2
    return 0 if failed == 0 else 1


if __name__ == "__main__":
    raise SystemExit(main())
