"""C1c/C1d：视频尺度 tie 后半符尾误计数修复 + P0b 双 cut 共识（合成）。"""

from __future__ import annotations

import numpy as np
from PIL import Image

from aiaomr.kernel.ir import TimeSignature
from aiaomr.score.rhythm_second_opinion import _repair_video_tie_flags
from aiaomr.score.staff.rhythm_types import MeasureRhythm, RhythmBeat

_SIGNATURES = [TimeSignature(measure=1, beats=4, beatType=4)]


def _beat(x: float, duration: str, *, dots: int = 0, tie: bool = False,
          evidence: tuple[str, ...] = ()) -> RhythmBeat:
    return RhythmBeat(x=x, duration=duration, dots=dots, rest=False, tie=tie,
                      evidence=evidence)


def test_video_tie_destination_flag_overcount_is_clamped_to_eighth() -> None:
    measure = MeasureRhythm(measure=7, beats=(
        _beat(100.0, "half"),
        _beat(150.0, "32nd", tie=True,
              evidence=("head_filled", "beam_layers:0", "flag_hooks:3", "dot:0")),
        _beat(200.0, "quarter", dots=1, evidence=("head_filled", "beam_layers:0",
                                                  "flag_hooks:0", "dot:1")),
    ), status="ok", abstain=None, sumMatches=False, sumReason="underfilled")

    repaired = _repair_video_tie_flags(measure, _SIGNATURES)

    assert repaired.beats[1].duration == "eighth"
    assert "flag_hooks:1" in repaired.beats[1].evidence
    assert repaired.sumMatches is True and repaired.sumReason == "complete"


def test_non_tie_or_beamed_flags_are_untouched() -> None:
    measure = MeasureRhythm(measure=8, beats=(
        _beat(100.0, "32nd",
              evidence=("head_filled", "beam_layers:0", "flag_hooks:3", "dot:0")),
        _beat(150.0, "32nd", tie=True,
              evidence=("head_filled", "beam_layers:2", "flag_hooks:3", "dot:0")),
    ), status="ok", abstain=None, sumMatches=False, sumReason="underfilled")

    repaired = _repair_video_tie_flags(measure, _SIGNATURES)

    assert repaired is measure
    assert [beat.duration for beat in repaired.beats] == ["32nd", "32nd"]


def _pageset(deg: float, class_: int):
    from aiaomr.kernel.contracts import MeasureBox, Page, PageSet, System

    system = System(
        id=1, page=1, y0=100.0, y1=100.0 + 4 * deg,
        staffLines=[100.0 + index * deg for index in range(5)],
        tabY0=200.0 + 4 * deg, tabY1=280.0 + 4 * deg,
        tabLines=[200.0 + 4 * deg, 200.0 + 4 * deg + 27.0,
                  200.0 + 4 * deg + 54.0, 200.0 + 4 * deg + 81.0],
        measures=[MeasureBox(index=1, printed=None, x0=80.0, x1=400.0, width=320.0)],
        headerX0=80.0, headerX1=240.0,
    )
    page = Page(path="p.png", width=600, height=400, deg=deg, systems=[system])
    return PageSet(pages=[page], **{"class": class_}, degGlobal=deg)


def _video_pageset(deg: float = 17.0):
    return _pageset(deg, 5)


def _dual_pageset(deg: float = 17.0):
    """一页一系统两小节（P0b 双 cut 逐小节选择用）。"""
    from aiaomr.kernel.contracts import MeasureBox, Page, PageSet, System

    system = System(
        id=1, page=1, y0=100.0, y1=100.0 + 4 * deg,
        staffLines=[100.0 + index * deg for index in range(5)],
        tabY0=200.0 + 4 * deg, tabY1=280.0 + 4 * deg,
        tabLines=[200.0 + 4 * deg + offset for offset in (0.0, 27.0, 54.0, 81.0)],
        measures=[MeasureBox(index=index, printed=None, x0=x0, x1=x1, width=x1 - x0)
                  for index, (x0, x1) in enumerate(
                      ((80.0, 240.0), (240.0, 400.0)), start=1)],
        headerX0=80.0, headerX1=80.0,
    )
    page = Page(path="p.png", width=600, height=400, deg=deg, systems=[system])
    return PageSet(pages=[page], **{"class": 5}, degGlobal=deg)


