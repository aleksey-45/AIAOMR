"""`score/rhythm_second_opinion.py`：A1 失败小节的几何节奏第二意见（R-21 / 终裁）。

只用合成数据（不读图）：几何读数由测试直接给，验证"什么情况下采纳、什么情况下不动"。
"""

from __future__ import annotations

from aiaomr.kernel.contracts import MeasureRead, Skeleton
from aiaomr.kernel.ir import Beat, Evidence, Note, TimeSignature
from aiaomr.score.rhythm_second_opinion import (
    merge_reads,
)
from aiaomr.score.staff.rhythm_types import MeasureRhythm, RhythmBeat
from tests.fixtures.ir import (
    beat as make_beat,
)
from tests.fixtures.ir import (
    read_of,
)
from tests.fixtures.ir import (
    skeleton as make_skeleton,
)

EVIDENCE = Evidence(system=1, crop=[0, 0, 100, 100], call="test")


def _note(beat: Beat) -> Beat:
    return beat.model_copy(update={"notes": [Note(string=1, fret=3, pitch=36)]})


def _skeleton(beats: int = 4, beat_type: int = 4) -> Skeleton:
    return make_skeleton(TimeSignature(measure=1, beats=beats, beatType=beat_type),
                         tuning=(28, 33, 38, 43), title="t", artist="",
                         time_provenance="read", tuning_provenance="derived")


def _read(index: int, beats: list[Beat]) -> MeasureRead:
    return read_of(index, *beats)


def _beat(duration: str, dots: int = 0, rest: bool = False, with_note: bool = False) -> Beat:
    result = make_beat(duration, dots=dots, rest=rest, evidence=EVIDENCE)
    return _note(result) if with_note else result


def _geo(index: int, beats: list[tuple[str, int, bool]], status: str = "ok",
         sum_matches: bool = True, abstain: str | None = None) -> MeasureRhythm:
    return MeasureRhythm(
        measure=index,
        beats=tuple(
            RhythmBeat(x=float(i * 100), duration=duration, dots=dots, rest=rest,
                       evidence=("geo",))
            for i, (duration, dots, rest) in enumerate(beats)
        ),
        status=status,
        abstain=abstain,
        sumMatches=sum_matches,
        sumReason="complete" if sum_matches else "overfilled",
    )


def test_merge_adopts_geometry_when_a1_fails() -> None:
    """模型时值和错 + 几何 ok、音符拍数一致 → 换几何时值，音符保留，prov=derived。"""
    read = _read(2, [_beat("eighth", with_note=True)] * 4)
    geo = _geo(2, [("quarter", 0, False)] * 4)
    merged, info = merge_reads([read], _skeleton(), {2: geo})
    assert len(info["adopted"]) == 1 and info["adopted"][0]["measure"] == 2
    beats = merged[0].beats
    assert [beat.duration for beat in beats] == ["quarter"] * 4
    assert all(beat.prov == "derived" for beat in beats)
    assert [len(beat.notes) for beat in beats] == [1, 1, 1, 1]  # 音符没动
    assert info["adopted"][0]["claimed"] == 16


def test_merge_skips_when_geometry_not_confident() -> None:
    """几何 status 非 ok / sumMatches False / abstain：不采纳。"""
    read = _read(4, [_beat("eighth", with_note=True), _beat("eighth")])
    for geo in (
        _geo(4, [("quarter", 0, False)], status="partial"),
        _geo(4, [("quarter", 0, False)], sum_matches=False),
        _geo(4, [("quarter", 0, False)], abstain="rest_unknown"),
    ):
        merged, info = merge_reads([read], _skeleton(), {4: geo})
        assert merged[0].beats == read.beats


def _machine_task(measure: int):
    from aiaomr.kernel.contracts import Crop, MeasureBox, MeasureTask

    crop = Crop(path="crop.png", box=[0, 0, 400, 200], kind="system", px=80000,
                deg=20.0, has_clef=True)
    box = MeasureBox(index=measure, printed=None, x0=0.0, x1=400.0, width=400.0)
    return MeasureTask(system=1, measures=[box], crop=crop, hints={}, callId="c1")


def _machine_tab(measure: int, count: int):
    """TAB 机器事实：每块一个数字（弦 1、品 3），块中心与几何拍 x 对齐。"""
    from types import SimpleNamespace

    from aiaomr.score.locate.tab.glyphs import BlockValue

    blocks = [
        {"string": 1, "tied": False, "glyphs": 1,
         "x": float(i * 100), "xLeft": float(i * 100 - 5),
         "xRight": float(i * 100 + 5)}
        for i in range(count)
    ]
    labels = [BlockValue(labels=("3",), value=3, mute=False, score=0.9, margin=0.2)
              for _ in range(count)]
    return SimpleNamespace(
        blocks_by_measure={measure: blocks},
        machine_labels_by_measure={measure: labels},
    )


def test_merge_uses_machine_tab_when_model_note_count_is_wrong() -> None:
    """几何完整 + TAB 机器块数一致时，模型多读一拍也敢用机器值重建（m34/m69 场景）。

    模型 5 个四分（4800 tick）vs 几何 4 拍完整 + TAB 4 块：用几何骨架 + 机器值重建
    （mode="machine"），音符来自 TAB（弦 1、品 3、digit 3），拍和 3840。
    """
    read = _read(7, [_beat("quarter", with_note=True)] * 5)
    geo = _geo(7, [("quarter", 0, False)] * 4)
    merged, info = merge_reads(
        [read], _skeleton(), {7: geo},
        tab=_machine_tab(7, 4), tasks=[_machine_task(7)], tuning=[28, 33, 38, 43],
    )
    adopted = info["adopted"][0]
    assert (adopted["measure"], adopted["mode"], adopted["after"]) == (7, "machine", 32)
    beats = merged[0].beats
    assert [beat.duration for beat in beats] == ["quarter"] * 4
    assert [len(beat.notes) for beat in beats] == [1, 1, 1, 1]
    assert beats[0].notes[0].string == 1 and beats[0].notes[0].fret == 3


def test_geometry_cache_invalidates_when_layout_changes(tmp_path) -> None:
    """定位结果（版面）变了，旧几何读数必须作废，不能按小节号错配。"""
    from aiaomr.cli.geometry_cache import load_geometry_cache, save_geometry_cache
    from aiaomr.kernel.contracts import PageSet
    from aiaomr.score.staff.rhythm_types import MeasureRhythm

    geometry = {1: MeasureRhythm(measure=1, beats=(), status="unknown",
                                 abstain="no_symbols", sumMatches=False,
                                 sumReason="no_symbols")}
    pageset = PageSet(pages=[], degGlobal=17.0, **{"class": 3})
    path = tmp_path / "geometry.json"
    save_geometry_cache(path, "sha", [], pageset, geometry)
    assert load_geometry_cache(path, "sha", [], pageset) == geometry

    moved = pageset.model_copy(update={"degGlobal": 18.0})
    assert load_geometry_cache(path, "sha", [], moved) == {}


