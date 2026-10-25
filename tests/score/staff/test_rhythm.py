"""`score/staff/rhythm.py`：音符级小节组装（规格 §2.11 SP-09..SP-11）。

合成图：五条 1 px 谱线 + 画出来的符头/符干/横梁/符尾；断言逐盒时值与 abstain。
"""

from __future__ import annotations

import numpy as np
import pytest

from aiaomr.kernel.contracts import MeasureBox, System
from aiaomr.score.locate.staff.dots import DotMark
from aiaomr.score.locate.staff.flags import FlagMark
from aiaomr.score.locate.staff.heads import NoteHead
from aiaomr.score.locate.staff.rests import RestMark
from aiaomr.score.locate.staff.stems import Stem
from aiaomr.score.staff import rhythm
from tests.fixtures.pages import draw_notehead

DEG = 12.0
LINES = [100.0, 112.0, 124.0, 136.0, 148.0]


def _page(width: int = 520, height: int = 300) -> np.ndarray:
    arr = np.full((height, width), 255, dtype=np.uint8)
    for line in LINES:
        row = int(round(line))
        arr[row : row + 1, :] = 0
    return arr


def _system() -> System:
    return System(
        id=1,
        page=0,
        y0=LINES[0],
        y1=LINES[-1],
        staffLines=list(LINES),
        tabY0=0.0,
        tabY1=0.0,
        tabLines=[],
        measures=[MeasureBox(index=1, printed=None, x0=80.0, x1=500.0, width=420.0)],
        headerX0=0.0,
        headerX1=80.0,
    )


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


def test_unknown_head_fill_abstains_whole_measure(monkeypatch: pytest.MonkeyPatch) -> None:
    """实心/空心判不出的符头 → 该盒 abstain == head_fill_unknown（不猜时值）。"""
    heads = [NoteHead(x=220.0, y=160.0, width=DEG, height=0.95 * DEG, filled=None, score=0.9)]
    monkeypatch.setattr(rhythm, "find_noteheads", lambda *args, **kwargs: list(heads))
    sets = rhythm.read_system_notes(_page(), _system(), DEG)
    assert sets[0].abstain == "head_fill_unknown"
    assert sets[0].notes[0].duration is None


def test_shared_stem_gives_every_chord_head_the_duration(monkeypatch: pytest.MonkeyPatch) -> None:
    """同 x 两个符头共享一根干：`head_indices` 两个头都取同一 stem_index → 都是四分。"""
    arr = _page()
    _stem(arr, 226, 100, 160)
    heads = [
        NoteHead(x=220.0, y=160.0, width=DEG, height=0.95 * DEG, filled=True, score=0.9),
        NoteHead(x=220.0, y=148.0, width=DEG, height=0.95 * DEG, filled=True, score=0.9),
    ]
    stem = Stem(x=227.0, top=100.0, bottom=160.0, thickness=2.0,
                direction="up", head_indices=(0, 1))
    monkeypatch.setattr(rhythm, "find_noteheads", lambda *args, **kwargs: list(heads))
    monkeypatch.setattr(rhythm, "find_stems", lambda *args, **kwargs: [stem])
    sets = rhythm.read_system_notes(arr, _system(), DEG)
    assert [note.duration for note in sets[0].notes] == ["quarter", "quarter"]
    assert sets[0].abstain is None


