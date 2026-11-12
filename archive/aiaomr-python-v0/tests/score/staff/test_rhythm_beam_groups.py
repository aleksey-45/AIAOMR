"""组级梁层裁决接读链（P2，class-5 接线）：conflict → abstain、组层数修 m13 型 16 分对。

合成 `Beam` 对象直接喂给读链（`_patch_all` 替换 CV 检测器）；真图验收在 class-5 回放。
"""

from __future__ import annotations

import numpy as np

from aiaomr.kernel.ir import TimeSignature
from aiaomr.score.locate.staff.beam_geometry import Beam
from aiaomr.score.locate.staff.dots import DotMark
from aiaomr.score.locate.staff.heads import NoteHead
from aiaomr.score.locate.staff.stems import Stem
from aiaomr.score.staff import rhythm
from aiaomr.score.staff.rhythm_types import BEAM_GROUP_CONFLICT
from tests.fixtures.pages import staff_page, staff_system

DEG = 12.0
LINES = [100.0, 112.0, 124.0, 136.0, 148.0]
HEAD_Y = 160.0
STEM_TOP = 120.0


def _page(width: int = 940, height: int = 320) -> np.ndarray:
    return staff_page(width, height, lines=LINES)


def _system():
    return staff_system(lines=LINES, boxes=((60.0, 900.0),))


def _four_four():
    return [TimeSignature(measure=1, beats=4, beatType=4)]


def _patch_all(monkeypatch, *, heads=(), stems=(), beams=(), dots=()):
    """把 CV 候选换成构造好的对象：只测组层裁决与组装/拍和。"""
    monkeypatch.setattr(rhythm, "find_noteheads", lambda *a, **k: list(heads))
    monkeypatch.setattr(rhythm, "find_stems", lambda *a, **k: list(stems))
    monkeypatch.setattr(rhythm, "find_beams", lambda *a, **k: list(beams))
    monkeypatch.setattr(rhythm, "find_flags", lambda *a, **k: [])
    monkeypatch.setattr(rhythm, "find_rests", lambda *a, **k: [])
    monkeypatch.setattr(rhythm, "find_dots", lambda *a, **k: list(dots))
    monkeypatch.setattr(rhythm, "find_ties", lambda *a, **k: [])


def _notes(xs):
    """实心符头 + 朝上符干（自由端 y=120）：返回 (heads, stems)。"""
    heads = [
        NoteHead(x=float(x), y=HEAD_Y, width=DEG, height=0.95 * DEG, filled=True, score=0.9)
        for x in xs
    ]
    stems = [
        Stem(x=float(x) + 6.0, top=STEM_TOP, bottom=HEAD_Y, thickness=2.0,
             direction="up", head_indices=(index,))
        for index, x in enumerate(xs)
    ]
    return heads, stems


def _dotted_index(index: int = 0) -> list[DotMark]:
    return [DotMark(anchor="head", anchor_index=index, count=1, bbox=(0.0, 0.0, 1.0, 1.0))]


def _m13_page():
    """雨爱 m13 型：附点四分 + 被端点裁剪拆开的双梁 16 分对 + 合法 16+16+8 + 四分。"""
    heads, stems = _notes([120.0, 220.0, 320.0, 420.0, 520.0, 620.0, 720.0])
    beams = [
        # 16 分对：两条平行斜梁各只接一根符干，端点各差 ~5 px（裁剪补偿后才同组）。
        Beam(x0=222.0, x1=321.0, top=100.0, bottom=107.0, layer=1, stems=(1,)),
        Beam(x0=229.0, x1=326.0, top=112.0, bottom=119.0, layer=2, stems=(2,)),
        # 合法混合：主梁跨三干，第二层只跨前两干（16+16+8）。
        Beam(x0=422.0, x1=626.0, top=100.0, bottom=107.0, layer=1, stems=(3, 4, 5)),
        Beam(x0=426.0, x1=530.0, top=112.0, bottom=119.0, layer=2, stems=(3, 4)),
    ]
    return heads, stems, beams, _dotted_index()


