"""P1b：class-5 观测模型二次读（`score/class5/ink_read.py`）合成测试。

口径：只 class-5 生效；每页 `observe()` 一次；只重读"几何读数不可信"小节所在系统；
只有新读数 `status=="ok"`、`sumMatches is True`、无 abstain 才替换**目标小节**；
质量门 `bimodal=False` 时原样保留；class-3 不调用 observe/重读（字节不变）。
"""

from __future__ import annotations

from types import SimpleNamespace

import numpy as np
from PIL import Image

from aiaomr.kernel.contracts import Page, PageSet
from aiaomr.kernel.ir import TimeSignature
from aiaomr.score.class5 import ink_read
from aiaomr.score.staff.rhythm_types import MeasureRhythm, RhythmBeat
from tests.fixtures.pages import staff_system

_SIGNATURES = [TimeSignature(measure=1, beats=4, beatType=4)]


def _pageset(class_: int) -> PageSet:
    system = staff_system(
        lines=(100.0, 117.0, 134.0, 151.0, 168.0),
        boxes=((40.0, 110.0), (110.0, 220.0), (220.0, 360.0)),
        system_id=1,
        page=1,
        tab_y0=200.0,
        tab_y1=260.0,
    )
    page = Page(path="p.png", width=400, height=300, deg=17.0, systems=[system])
    return PageSet(pages=[page], **{"class": class_}, degGlobal=17.0)


def _image() -> Image.Image:
    return Image.new("L", (400, 300), 255)


def _clean(index: int) -> MeasureRhythm:
    return MeasureRhythm(
        measure=index,
        beats=(RhythmBeat(x=80.0 + 20.0 * index, duration="quarter", dots=0, rest=False,
                          evidence=("head_filled",)),),
        status="ok", abstain=None, sumMatches=True, sumReason="complete",
    )


def _sum_mismatch(index: int) -> MeasureRhythm:
    return MeasureRhythm(
        measure=index,
        beats=(RhythmBeat(x=80.0 + 20.0 * index, duration="half", dots=0, rest=False,
                          evidence=("head_filled",)),),
        status="ok", abstain=None, sumMatches=False, sumReason="underfilled",
    )


def _rest_unknown(index: int) -> MeasureRhythm:
    return MeasureRhythm(
        measure=index,
        beats=(RhythmBeat(x=80.0 + 20.0 * index, duration=None, dots=0, rest=True,
                          evidence=("rest_kind:unknown",)),),
        status="partial", abstain="rest_unknown", sumMatches=False, sumReason="symbols_unknown",
    )


def _observation(*, bimodal: bool = True) -> SimpleNamespace:
    return SimpleNamespace(
        cut=191.0,
        normalized=lambda: np.zeros((300, 400), dtype=np.uint8),
        quality={"bimodal": bimodal, "reason": None if bimodal else "low_contrast",
                 "inkFraction": 0.01, "contrastP99": 0.8},
    )


def test_clean_ink_reread_replaces_only_target_measures(monkeypatch) -> None:
    unresolved_sum = _sum_mismatch(1)
    untouched = _clean(2)
    unresolved_rest = _rest_unknown(3)
    reread_1, reread_3 = _clean(1), _clean(3)
    reread_untouched = _clean(2)
    observed: list[np.ndarray] = []
    calls: list[tuple[tuple[int, int], float | None]] = []

    def fake_observe(gray: np.ndarray) -> SimpleNamespace:
        observed.append(gray)
        return _observation()

    def fake_read(arr, system, signatures, *, cut=None, group_beam_layers=False):
        calls.append((tuple(arr.shape), cut))
        return [reread_1, reread_untouched, reread_3]

    monkeypatch.setattr(ink_read, "observe", fake_observe)
    monkeypatch.setattr(ink_read, "read_system_rhythm", fake_read)

    updated, stats = ink_read.refine_with_ink(
        _pageset(5), [_image()], _SIGNATURES,
        {1: unresolved_sum, 2: untouched, 3: unresolved_rest},
    )

    assert updated[1] is reread_1
    assert updated[3] is reread_3
    assert updated[2] is untouched
    # 每页 observe 一次、同系统只重读一次；用归一化图 + 该页 cut。
    assert len(observed) == 1
    assert calls == [((300, 400), 191.0)]
    assert stats["pages"] == 1 and stats["systems"] == 1 and stats["targets"] == 2
    assert stats["adopted"] == [1, 3]
    assert stats["rejected"] == []


