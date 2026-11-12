"""`score/staff/read.py`：符头 → 小节归属 → 音高（规格 §2.11 SP-02..SP-05）。

单元测试用猴补把 `find_noteheads` 换成固定候选、把 `find_accidentals_for_heads` 换成固定 mark，
专门验证"归小节 + 换算 + 临时记号应用 + 同小节延续 + abstain 原因"；
真图验收用 `tests/fixtures/staff.py` 的 5 个系统（NIGHT DANCER 第 1 页），离线回放。
"""

from __future__ import annotations

from collections import Counter

import numpy as np
import pytest

from aiaomr.kernel.ir import KeySignature
from aiaomr.score.locate.staff.accidentals import AccidentalMark
from aiaomr.score.locate.staff.heads import NoteHead
from aiaomr.score.staff import read
from aiaomr.score.staff.read import read_system
from tests.fixtures.pages import staff_page, staff_system

#: 本模块含真图验收（几十秒），日常开发用 `-m "not slow"` 跳过。
pytestmark = pytest.mark.slow

DEG = 20.0
LINES = [100.0, 120.0, 140.0, 160.0, 180.0]
BOXES = ((80.0, 220.0), (220.0, 360.0), (360.0, 500.0))


def _page(width: int = 520, height: int = 300) -> np.ndarray:
    return staff_page(width, height, lines=LINES)


def _system():
    return staff_system(lines=LINES, boxes=BOXES)


def _head(x: float, y: float, filled: bool = True) -> NoteHead:
    return NoteHead(x=x, y=y, width=1.2 * DEG, height=0.95 * DEG, filled=filled, score=0.9)


def _patch_heads(monkeypatch: pytest.MonkeyPatch, head_list: list[NoteHead]) -> dict:
    """把 `read.find_noteheads` 换掉，顺便记下传入的 deg 与 rest-first 屏蔽框。"""
    captured: dict = {}

    def fake(arr, system, deg, exclude=()):  # noqa: ANN001 - 与产品签名一致
        captured["deg"] = deg
        captured["exclude"] = exclude
        return list(head_list)

    monkeypatch.setattr(read, "find_noteheads", fake)
    return captured


def _patch_marks(
    monkeypatch: pytest.MonkeyPatch, mark_list: list[AccidentalMark]
) -> None:
    """把 `read.find_accidentals_for_heads` 换掉：单元测试直接指定字形与类别。"""

    def fake(arr, system, deg, heads):  # noqa: ANN001 - 与产品签名一致
        return list(mark_list)

    monkeypatch.setattr(read, "find_accidentals_for_heads", fake)


def _mark(x: float, y: float, kind: str, score: float = 0.9) -> AccidentalMark:
    return AccidentalMark(
        x=x, y=y, kind=kind, score=score, bbox=(x - 30.0, y - 30.0, x + 5.0, y + 20.0)
    )


def _keys(*events: tuple[int, str]) -> list[KeySignature]:
    return [KeySignature(measure=measure, key=key) for measure, key in events]


def test_pitch_uses_grid_and_clef_transpose(monkeypatch: pytest.MonkeyPatch) -> None:
    """音高只由 y + 谱线 + 调号 + clefTranspose 算（SP-01/SP-03）。"""
    _patch_heads(
        monkeypatch,
        [_head(150.0, 180.0), _head(250.0, 160.0), _head(400.0, 110.0)],
    )
    _patch_marks(monkeypatch, [])

    result = read_system(_page(), _system(), _keys((1, "BMajor")), -12)

    by_measure = {entry.measure: entry for entry in result}
    assert by_measure[1].pitches == (32,)  # 最下线 G2，B 大调里带升号 → 书写 44 → 发声 32
    assert by_measure[2].pitches == (35,)  # 第 2 线 B2 → 47 → 35
    assert by_measure[3].pitches == (44,)  # 顶线上方一间 G3 → G#3 = 56 → 发声 44
    note = by_measure[3].notes[0]
    assert note.step == 7  # 180-110 = 70 px = 7 个半格
    assert note.pitch == 44  # 书写 G#3 = 56 → 发声 44
    assert note.evidence == "grid_ok"
    assert (note.x, note.y, note.filled) == (400.0, 110.0, True)


# ---------------------------------------------------------------- 临时记号（SP-05）


def test_flat_lowers_written_pitch_by_one_semitone(monkeypatch: pytest.MonkeyPatch) -> None:
    """降号：书写音高按自然音名 −1，再 +clefTranspose；evidence 记 accidental_flat。"""
    _patch_heads(monkeypatch, [_head(200.0, 160.0)])  # B2：C 大调书写 47
    _patch_marks(monkeypatch, [_mark(176.0, 160.0, "flat")])

    result = read_system(_page(), _system(), _keys((1, "CMajor")), -12)

    note = result[0].notes[0]
    assert note.step == 2
    assert note.pitch == 34  # B♭2 书写 46 → 发声 34
    assert note.evidence == "accidental_flat"


def test_accidental_match_constants_are_locked() -> None:
    """§5.2：mark 与符头的配对容差锁住。"""
    assert read._ACCIDENTAL_MATCH_DY_DEG == 0.45
    assert read._ACCIDENTAL_MATCH_LEFT_NEAR_DEG == 0.05
    assert read._ACCIDENTAL_MATCH_LEFT_FAR_DEG == 1.55
    assert read._ACCIDENTAL_SEMITONES == {"sharp": 1, "flat": -1, "natural": 0}


def test_real_page_pitch_acceptance(nd_cases, read_system_results) -> None:
    """真图验收（硬指标）：NIGHT DANCER 第 1 页系统 1-5，26 个真值小节 → 15 盒 / 51 个发声音高。

    分母全部从 manifest 数出来，不写死某一首歌。验收口径：
    - 音符召回 **51/51**（m13 的真降号 G♭2 现在识别出来，发声 30）；
    - 盒子全对 **15/15**（含 2 个纯休止盒）；
    - 误检 0、abstain 0；
    - 纯休止盒判出的 pitch 数 = 0（不许把印刷数字/休止条当符头）。
    """
    cases = nd_cases
    if not cases:
        pytest.skip("缺少真图样本 tests/fixtures/staff/")

    total_expected = total_hit = exact_boxes = boxes = 0
    rest_boxes = 0
    false_positives = 0
    abstains: Counter = Counter()
    rest_violations: list[tuple[str, int, tuple[int, ...]]] = []
    for case in cases:
        result = read_system_results[case.name]
        by_measure = {entry.measure: entry for entry in result}
        for expectation in case.measures:
            got = by_measure[expectation.index]
            boxes += 1
            total_expected += len(expectation.pitches)
            hit = sum((Counter(got.pitches) & Counter(expectation.pitches)).values())
            total_hit += hit
            false_positives += len(got.pitches) - hit
            if Counter(got.pitches) == Counter(expectation.pitches):
                exact_boxes += 1
            for note in got.notes:
                if note.pitch is None:
                    abstains[note.evidence] += 1
            if expectation.is_rest_only:
                rest_boxes += 1
                if got.pitches:
                    rest_violations.append((case.name, expectation.index, got.pitches))

    assert len(cases) == 5
    assert boxes == 15
    assert total_expected == 51
    assert rest_boxes == 2
    assert rest_violations == [], rest_violations
    assert total_hit == total_expected, f"音符召回 {total_hit}/{total_expected}"
    assert exact_boxes == boxes, f"逐小节完全一致的盒子 {exact_boxes}/{boxes}"
    assert false_positives == 0, f"误检 {false_positives} 个"
    assert abstains == Counter(), f"abstain {dict(abstains)}"


