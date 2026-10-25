"""五线谱小节内节奏的真图回归（SP-09..SP-13；离线，只读 fixtures）。"""
from __future__ import annotations

import importlib.util
import json
import os
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[2]
TRUTH_EXPORT = Path(os.environ["AIAOMR_STAFF_TRUTH"]) if os.environ.get("AIAOMR_STAFF_TRUTH") else None
REQUIRES_TRUTH_EXPORT = pytest.mark.skipif(
    TRUTH_EXPORT is None or not TRUTH_EXPORT.exists(),
    reason="需要 AIAOMR_STAFF_TRUTH 指向 tools/dump.mjs 导出的真值 JSON",
)


def _cases():
    from tests.fixtures.staff import load_cases
    return load_cases()


def _single_boxes():
    return [m for case in _cases() for m in case.measures if m.multi_rest == 1]


def test_rhythm_fixture_totals():
    """SP-13 的数字：13 个单小节盒 / 2 个多小节休止盒 / 73 拍。"""
    cases = _cases()
    boxes = [m for case in cases for m in case.measures]
    assert len(boxes) == 15
    assert len([m for m in boxes if m.multi_rest > 1]) == 2
    single = _single_boxes()
    assert len(single) == 13
    note_beats = [b for m in single for b in m.note_beats]
    rest_beats = [b for m in single for b in m.beats if b.rest]
    assert len(note_beats) == 51
    assert len(rest_beats) == 22
    assert sum(b.duration in {"eighth", "16th", "32nd"} for b in note_beats) == 40
    assert sum(b.dots for b in note_beats) == 4
    assert sum(int(b.beams) for b in note_beats) == 24
    assert sum(int(b.flags) for b in note_beats) == 20


def test_representative_beat_sequences():
    by_measure = {m.truth_measures[0]: m for m in _single_boxes()}
    assert [(b.duration, b.dots, b.rest) for b in by_measure[6].beats] == [
        ("eighth", 1, False), ("16th", 0, False), ("eighth", 0, False), ("eighth", 0, False),
        ("eighth", 0, True), ("eighth", 0, False), ("eighth", 0, True), ("eighth", 0, False),
    ]
    assert [(b.duration, b.dots, b.rest) for b in by_measure[7].beats] == [
        ("half", 0, True), ("eighth", 0, True), ("eighth", 0, False),
        ("eighth", 0, False), ("eighth", 0, False),
    ]
    assert [(b.duration, b.dots, b.rest) for b in by_measure[22].beats] == [
        ("eighth", 0, False), ("quarter", 0, True), ("eighth", 0, False),
        ("quarter", 1, True), ("eighth", 0, False),
    ]
    assert [(b.duration, b.dots, b.rest) for b in by_measure[13].beats] == [
        ("quarter", 0, False)] * 4


def test_multi_rest_boxes_have_no_beats():
    multi = [m for case in _cases() for m in case.measures if m.multi_rest > 1]
    assert len(multi) == 2
    assert all(m.beats == () for m in multi)


def test_beam_and_flag_annotations_match_durations():
    """人工标注与真值时值自洽：每拍 beams+flags 的层数 == 时值应有的层数，且不会两者都非零。"""
    levels = {"eighth": 1, "16th": 2, "32nd": 3}
    for box in _single_boxes():
        for beat in box.note_beats:
            assert (int(beat.beams) + int(beat.flags)) == levels.get(beat.duration, 0), beat
            assert not (beat.beams and beat.flags), beat  # 有梁就数梁，无梁才数尾（SP-10）