def test_unclean_reread_keeps_original_read(monkeypatch) -> None:
    unresolved = _sum_mismatch(1)
    monkeypatch.setattr(ink_read, "observe", lambda gray: _observation())
    monkeypatch.setattr(
        ink_read, "read_system_rhythm",
        lambda arr, system, signatures, *, cut=None, group_beam_layers=False: [
            _sum_mismatch(1)],
    )

    updated, stats = ink_read.refine_with_ink(_pageset(5), [_image()], _SIGNATURES,
                                              {1: unresolved})

    assert updated[1] is unresolved
    assert stats["adopted"] == []
    assert stats["rejected"] == [{"measure": 1, "reason": "underfilled"}]


def test_class3_returns_original_without_observe_or_reread(monkeypatch) -> None:
    unresolved = _sum_mismatch(1)

    def fail(*_args, **_kwargs):
        raise AssertionError("class-3 不许调用观测模型/二次读")

    monkeypatch.setattr(ink_read, "observe", fail)
    monkeypatch.setattr(ink_read, "read_system_rhythm", fail)

    updated, stats = ink_read.refine_with_ink(_pageset(3), [_image()], _SIGNATURES,
                                              {1: unresolved})

    assert updated == {1: unresolved}
    assert stats == {}


def test_low_contrast_page_is_skipped_by_quality_gate(monkeypatch) -> None:
    unresolved = _rest_unknown(1)
    monkeypatch.setattr(ink_read, "observe", lambda gray: _observation(bimodal=False))
    monkeypatch.setattr(
        ink_read, "read_system_rhythm",
        lambda *args, **kwargs: (_ for _ in ()).throw(AssertionError("质量门不过不许重读")),
    )

    updated, stats = ink_read.refine_with_ink(_pageset(5), [_image()], _SIGNATURES,
                                              {1: unresolved})

    assert updated[1] is unresolved
    assert stats["adopted"] == []
    assert stats["skipped"] == [{"measure": 1, "reason": "page_not_bimodal"}]
    assert stats["pageQuality"][0]["bimodal"] is False


def test_colored_overlay_is_blanked_before_observe(monkeypatch) -> None:
    """观测模型吃的是"彩色/UI 置白"后的灰度：深色彩色覆盖块不能被当成墨。"""
    canvas = Image.new("RGB", (400, 300), (255, 255, 255))
    pixels = canvas.load()
    for y in range(40, 120):
        for x in range(30, 150):
            pixels[x, y] = (30, 40, 160)  # 深蓝 UI 块：灰度暗但彩度高
    for y in range(180, 220):
        for x in range(180, 260):
            pixels[x, y] = (0, 0, 0)  # 真墨
    observed: list[np.ndarray] = []

    def fake_observe(gray: np.ndarray) -> SimpleNamespace:
        observed.append(gray)
        return _observation()

    monkeypatch.setattr(ink_read, "observe", fake_observe)
    monkeypatch.setattr(
        ink_read, "read_system_rhythm",
        lambda arr, system, signatures, *, cut=None, group_beam_layers=False: [_clean(1)],
    )

    ink_read.refine_with_ink(_pageset(5), [canvas], _SIGNATURES, {1: _sum_mismatch(1)})

    gray = observed[0]
    assert int(gray[80, 80]) == 255  # 彩色 UI 块被置白
    assert int(gray[200, 220]) == 0  # 无彩墨迹保留