def test_shared_stem_flag_evidence_is_rechecked_against_own_heads(
    monkeypatch: pytest.MonkeyPatch,
) -> None:
    """共享符干的符尾钩数要复核：窗口里只有自带头、没有符尾笔画时，钩数必须回落 0，
    不能把和弦中间的头团误当符尾（S10 bars 73/74 的回归）。"""
    arr = _page()
    _stem(arr, 226, 100, 160)
    heads = [
        NoteHead(x=220.0, y=160.0, width=DEG, height=0.95 * DEG, filled=True, score=0.9),
        NoteHead(x=220.0, y=148.0, width=DEG, height=0.95 * DEG, filled=True, score=0.9),
    ]
    stem = Stem(x=227.0, top=100.0, bottom=160.0, thickness=2.0,
                direction="up", head_indices=(0, 1))
    false_flag = FlagMark(stem=0, hooks=1, score=0.7, bbox=(220.0, 100.0, 240.0, 160.0))
    monkeypatch.setattr(rhythm, "find_noteheads", lambda *args, **kwargs: list(heads))
    monkeypatch.setattr(rhythm, "find_stems", lambda *args, **kwargs: [stem])
    monkeypatch.setattr(rhythm, "find_flags", lambda *args, **kwargs: [false_flag])
    sets = rhythm.read_system_notes(arr, _system(), DEG)
    assert [note.duration for note in sets[0].notes] == ["quarter", "quarter"]
    assert [note.flags for note in sets[0].notes] == [0, 0]
    assert sets[0].abstain is None


def test_whole_note_without_stem_reads_whole(monkeypatch: pytest.MonkeyPatch) -> None:
    """空心 + 无符干 = whole（全音符本来就没有符干），不再整小节 stem_missing。"""
    heads = [NoteHead(x=220.0, y=160.0, width=1.66 * DEG, height=0.98 * DEG,
                      filled=False, score=0.85)]
    monkeypatch.setattr(rhythm, "find_noteheads", lambda *args, **kwargs: list(heads))
    monkeypatch.setattr(rhythm, "find_stems", lambda *args, **kwargs: [])
    sets = rhythm.read_system_notes(_page(), _system(), DEG)
    assert sets[0].notes[0].duration == "whole"
    assert sets[0].abstain is None


def test_filled_note_without_stem_still_abstains(monkeypatch: pytest.MonkeyPatch) -> None:
    """实心 + 无干 = 判不出（实心音符必须有干），仍然 stem_missing。"""
    heads = [NoteHead(x=220.0, y=160.0, width=DEG, height=0.95 * DEG,
                      filled=True, score=0.9)]
    monkeypatch.setattr(rhythm, "find_noteheads", lambda *args, **kwargs: list(heads))
    monkeypatch.setattr(rhythm, "find_stems", lambda *args, **kwargs: [])
    sets = rhythm.read_system_notes(_page(), _system(), DEG)
    assert sets[0].notes[0].duration is None
    assert sets[0].abstain == "stem_missing"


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


def test_missing_rest_reports_underfilled_not_error(monkeypatch) -> None:
    """少一个四分（图上没有休止）：符号都判出 → status ok，但 sumMatches False / underfilled。"""
    heads, stems = _quarter_notes([120, 220, 320])
    _patch_all(monkeypatch, heads=heads, stems=stems)
    measure = rhythm.read_system_rhythm(_page(), _system(), _four_four(), DEG)[0]
    assert measure.status == "ok"
    assert measure.sumMatches is False
    assert measure.sumReason == "underfilled"
    assert len(measure.beats) == 3  # 不补休止


def test_pickup_measure_reports_underfilled(monkeypatch) -> None:
    """4/4 的第一盒只有一拍四分：status ok、underfilled，不判错、不补。"""
    heads, stems = _quarter_notes([120])
    _patch_all(monkeypatch, heads=heads, stems=stems)
    measure = rhythm.read_system_rhythm(_page(), _system(), _four_four(), DEG)[0]
    assert measure.status == "ok"
    assert measure.sumMatches is False
    assert measure.sumReason == "underfilled"


def test_overfilled_measure_reports_overfilled(monkeypatch) -> None:
    """4/4 盒里塞了 5 个四分（40 tick > 32）：sumMatches False / overfilled。"""
    heads, stems = _quarter_notes([100, 180, 260, 340, 420])
    _patch_all(monkeypatch, heads=heads, stems=stems)
    measure = rhythm.read_system_rhythm(_page(), _system(), _four_four(), DEG)[0]
    assert measure.status == "ok"
    assert measure.sumMatches is False
    assert measure.sumReason == "overfilled"