def test_group_layers_disabled_keeps_class3_reading(monkeypatch) -> None:
    """默认 False（class-3 路径）：不调用组级裁决，m13 型双梁对仍按逐干入射读成两个八分。"""
    heads, stems, beams, dots = _m13_page()
    _patch_all(monkeypatch, heads=heads, stems=stems, beams=beams, dots=dots)
    measure = rhythm.read_system_rhythm(_page(), _system(), _four_four(), DEG)[0]
    assert [beat.duration for beat in measure.beats] == [
        "quarter", "eighth", "eighth", "16th", "16th", "eighth", "quarter"]
    assert measure.sumReason == "overfilled"


def test_no_beam_page_is_identical_when_group_layers_enabled(monkeypatch) -> None:
    """无梁页面：group_beam_layers=True 不改变任何读数（不进入新逻辑）。"""
    heads, stems = _notes([120.0, 220.0, 320.0, 420.0])
    _patch_all(monkeypatch, heads=heads, stems=stems)
    page, system = _page(), _system()
    assert rhythm.read_system_rhythm(
        page, system, _four_four(), DEG, group_beam_layers=True
    ) == rhythm.read_system_rhythm(page, system, _four_four(), DEG)
    assert rhythm.read_system_notes(
        page, system, DEG, group_beam_layers=True
    ) == rhythm.read_system_notes(page, system, DEG)


def test_m13_trimmed_double_beam_pair_recovers_sixteenths(monkeypatch) -> None:
    """m13 型：端点裁剪的双梁对按组层数读成两个 16 分，小节回到 32/32 complete。"""
    heads, stems, beams, dots = _m13_page()
    _patch_all(monkeypatch, heads=heads, stems=stems, beams=beams, dots=dots)
    measure = rhythm.read_system_rhythm(
        _page(), _system(), _four_four(), DEG, group_beam_layers=True)[0]
    assert [beat.duration for beat in measure.beats] == [
        "quarter", "16th", "16th", "16th", "16th", "eighth", "quarter"]
    assert measure.abstain is None
    assert measure.sumMatches is True
    assert measure.sumReason == "complete"
    assert "beam_layers:2" in measure.beats[1].evidence


def test_legal_mixture_16_16_8_is_not_abstained(monkeypatch) -> None:
    """合法混合（16+16+8）：第二层只跨前两干，组层数 2/2/1 → 不 abstain。"""
    heads, stems = _notes([220.0, 320.0, 420.0])
    beams = [
        Beam(x0=222.0, x1=426.0, top=109.0, bottom=116.0, layer=1, stems=(0, 1, 2)),
        Beam(x0=226.0, x1=330.0, top=97.0, bottom=104.0, layer=2, stems=(0, 1)),
    ]
    _patch_all(monkeypatch, heads=heads, stems=stems, beams=beams)
    measure = rhythm.read_system_rhythm(
        _page(), _system(), _four_four(), DEG, group_beam_layers=True)[0]
    assert [beat.duration for beat in measure.beats] == ["16th", "16th", "eighth"]
    assert measure.abstain is None


def test_beam_group_conflict_abstains_affected_beats(monkeypatch) -> None:
    """组 conflict（近端梁覆盖 stem0+1、远端梁覆盖 stem1+2）：全部 abstain、不猜时值。"""
    heads, stems = _notes([220.0, 320.0, 420.0])
    beams = [
        Beam(x0=222.0, x1=330.0, top=109.0, bottom=116.0, layer=1, stems=(0, 1)),
        Beam(x0=326.0, x1=430.0, top=97.0, bottom=104.0, layer=2, stems=(1, 2)),
    ]
    _patch_all(monkeypatch, heads=heads, stems=stems, beams=beams)
    measure = rhythm.read_system_rhythm(
        _page(), _system(), _four_four(), DEG, group_beam_layers=True)[0]
    assert [beat.duration for beat in measure.beats] == [None, None, None]
    assert measure.abstain == BEAM_GROUP_CONFLICT
    assert measure.status == "unknown"
    note_set = rhythm.read_system_notes(_page(), _system(), DEG, group_beam_layers=True)[0]
    assert [note.duration for note in note_set.notes] == [None, None, None]
    assert note_set.abstain == BEAM_GROUP_CONFLICT