def _measure(index: int, duration: str = "quarter", *, sum_matches: bool = True,
             sum_reason: str = "complete") -> MeasureRhythm:
    """一个单拍小节读数；`sum_matches=False` 即不 clean（符号层仍可 ok）。"""
    return MeasureRhythm(
        measure=index, beats=(_beat(100.0 + index * 10, duration),),
        status="ok", abstain=None, sumMatches=sum_matches, sumReason=sum_reason)


def _run_dual(monkeypatch, page_versions, band_versions, original):
    """跑一次 refine：page cut 版与 band cut 版分别由 `cut` 参数区分。"""
    from aiaomr.score import rhythm_second_opinion as opinion

    def fake_read(arr, system, signatures, **kwargs):
        reads = band_versions if kwargs.get("cut") is None else page_versions
        return [reads[index] for index in sorted(reads)]

    blocks = {
        index: [{"string": 1, "tied": False, "glyphs": 1, "x": 100.0 * index,
                 "xLeft": 100.0 * index - 10, "xRight": 100.0 * index + 10}]
        for index in page_versions
    }
    monkeypatch.setattr(opinion, "_system_band", lambda arr, system, deg: (
        np.zeros((8, 8), np.uint8), system))
    monkeypatch.setattr(opinion, "_gray", lambda image: np.zeros((40, 40), np.uint8))
    monkeypatch.setattr(opinion, "read_system_rhythm", fake_read)
    monkeypatch.setattr("aiaomr.score.verify.onset_anchor.onsets_of_blocks",
                        lambda *args, **kwargs: [object()])

    stats: dict = {}
    updated = opinion.refine_rhythms_with_tab_onsets(
        _dual_pageset(), [np.zeros((400, 600), np.uint8)], _SIGNATURES,
        dict(original), blocks, stats=stats)
    return updated, stats


def test_band_cut_adopted_when_page_cut_not_clean(monkeypatch) -> None:
    """P0b：page 版不 clean、band 版 clean → 采纳 band 版（修 m93 类）。"""
    page = {1: _measure(1, sum_matches=False, sum_reason="overfilled"), 2: _measure(2)}
    band = {1: _measure(1), 2: _measure(2, sum_matches=False, sum_reason="underfilled")}

    updated, stats = _run_dual(monkeypatch, page, band, page)

    assert updated[1] is band[1]
    assert updated[2] is page[2]
    assert stats["band_adopted"] == [1]
    assert stats["disagreements"] == []


def test_page_cut_kept_when_page_version_clean(monkeypatch) -> None:
    """P0b：page 版 clean → 保留 page 版（现状），band 版不参与替换。"""
    page = {1: _measure(1)}
    band = {1: _measure(1, sum_matches=False, sum_reason="underfilled")}
    original = {1: _measure(1, sum_matches=False, sum_reason="overfilled")}

    updated, stats = _run_dual(monkeypatch, page, band, original)

    assert updated[1] is page[1]
    assert stats["page_clean"] == [1]
    assert stats["band_adopted"] == []


def test_both_clean_disagreement_keeps_page_and_is_recorded(monkeypatch) -> None:
    """P0b：两版都 clean 但读数不同 → 保留 page 版并记 disagreement（不静默替换）。"""
    page = {1: _measure(1, "quarter")}
    band = {1: _measure(1, "eighth")}
    original = {1: _measure(1, sum_matches=False, sum_reason="overfilled")}

    updated, stats = _run_dual(monkeypatch, page, band, original)

    assert updated[1] is page[1]
    assert stats["disagreements"] == [1]
    assert stats["band_adopted"] == []


def test_both_unclean_keeps_page_version(monkeypatch) -> None:
    """P0b：两版都不 clean → 保留 page 版（下游行为不变）。"""
    page = {1: _measure(1, sum_matches=False, sum_reason="overfilled")}
    band = {1: _measure(1, "eighth", sum_matches=False, sum_reason="underfilled")}

    updated, stats = _run_dual(monkeypatch, page, band, page)

    assert updated[1] is page[1]
    assert stats["band_adopted"] == []
    assert stats["disagreements"] == []