@REQUIRES_TRUTH_EXPORT
def test_manifest_rhythm_matches_truth_export():
    truth = json.loads(TRUTH_EXPORT.read_text(encoding="utf-8"))
    by_index = {int(m["index"]): m for m in truth["measures"]}
    tokens = {1: "whole", 2: "half", 4: "quarter", 8: "eighth", 16: "16th", 32: "32nd"}
    for number in range(1, 27):
        expected = [
            (tokens[b["duration"]], int(b["dots"]), bool(b["rest"]))
            for b in by_index[number]["beats"]
        ]
        actual = [(b["duration"], int(b["dots"]), bool(b["rest"])) for b in _truth_rhythm()[str(number)]]
        assert actual == expected, number
        assert sum(int(round({1: 32, 2: 16, 4: 8, 8: 4, 16: 2, 32: 1}[b["duration"]] * {0: 1.0, 1: 1.5, 2: 1.75}[b["dots"]])) for b in by_index[number]["beats"]) == 32


def _truth_rhythm() -> dict:
    from tests.fixtures.staff import load_manifest
    return load_manifest()["truthRhythm"]


# ---- 任务 2：符干真图门（R-15）------------------------------------------------


@pytest.fixture(scope="module")
def stem_report():
    from aiaomr.score.locate.staff.heads import find_noteheads
    from aiaomr.score.locate.staff.stems import find_stems

    total_expected = total_attached = 0
    boxes_clean = multi_rest_stems = 0
    heads_covered = 0
    for case in _cases():
        heads = find_noteheads(case.arr, case.system, case.deg)
        stems = find_stems(case.arr, case.system, case.deg, heads)
        attached = [s for s in stems if s.head_indices]
        heads_covered += len({h for s in attached for h in s.head_indices})
        head_measure = {}
        for head_index, head in enumerate(heads):
            head_measure[head_index] = next(
                box.index for box in case.system.measures if box.x0 <= head.x < box.x1)
        for box in case.measures:
            expected = 0 if box.multi_rest > 1 else len(box.note_beats)
            got = sum(1 for s in attached for h in s.head_indices
                      if head_measure.get(h) == box.index)
            if box.multi_rest > 1:
                multi_rest_stems += got
                continue
            total_expected += expected
            total_attached += got
            boxes_clean += int(got == expected)
    return {"expected": total_expected, "attached": total_attached,
            "headsCovered": heads_covered,
            "boxes": 13, "boxesClean": boxes_clean, "multiRestStems": multi_rest_stems}


def test_stems_cover_every_stemmed_note(stem_report):
    """SP-13 符干门：51/51 个音符都有符干；2 个多小节休止盒没有符干。"""
    assert stem_report["expected"] == 51
    assert stem_report["attached"] == stem_report["expected"], stem_report
    assert stem_report["headsCovered"] == 51     # 一根干配多个头也算覆盖；同一头不许重复计数
    assert stem_report["boxesClean"] == stem_report["boxes"], stem_report
    assert stem_report["multiRestStems"] == 0


# ---- 任务 3：横梁真图门（R-16 / SP-10）----------------------------------------


@pytest.fixture(scope="module")
def beam_report():
    from aiaomr.score.locate.staff.beams import find_beams, incident_counts
    from aiaomr.score.locate.staff.heads import find_noteheads
    from aiaomr.score.locate.staff.stems import find_stems

    total = exact = 0
    mismatches = []
    for case in _cases():
        heads = find_noteheads(case.arr, case.system, case.deg)
        stems = find_stems(case.arr, case.system, case.deg, heads)
        beams = find_beams(case.arr, case.system, case.deg, stems)
        counts = incident_counts(stems, beams)
        stem_of_head = {h: i for i, s in enumerate(stems) for h in s.head_indices}
        expected_by_box = {measure.index: measure for measure in case.measures}
        for sys_box in case.system.measures:
            box = expected_by_box[sys_box.index]
            if box.multi_rest > 1:
                continue
            in_box = sorted(
                ((i, head) for i, head in enumerate(heads) if sys_box.x0 <= head.x < sys_box.x1),
                key=lambda item: item[1].x,
            )
            got = [counts[stem_of_head[i]] if i in stem_of_head else 0 for i, _head in in_box]
            expected = [int(beat.beams) for beat in box.note_beats]
            assert len(got) == len(expected), (case.name, box.index, got, expected)
            total += len(expected)
            exact += sum(1 for g, e in zip(got, expected) if g == e)
            if got != expected:
                mismatches.append((case.name, box.index, got, expected))
    return {"total": total, "exact": exact, "mismatch": mismatches}