def test_rest_glyph_kind_maps_to_duration(monkeypatch) -> None:
    """rect_sits→half、squiggle→quarter、hook(hooks=2)→16th（R-19 映射）。"""
    rests = [
        RestMark(x=100.0, y=150.0, width=40.0, height=19.0, kind="rect_sits", hooks=None),
        RestMark(x=200.0, y=120.0, width=40.0, height=105.0, kind="squiggle", hooks=None),
        RestMark(x=300.0, y=145.0, width=35.0, height=60.0, kind="hook", hooks=2),
    ]
    _patch_all(monkeypatch, rests=rests)
    measure = rhythm.read_system_rhythm(_page(), _system(), _four_four(), DEG)[0]
    assert [beat.duration for beat in measure.beats] == ["half", "quarter", "16th"]
    assert all(beat.rest for beat in measure.beats)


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


def test_uses_effective_time_signature_per_measure(monkeypatch) -> None:
    """两盒：第一盒 4/4 四个四分；第二盒从 3/4 起、三个四分；两盒都 sumMatches True。"""
    from aiaomr.kernel.contracts import MeasureBox
    from aiaomr.kernel.ir import TimeSignature

    system = System(
        id=1,
        page=0,
        y0=LINES[0],
        y1=LINES[-1],
        staffLines=list(LINES),
        tabY0=0.0,
        tabY1=0.0,
        tabLines=[],
        measures=[
            MeasureBox(index=1, printed=None, x0=80.0, x1=320.0, width=240.0),
            MeasureBox(index=2, printed=None, x0=320.0, x1=560.0, width=240.0),
        ],
        headerX0=0.0,
        headerX1=80.0,
    )
    heads, stems = _quarter_notes([110, 170, 230, 290, 350, 410, 470])
    _patch_all(monkeypatch, heads=heads, stems=stems)
    signatures = [TimeSignature(measure=1, beats=4, beatType=4),
                  TimeSignature(measure=2, beats=3, beatType=4)]
    measures = rhythm.read_system_rhythm(_page(), system, signatures, DEG)
    assert [measure.sumMatches for measure in measures] == [True, True]
    assert [len(measure.beats) for measure in measures] == [4, 3]


def test_symbols_unknown_keeps_sum_undecided(monkeypatch) -> None:
    """符号判不出时：status unknown/partial、sumMatches None、sumReason symbols_unknown；已判出的照交。"""
    heads = [
        NoteHead(x=120.0, y=160.0, width=DEG, height=0.95 * DEG, filled=None, score=0.9),
        NoteHead(x=220.0, y=160.0, width=DEG, height=0.95 * DEG, filled=True, score=0.9),
    ]
    stems = [
        Stem(x=126.0, top=120.0, bottom=160.0, thickness=2.0, direction="up", head_index=0),
        Stem(x=226.0, top=120.0, bottom=160.0, thickness=2.0, direction="up", head_index=1),
    ]
    _patch_all(monkeypatch, heads=heads, stems=stems)
    measure = rhythm.read_system_rhythm(_page(), _system(), _four_four(), DEG)[0]
    assert measure.status == "partial"
    assert measure.abstain == "head_fill_unknown"
    assert measure.sumMatches is None
    assert measure.sumReason == "symbols_unknown"
    assert len(measure.beats) == 2
    assert measure.beats[1].duration == "quarter"


def test_empty_measure_abstains_with_no_symbols(monkeypatch) -> None:
    """一盒里什么符号都没读出来：status unknown、abstain no_symbols、sumReason no_symbols。"""
    _patch_all(monkeypatch)
    measure = rhythm.read_system_rhythm(_page(), _system(), _four_four(), DEG)[0]
    assert measure.beats == ()
    assert measure.status == "unknown"
    assert measure.abstain == "no_symbols"
    assert measure.sumMatches is False
    assert measure.sumReason == "no_symbols"