def test_class3_does_not_enter_dual_cut(monkeypatch) -> None:
    """class-3 不进入补正：不读 band、原样返回 rhythms。"""
    from aiaomr.score import rhythm_second_opinion as opinion

    calls: list[float | None] = []

    def fake_read(*args, **kwargs):
        calls.append(kwargs.get("cut"))
        return []

    monkeypatch.setattr(opinion, "read_system_rhythm", fake_read)
    rhythms = {1: _measure(1, sum_matches=False, sum_reason="overfilled")}
    stats: dict = {}

    updated = opinion.refine_rhythms_with_tab_onsets(
        _pageset(35.5, 3), [np.zeros((400, 600), np.uint8)], _SIGNATURES, dict(rhythms),
        {1: [{"string": 1, "tied": False, "glyphs": 1, "x": 120.0,
              "xLeft": 110.0, "xRight": 130.0}]}, stats=stats)

    assert calls == []
    assert updated == rhythms
    assert stats == {"page_clean": [], "band_clean": [],
                     "band_adopted": [], "disagreements": []}


def test_rhythm_cache_version_bumped_for_dual_cut() -> None:
    """P0b 改了 class-5 读数口径：缓存版本 7→8，旧缓存自然失效。"""
    from aiaomr.score.rhythm_second_opinion import from_cache, to_cache

    geometry = {1: _measure(1)}
    data = to_cache(geometry)

    assert data["version"] == 8
    assert from_cache(data) == geometry
    assert from_cache({**data, "version": 7}) == {}


def test_rest_unknown_measure_is_reread_from_full_page(monkeypatch) -> None:
    """class-5 视频尺度：系统带裁切改变 adaptive_cut（实测差 1 灰度级）会把八分休止读成
    unknown；对这类小节用整页灰度重读同一系统，只有重读干净且拍和自洽才采纳（m31）。"""
    from aiaomr.score import rhythm_second_opinion as opinion

    unresolved = MeasureRhythm(
        measure=1, beats=(RhythmBeat(x=120.0, duration=None, dots=0, rest=True,
                                     evidence=("rest_kind:unknown",)),),
        status="partial", abstain="rest_unknown", sumMatches=None,
        sumReason="symbols_unknown")
    clean = MeasureRhythm(measure=1, beats=(_beat(100.0, "quarter"),),
                          status="ok", abstain=None, sumMatches=True, sumReason="complete")
    calls: list[tuple[tuple[int, ...], float | None]] = []

    def fake_read(arr, system, signatures, **kwargs):
        calls.append((tuple(arr.shape), kwargs.get("cut")))
        return [unresolved] if arr.shape == (8, 8) else [clean]

    monkeypatch.setattr(opinion, "_system_band", lambda arr, system, deg: (
        np.zeros((8, 8), np.uint8), system))
    monkeypatch.setattr(opinion, "_gray", lambda image: np.zeros((40, 40), np.uint8))
    monkeypatch.setattr(opinion, "read_system_rhythm", fake_read)
    monkeypatch.setattr("aiaomr.score.verify.onset_anchor.onsets_of_blocks",
                        lambda *args, **kwargs: [object()])

    updated = opinion.refine_rhythms_with_tab_onsets(
        _video_pageset(), [np.zeros((400, 600), np.uint8)], _SIGNATURES,
        {1: unresolved}, {1: [{"string": 1, "tied": False, "glyphs": 1, "x": 120.0,
                               "xLeft": 110.0, "xRight": 130.0}]})

    assert updated[1] is clean
    # 带内先 page cut 版、再 band cut 版（cut=None），整页二次读仍用 page cut
    #（adaptive_cut(全零灰图) = 60）。
    assert calls == [((8, 8), 60.0), ((8, 8), None), ((40, 40), 60.0)]

    # 重读不干净（拍和不自洽）时不采纳，保留原读。
    unclean = MeasureRhythm(measure=1, beats=(_beat(100.0, "quarter"),), status="ok",
                            abstain=None, sumMatches=False, sumReason="underfilled")

    def fake_unclean(arr, system, signatures, **kwargs):
        return [unresolved] if arr.shape == (8, 8) else [unclean]

    monkeypatch.setattr(opinion, "read_system_rhythm", fake_unclean)
    kept = opinion.refine_rhythms_with_tab_onsets(
        _video_pageset(), [np.zeros((400, 600), np.uint8)], _SIGNATURES,
        {1: unresolved}, {1: [{"string": 1, "tied": False, "glyphs": 1, "x": 120.0,
                               "xLeft": 110.0, "xRight": 130.0}]})
    assert kept[1] is unresolved