def test_beam_incidence_matches_annotation(beam_report):
    """R-16/SP-10：每根符干的入射横梁条数 == 人工读图标注。"""
    assert beam_report["total"] == 51
    assert beam_report["exact"] == beam_report["total"], beam_report["mismatch"]


# ---- 任务 4：符尾真图门（R-17 / SP-10）----------------------------------------


@pytest.fixture(scope="module")
def flag_report():
    from aiaomr.score.locate.staff.beams import find_beams, incident_counts
    from aiaomr.score.locate.staff.flags import find_flags
    from aiaomr.score.locate.staff.heads import find_noteheads
    from aiaomr.score.locate.staff.stems import find_stems

    total = exact = 0
    flag_marks = 0
    mismatches, conflicts = [], []
    for case in _cases():
        heads = find_noteheads(case.arr, case.system, case.deg)
        stems = find_stems(case.arr, case.system, case.deg, heads)
        beams = find_beams(case.arr, case.system, case.deg, stems)
        incident = incident_counts(stems, beams)
        marks = find_flags(case.arr, case.system, case.deg, stems, beams)
        flag_marks += len(marks)
        flags = {mark.stem: mark.hooks for mark in marks}
        stem_of_head = {h: i for i, s in enumerate(stems) for h in s.head_indices}
        for stem_index in flags:
            if incident[stem_index] > 0:
                conflicts.append((case.name, stem_index, incident[stem_index], flags[stem_index]))
        expected_by_box = {measure.index: measure for measure in case.measures}
        for sys_box in case.system.measures:
            box = expected_by_box[sys_box.index]
            if box.multi_rest > 1:
                continue
            in_box = sorted(
                ((i, head) for i, head in enumerate(heads) if sys_box.x0 <= head.x < sys_box.x1),
                key=lambda item: item[1].x,
            )
            got = []
            for head_index, _head in in_box:
                stem_index = stem_of_head.get(head_index)
                if stem_index is None or stem_index not in flags:
                    got.append(0)              # 没找到符尾 = 0 个钩
                elif flags[stem_index] is None:
                    got.append(-1)             # 认不准：不通过门
                else:
                    got.append(flags[stem_index])
            expected = [int(beat.flags) for beat in box.note_beats]
            assert len(got) == len(expected), (case.name, box.index, got, expected)
            total += len(expected)
            exact += sum(1 for g, e in zip(got, expected) if g == e)
            if got != expected:
                mismatches.append((case.name, box.index, got, expected))
    return {"total": total, "exact": exact, "mismatches": mismatches,
            "conflicts": conflicts, "flagMarks": flag_marks}


def test_flag_hooks_match_annotation(flag_report):
    """R-17/SP-10：无梁符干的钩数 == 标注；有梁符干不得同时有符尾；本页共 20 个符尾。

    `conflicts` 这条在真图上恒真（`find_flags` 按设计就跳过有梁符干），真正能抓回归的
    是"有梁不数尾"的单元测试（`test_find_flags_skips_stems_with_beam_incidence`）与这里的 20 个计数。
    """
    assert flag_report["total"] == 51
    assert flag_report["flagMarks"] == 20
    assert flag_report["exact"] == flag_report["total"], flag_report["mismatches"]
    assert flag_report["conflicts"] == []


# ---- 任务 5：附点真图门（R-18）------------------------------------------------


