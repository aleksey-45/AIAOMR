"""`score/staff/rhythm.py`：音符级小节组装（规格 §2.11 SP-09..SP-11）。

合成图：五条 1 px 谱线 + 画出来的符头/符干/横梁/符尾；断言逐盒时值与 abstain。
"""

from __future__ import annotations

import numpy as np
import pytest

from aiaomr.score.locate import preprocess
from aiaomr.score.locate.staff.heads import NoteHead
from aiaomr.score.locate.staff.rests import RestMark
from aiaomr.score.locate.staff.stems import Stem
from aiaomr.score.staff import rhythm
from tests.fixtures.pages import draw_notehead, staff_page, staff_system

DEG = 12.0
LINES = [100.0, 112.0, 124.0, 136.0, 148.0]


def _page(width: int = 520, height: int = 300) -> np.ndarray:
    return staff_page(width, height, lines=LINES)


def _system():
    return staff_system(lines=LINES, boxes=((80.0, 500.0),))


def _stem(arr: np.ndarray, x: int, top: int, bottom: int) -> None:
    arr[top:bottom, x : x + 2] = 0


def _beam(arr: np.ndarray, x0: int, x1: int, top: int, thickness: int = 7) -> None:
    arr[top : top + thickness, x0 : x1 + 1] = 0


def _playing_page() -> np.ndarray:
    """一盒四个音：四分、八分（符尾）、两个十六分（双横梁）。"""
    arr = _page()
    for x in (120.0, 220.0, 320.0, 420.0):
        draw_notehead(arr, x, 160.0, DEG, filled=True)
    _stem(arr, 126, 120, 160)        # 四分：干朝上
    _stem(arr, 214, 160, 200)        # 八分：干朝下，右侧画符尾
    arr[192:207, 218:223] = 0
    _stem(arr, 314, 160, 200)        # 两个十六分：干朝下 + 两条横梁
    _stem(arr, 414, 160, 200)
    _beam(arr, 314, 415, 194)
    _beam(arr, 314, 415, 184)
    return arr


def test_synthetic_measure_reads_note_values() -> None:
    """一盒：四分、八分、两个十六分；逐盒时值与真值一致、无 abstain。"""
    sets = rhythm.read_system_notes(_playing_page(), _system(), DEG)
    assert len(sets) == 1
    measure = sets[0]
    assert measure.measure == 1
    assert [note.duration for note in measure.notes] == ["quarter", "eighth", "16th", "16th"]
    assert [note.dots for note in measure.notes] == [0, 0, 0, 0]
    assert measure.abstain is None


def test_pinned_cut_reads_without_adaptive_cut(monkeypatch) -> None:
    """P0：显式 cut 贯穿整条符号链——传 cut 时任何检测器都不再估 `adaptive_cut`。"""
    page, system = _playing_page(), _system()
    baseline_notes = rhythm.read_system_notes(page, system, DEG)
    baseline_rhythm = rhythm.read_system_rhythm(page, system, _four_four(), DEG)

    def explode(_arr):
        raise AssertionError("传了 cut 就不该再估 adaptive_cut")

    monkeypatch.setattr(preprocess, "adaptive_cut", explode)

    pinned_notes = rhythm.read_system_notes(page, system, DEG, cut=183.0)
    pinned_rhythm = rhythm.read_system_rhythm(page, system, _four_four(), DEG, cut=183.0)

    assert pinned_notes == baseline_notes
    assert pinned_rhythm == baseline_rhythm
    with pytest.raises(AssertionError, match="adaptive_cut"):
        rhythm.read_system_rhythm(page, system, _four_four(), DEG)


# ---- 整小节逐拍组装（Task 8：SP-11）------------------------------------------


def _patch_all(monkeypatch, *, heads=(), stems=(), beams=(), flags=(), rests=(), dots=()):
    """把 CV 候选直接换成构造好的对象，专测组装/拍和逻辑。"""
    monkeypatch.setattr(rhythm, "find_noteheads", lambda *a, **k: list(heads))
    monkeypatch.setattr(rhythm, "find_stems", lambda *a, **k: list(stems))
    monkeypatch.setattr(rhythm, "find_beams", lambda *a, **k: list(beams))
    monkeypatch.setattr(rhythm, "find_flags", lambda *a, **k: list(flags))
    monkeypatch.setattr(rhythm, "find_rests", lambda *a, **k: list(rests))
    monkeypatch.setattr(rhythm, "find_dots", lambda *a, **k: list(dots))


def _quarter_notes(xs, y: float = 160.0):
    heads = [
        NoteHead(x=float(x), y=y, width=DEG, height=0.95 * DEG, filled=True, score=0.9)
        for x in xs
    ]
    stems = [
        Stem(x=float(x) + 6.0, top=120.0, bottom=160.0, thickness=2.0,
             direction="up", head_index=index)
        for index, x in enumerate(xs)
    ]
    return heads, stems


def _four_four():
    from aiaomr.kernel.ir import TimeSignature
    return [TimeSignature(measure=1, beats=4, beatType=4)]


def test_full_measure_sum_matches_time_signature(monkeypatch) -> None:
    """4/4 四个四分：status ok、sumMatches True、sumReason complete。"""
    heads, stems = _quarter_notes([120, 220, 320, 420])
    _patch_all(monkeypatch, heads=heads, stems=stems)
    measure = rhythm.read_system_rhythm(_page(), _system(), _four_four(), DEG)[0]
    assert [beat.duration for beat in measure.beats] == ["quarter"] * 4
    assert measure.status == "ok"
    assert measure.abstain is None
    assert measure.sumMatches is True
    assert measure.sumReason == "complete"


def test_multi_rest_box_has_no_beats(monkeypatch) -> None:
    """带 bar 的盒：status unknown、abstain multi_rest、beats==()、sumReason multi_rest。"""
    rests = [RestMark(x=120.0, y=150.0, width=300.0, height=70.0, kind="bar", hooks=None)]
    _patch_all(monkeypatch, rests=rests)
    measure = rhythm.read_system_rhythm(_page(), _system(), _four_four(), DEG)[0]
    assert measure.status == "unknown"
    assert measure.abstain == "multi_rest"
    assert measure.beats == ()
    assert measure.sumMatches is False
    assert measure.sumReason == "multi_rest"


def test_unknown_rest_abstains_with_rest_unknown(monkeypatch) -> None:
    """休止字形认不出（kind=unknown）：该拍时值 None、abstain rest_unknown（R-19/SP-11）。"""
    rests = [RestMark(x=120.0, y=150.0, width=20.0, height=30.0, kind="unknown", hooks=None)]
    _patch_all(monkeypatch, rests=rests)
    measure = rhythm.read_system_rhythm(_page(), _system(), _four_four(), DEG)[0]
    assert len(measure.beats) == 1
    assert measure.beats[0].rest is True
    assert measure.beats[0].duration is None
    assert measure.status == "unknown"
    assert measure.abstain == "rest_unknown"
    assert measure.sumMatches is None
    assert measure.sumReason == "symbols_unknown"