def test_missing_time_signature_leaves_sum_undecided(monkeypatch) -> None:
    """没有生效拍号：符号全判出、status ok，但 sumMatches None、sumReason no_time_signature。"""
    heads, stems = _quarter_notes([120, 220, 320, 420])
    _patch_all(monkeypatch, heads=heads, stems=stems)
    measure = rhythm.read_system_rhythm(_page(), _system(), [], DEG)[0]
    assert measure.status == "ok"
    assert measure.sumMatches is None
    assert measure.sumReason == "no_time_signature"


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


def test_unknown_flag_abstains_with_flag_unknown(monkeypatch) -> None:
    """符尾钩数判不出：该拍时值 None、abstain flag_unknown；已判出的音符照交。"""
    heads = [
        NoteHead(x=120.0, y=160.0, width=DEG, height=0.95 * DEG, filled=True, score=0.9),
        NoteHead(x=220.0, y=160.0, width=DEG, height=0.95 * DEG, filled=True, score=0.9),
    ]
    stems = [
        Stem(x=126.0, top=120.0, bottom=160.0, thickness=2.0, direction="up", head_index=0),
        Stem(x=226.0, top=120.0, bottom=160.0, thickness=2.0, direction="up", head_index=1),
    ]
    flags = [FlagMark(stem=0, hooks=None, score=0.2, bbox=(120.0, 120.0, 126.0, 150.0))]
    _patch_all(monkeypatch, heads=heads, stems=stems, flags=flags)
    measure = rhythm.read_system_rhythm(_page(), _system(), _four_four(), DEG)[0]
    assert measure.beats[0].duration is None
    assert measure.beats[1].duration == "quarter"
    assert measure.status == "partial"
    assert measure.abstain == "flag_unknown"


def test_dotted_rest_beat_uses_rest_anchor_dots(monkeypatch) -> None:
    """附点四分休止：rest 锚点的 DotMark 计入该休止拍（R-18；本页 m22/m24/m26）。"""
    rests = [RestMark(x=120.0, y=120.0, width=38.0, height=106.0,
                      kind="squiggle", hooks=None)]
    dots = [DotMark(anchor="rest", anchor_index=0, count=1, bbox=(160.0, 170.0, 165.0, 175.0))]
    _patch_all(monkeypatch, rests=rests, dots=dots)
    measure = rhythm.read_system_rhythm(_page(), _system(), _four_four(), DEG)[0]
    assert len(measure.beats) == 1
    assert (measure.beats[0].duration, measure.beats[0].dots, measure.beats[0].rest) == (
        "quarter", 1, True)


def test_read_system_notes_passes_structures_to_dot_layer(monkeypatch) -> None:
    """节奏层把已检出的 stems/beams/flags 传给附点层：左邻校验要按"点前面是谁"排除假点。"""
    captured = {}

    def fake_find_dots(arr, system, deg, heads, rests=(), stems=(), beams=(), flags=()):
        captured["heads"] = len(heads)
        captured["stems"] = len(stems)
        return []

    monkeypatch.setattr(rhythm, "find_dots", fake_find_dots)
    sets = rhythm.read_system_notes(_playing_page(), _system(), DEG)
    assert sets[0].notes
    assert captured["heads"] > 0
    assert captured["stems"] > 0


def test_deg_inference_failure_abstains_with_reason(monkeypatch) -> None:
    """谱线不足 5 条又没传 deg：不猜，逐盒 unknown + abstain no_symbols。"""
    _patch_all(monkeypatch)
    system = System(
        id=1, page=0, y0=100.0, y1=112.0, staffLines=[100.0, 112.0],
        tabY0=0.0, tabY1=0.0, tabLines=[],
        measures=[MeasureBox(index=1, printed=None, x0=80.0, x1=500.0, width=420.0)],
        headerX0=0.0, headerX1=80.0,
    )
    measure = rhythm.read_system_rhythm(_page(), system, _four_four(), None)[0]
    assert measure.status == "unknown"
    assert measure.abstain == "no_symbols"
    assert measure.sumMatches is False
    assert measure.sumReason == "no_symbols"