@pytest.fixture(scope="module")
def dot_report():
    from aiaomr.score.locate.staff.dots import find_dots
    from aiaomr.score.locate.staff.heads import find_noteheads

    exact = total = 0
    mismatches = []
    for case in _cases():
        heads = find_noteheads(case.arr, case.system, case.deg)
        marks = {m.anchor_index: m.count for m in find_dots(case.arr, case.system, case.deg, heads)}
        by_measure = {}
        for head_index, head in enumerate(heads):
            box = next(b for b in case.system.measures if b.x0 <= head.x < b.x1)
            by_measure.setdefault(box.index, []).append(marks.get(head_index, 0))
        expected_by_box = {measure.index: measure for measure in case.measures}
        for sys_box in case.system.measures:
            box = expected_by_box[sys_box.index]
            if box.multi_rest > 1:
                continue
            got = by_measure.get(sys_box.index, [])
            expected = [b.dots for b in box.note_beats]
            total += len(expected)
            exact += sum(1 for g, e in zip(got, expected) if g == e) if len(got) == len(expected) else 0
            if got != expected:
                mismatches.append((case.name, sys_box.index, got, expected))
    return {"total": total, "exact": exact, "mismatches": mismatches}


def test_note_dots_match_annotation(dot_report):
    """R-18：4 个附点八分判出 1 个点，其余 47 个音符 0 个点。"""
    assert dot_report["total"] == 51
    assert dot_report["exact"] == dot_report["total"], dot_report["mismatches"]


# ---- 任务 6：里程碑 A 门（音符时值）------------------------------------------

SCRIPT = ROOT / "tools" / "review" / "check_staff_rhythm.py"


@pytest.fixture(scope="module")
def note_report() -> dict:
    spec = importlib.util.spec_from_file_location("check_staff_rhythm_corpus", SCRIPT)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module.evaluate_cases(_cases())


def test_note_gate_milestone_a(note_report: dict) -> None:
    """里程碑 A：音符时值可判定部分 100% 正确，覆盖 ≥90%，逐盒全对 ≥10/13。"""
    gate = note_report["gates"]
    assert gate["noteAccuracy"]["denominator"] > 0
    assert gate["noteAccuracy"]["value"] == 1.0, gate["noteAccuracy"]
    assert gate["noteCoverage"]["denominator"] == 51
    assert gate["noteCoverage"]["value"] >= 0.90, gate["noteCoverage"]
    assert gate["boxExact"]["denominator"] == 13
    assert gate["boxExact"]["value"] >= 10, gate["boxExact"]
    assert gate["multiRestClean"]["value"] == 2, gate["multiRestClean"]
    assert note_report["overall"]["extraNotes"] == 0


def test_all_heads_have_definite_fill():
    """本页 51 个音都是实心音符（四分/八分/十六分）；filled 的判定不能有 None。

    音高层之前只验位置/音高，没验 filled；时值层依赖它，所以这里补一道独立门。
    """
    from aiaomr.score.locate.staff.heads import find_noteheads
    total = 0
    for case in _cases():
        for head in find_noteheads(case.arr, case.system, case.deg):
            assert head.filled is True
            total += 1
    assert total == 51


# ---- 任务 7：休止字形真图门（R-19）--------------------------------------------