def _geometry_cuts(monkeypatch, pageset, wanted: set[int]) -> list[float | None]:
    """跑一次几何读数（串行路径），收集每个系统带传给 `read_system_rhythm` 的 cut。"""
    from aiaomr.score import rhythm_second_opinion as opinion

    seen: list[float | None] = []

    def fake_read(arr, system, signatures, **kwargs):
        seen.append(kwargs.get("cut"))
        return []

    monkeypatch.setattr(opinion, "read_system_rhythm", fake_read)
    monkeypatch.setattr(opinion, "_gray", lambda image: np.zeros((400, 600), np.uint8))
    opinion.geometry_by_measure(
        pageset, [np.zeros((400, 600), np.uint8)], _SIGNATURES, wanted)
    return seen


def test_video_scale_reads_blank_colored_overlay(monkeypatch) -> None:
    """class-5 视频路径：PIL 页先做彩色/UI 置白再读（深色彩色块不能当墨）。"""
    from aiaomr.score import rhythm_second_opinion as opinion

    canvas = np.full((400, 600, 3), 255, np.uint8)
    canvas[40:80, 50:120] = (30, 40, 160)  # 深蓝 UI 块
    canvas[180:220, 180:260] = 0           # 真墨
    captured: list[np.ndarray] = []

    def fake_read(arr, system, signatures, **kwargs):
        captured.append(np.array(arr, copy=True))
        return []

    monkeypatch.setattr(opinion, "read_system_rhythm", fake_read)
    monkeypatch.setattr(opinion, "_system_band", lambda arr, system, deg: (
        np.zeros((8, 8), np.uint8), system))
    monkeypatch.setattr("aiaomr.score.verify.onset_anchor.onsets_of_blocks",
                        lambda *args, **kwargs: [object()])
    unresolved = MeasureRhythm(
        measure=1, beats=(RhythmBeat(x=100.0, duration=None, dots=0, rest=True,
                                     evidence=("rest_kind:unknown",)),),
        status="partial", abstain="rest_unknown", sumMatches=False,
        sumReason="symbols_unknown")
    blocks = {1: [{"string": 1, "tied": False, "glyphs": 1, "x": 100.0,
                   "xLeft": 90.0, "xRight": 110.0}]}

    opinion.refine_rhythms_with_tab_onsets(
        _video_pageset(), [Image.fromarray(canvas)], _SIGNATURES,
        {1: unresolved}, blocks)

    full_page = [item for item in captured if item.shape == (400, 600)]
    assert full_page
    assert int(full_page[-1][60, 80]) == 255  # 彩色 UI 置白
    assert int(full_page[-1][200, 220]) == 0  # 无彩墨迹保留


def test_geometry_reads_share_one_page_cut(monkeypatch) -> None:
    """class-5 几何池：每页只算一次整页 cut，透传给该页每个系统的几何读数。"""
    from aiaomr.score import rhythm_second_opinion as opinion

    monkeypatch.setattr(opinion, "adaptive_cut", lambda arr: 137.0)

    seen = _geometry_cuts(monkeypatch, _video_pageset(), {1})

    assert seen == [137.0]


def test_geometry_reads_leave_class3_without_cut(monkeypatch) -> None:
    """class-3（deg≈35.5）默认路径不传 cut：继续走旧的按图自适应阈值。"""
    from aiaomr.score import rhythm_second_opinion as opinion

    monkeypatch.setattr(opinion, "adaptive_cut", lambda arr: 137.0)

    seen = _geometry_cuts(monkeypatch, _pageset(35.5, 3), {1})

    assert seen == [None]


def test_geometry_payload_carries_page_cut(monkeypatch) -> None:
    """进程池路径的 payload 必须带该页 cut：`_payload_of` → `_read_task` 往返不丢。"""
    from aiaomr.score import rhythm_second_opinion as opinion

    system = _video_pageset().pages[0].systems[0]
    seen: list[float | None] = []

    def fake_read(band, system_arg, signatures, **kwargs):
        seen.append(kwargs.get("cut"))
        return []

    monkeypatch.setattr(opinion, "read_system_rhythm", fake_read)
    payload = opinion._payload_of(
        (np.zeros((12, 12), np.uint8), opinion._BandRead(system, 183.0)), [])

    opinion._read_task(payload)

    assert seen == [183.0]


