"""用 gallery 真值核对符头（数量、音高位置、实心/空心）。

truth: archive/.../gallery/truth.json（逐小节 beats[].notes[] 的 writtenPitch/hollow）。
本脚本按 bass clef 底线 G2 与调号拼写把 writtenPitch 映射到五线谱 y，和 staff.json
的 noteheads（cy 换算到页坐标）做贪心匹配，统计每页/每小节的命中、漏检、多检。

注意输入图：必须用 `assessment/P/staff_gallery/images/page_00X.png`（与真值同一套
GP8 导出）。`archive/.../gallery/export/page0X.png` 是另一套导出，尺寸/裁片不同，
用它跑出的数字与计划文档记录不可比。

用法（单页 dump，`--until staff` 足够）：
    build/ninja/src/cli/aiaomr.exe run --input assessment/P/staff_gallery/images/page_003.png \\
        --out build/tmp/gallery_p3/out --dump build/tmp/gallery_p3 \\
        --until staff --class P --strings 4
    python tools/check_gallery_heads_truth.py --dump build/tmp/gallery_p3

返回码：0 全部一致；1 有漏检/多检；2 truth 没有任何小节匹配到 dump 的 cell
（dump 与 truth 不对应，例如换页、编号偏移或 dump 过期，此时不能当通过）。
"""

from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path

LETTER_STEP = {"C": 0, "D": 1, "E": 2, "F": 3, "G": 4, "A": 5, "B": 6}
BASE = {"C": 0, "D": 2, "E": 4, "F": 5, "G": 7, "A": 9, "B": 11}


def spell(pc: int, fifths: int) -> tuple[str, int]:
    candidates = []
    for letter, base in BASE.items():
        for delta in (-1, 0, 1):
            if (base + delta) % 12 == pc:
                candidates.append((letter, delta))
    key = {}
    if fifths >= 0:
        order = ["F", "C", "G", "D", "A", "E", "B"]
        for name in order[:fifths]:
            key[name] = 1
    else:
        order = ["B", "E", "A", "D", "G", "C", "F"]
        for name in order[:-fifths]:
            key[name] = -1
    preference = -1 if fifths < 0 else 1

    def rank(item: tuple[str, int]) -> tuple[int, int, int]:
        letter, delta = item
        default = key.get(letter, 0)
        return (abs(delta - default), 0 if delta == 0 else 1,
                0 if delta == preference else 1)

    candidates.sort(key=rank)
    return candidates[0]


def diatonic_step(written_pitch: int, fifths: int) -> int:
    octave = written_pitch // 12 - 1
    letter, _ = spell(written_pitch % 12, fifths)
    return (octave - 2) * 7 + (LETTER_STEP[letter] - LETTER_STEP["G"])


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
    parser.add_argument("--dump", required=True)
    parser.add_argument("--truth", default=None)
    args = parser.parse_args()
    dump = Path(args.dump)
    truth_path = Path(args.truth) if args.truth else Path(
        "archive/aiaomr-python-v0/tests/fixtures/staff/gallery/truth.json")
    truth = json.loads(truth_path.read_text(encoding="utf-8"))
    skeleton = json.loads((dump / "skeleton" / "skeleton.json").read_text(encoding="utf-8"))
    staff = json.loads((dump / "staff" / "staff.json").read_text(encoding="utf-8"))
    systems = {s["index"]: s for s in skeleton["systems"]}
    measures = {m["index"]: m for m in skeleton["measures"]}
    cells = {c["index"]: c for c in staff["cells"]}
    bars = cell_to_bar(skeleton)

    total_expected = total_matched = total_missing = total_extra = 0
    total_hollow_expected = total_hollow_matched = 0
    fail_bars = []
    matched_truth_bars = 0
    for bar in truth["bars"]:
        number = bar["index"]
        cell_index = next((cell for cell, value in bars.items() if value == number), None)
        if cell_index is None:
            continue
        matched_truth_bars += 1
        cell = cells.get(cell_index)
        measure = measures[cell_index]
        system = systems[measure["system"]]
        lines = system["rows"][0]["lines"]
        bottom = lines[4]
        spacing = (lines[4] - lines[0]) / 4.0
        expected = []
        for beat in bar["beats"]:
            for note in beat["notes"]:
                step = diatonic_step(note["writtenPitch"], bar["keySignature"])
                expected.append((bottom - step * spacing / 2.0, bool(note["hollow"])))
        detected = []
        for head in (cell.get("noteheads") if cell else []) or []:
            detected.append((measure["box"][1] + head["cy"],
                             head["fill"] == "hollow"))
        used = [False] * len(detected)
        matched = 0
        for y, hollow in expected:
            found = None
            for index, (dy, dfill) in enumerate(detected):
                if used[index]:
                    continue
                if abs(dy - y) <= 2.5 and dfill == hollow:
                    found = index
                    break
            if found is None:
                continue
            used[found] = True
            matched += 1
        extra = len(detected) - sum(used)
        missing = len(expected) - matched
        total_hollow_expected += sum(1 for _, hollow in expected if hollow)
        total_hollow_matched += sum(
            1 for index, (_, hollow) in enumerate(detected) if used[index] and hollow)
        total_expected += len(expected)
        total_matched += matched
        total_missing += missing
        total_extra += extra
        if missing or extra:
            fail_bars.append((number, missing, extra))

    if matched_truth_bars == 0:
        print(f"error: truth 的 {len(truth['bars'])} 个小节没有一个匹配到 dump 的 cell；"
              "dump 与 truth 可能不是同一页/编号已偏移，结果不可判定", file=sys.stderr)
        return 2
    print(f"truth bars matched: {matched_truth_bars}/{len(truth['bars'])}")
    print(f"bars with mismatch: {len(fail_bars)}")
    for number, missing, extra in fail_bars[:20]:
        print(f"  bar {number:3d} missing={missing} extra={extra}")
    print(f"hollow expected={total_hollow_expected} matched={total_hollow_matched}")
    print(f"expected={total_expected} matched={total_matched} "
          f"missing={total_missing} extra={total_extra}")
    precision = total_matched / max(1, total_matched + total_extra)
    recall = total_matched / max(1, total_expected)
    print(f"recall={recall:.4f} precision={precision:.4f}")
    return 0 if total_missing == 0 and total_extra == 0 else 1


if __name__ == "__main__":
    raise SystemExit(main())