@pytest.fixture(scope="module")
def rest_report():
    from aiaomr.score.locate.staff.beams import find_beams
    from aiaomr.score.locate.staff.heads import find_noteheads
    from aiaomr.score.locate.staff.rests import exclusion_boxes, find_rests, settle_rests
    from aiaomr.score.locate.staff.stems import find_stems

    per_box = {}
    bars = 0
    total = 0
    for case in _cases():
        # 与 rhythm.py::_read_symbols 同序：休止先出，bar/rect 类休止框屏蔽符头搜索。
        candidates = find_rests(case.arr, case.system, case.deg)
        heads = find_noteheads(
            case.arr, case.system, case.deg, exclude=exclusion_boxes(candidates))
        stems = find_stems(case.arr, case.system, case.deg, heads)
        beams = find_beams(case.arr, case.system, case.deg, stems)
        marks = settle_rests(candidates, heads, stems, beams, case.deg)
        for mark in marks:
            box = next((b for b in case.system.measures if b.x0 <= mark.x < b.x1), None)
            if box is None:
                continue
            expectation = next(m for m in case.measures if m.index == box.index)
            if mark.kind == "bar" and expectation.multi_rest > 1:
                bars += 1
                continue
            total += 1
            per_box.setdefault((case.name, box.index), []).append(mark.kind)
    expected = {
        ("nd_p1_sys1", 2): ["hook", "hook"],
        ("nd_p1_sys1", 3): ["rect_sits", "hook"],
        ("nd_p1_sys2", 4): ["hook", "hook"],
        ("nd_p1_sys2", 5): ["squiggle", "hook"],
        ("nd_p1_sys2", 6): ["hook", "hook"],
        ("nd_p1_sys3", 7): ["squiggle", "hook"],
        ("nd_p1_sys3", 8): ["hook", "hook"],
        ("nd_p1_sys3", 9): [],
        ("nd_p1_sys4", 11): ["squiggle", "squiggle"],
        ("nd_p1_sys4", 12): ["rect_sits"],
        ("nd_p1_sys5", 13): ["squiggle", "squiggle"],
        ("nd_p1_sys5", 14): ["rect_sits"],
        ("nd_p1_sys5", 15): ["squiggle", "squiggle"],
    }
    return {"bars": bars, "perBox": per_box, "expected": expected, "total": total}


def test_rest_candidates_match_boxes(rest_report):
    """R-19：单小节盒的休止字形类别按谱面顺序；多小节休止条 2 个、单小节总字形 22 个。

    `perBox` 里只出现"有候选的盒"；多出来的 key 说明有盒多检，必须一个不剩。
    """
    assert rest_report["bars"] == 2
    assert rest_report["total"] == 22, rest_report["perBox"]
    assert not (set(rest_report["perBox"]) - set(rest_report["expected"])), (
        set(rest_report["perBox"]) - set(rest_report["expected"]))
    for key, expected in rest_report["expected"].items():
        assert rest_report["perBox"].get(key, []) == expected, (key, rest_report["perBox"].get(key))


# ---- 任务 8：里程碑 B 门（整小节逐拍）----------------------------------------


@pytest.fixture(scope="module")
def measure_report() -> dict:
    spec = importlib.util.spec_from_file_location("check_staff_rhythm_full", SCRIPT)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module.evaluate_cases_full(_cases())


def test_measure_gate_milestone_b(measure_report: dict) -> None:
    """里程碑 B：判出的拍 100% 正确；完整小节（sumMatches）13/13；ok 且完整且全对 ≥10/13。

    真值拍号固定 4/4（SP-13）；多小节休止盒不产拍、状态 unknown 且带原因。
    弱起/末小节/漏读都会落 sumReason=underfilled，这里只要求 p1 的 13 盒都为 complete。
    """
    gates = measure_report["gates"]
    assert gates["beatAccuracy"]["denominator"] > 0
    assert gates["beatAccuracy"]["value"] == 1.0, gates["beatAccuracy"]
    assert gates["boxLengthMismatch"]["value"] == 0, gates["boxLengthMismatch"]
    assert gates["boxWrongClaimedOk"]["value"] == 0, gates["boxWrongClaimedOk"]
    assert gates["boxComplete"]["denominator"] == 13
    assert gates["boxComplete"]["value"] == 13, gates["boxComplete"]
    assert gates["boxUnderfilled"]["value"] == 0, gates["boxUnderfilled"]
    assert gates["boxOk"]["denominator"] == 13
    assert gates["boxOk"]["value"] >= 10
    assert gates["multiRestClean"]["value"] == 2
    assert gates["boxAbstainMissingReason"]["value"] == 0
