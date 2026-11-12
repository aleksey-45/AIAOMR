"""打上花火页 1 节奏真图门（N2）：m26/m28 的短第二梁 → 16 分；画廊完整双梁零回归。

真图门只读本地语料；缺图时跳过（与其它 corpus 门同口径）。
"""

from __future__ import annotations

from pathlib import Path

import numpy as np
import pytest

from aiaomr.kernel.ir import TimeSignature
from aiaomr.score import rhythm_second_opinion as rso
from aiaomr.score.locate.page import locate
from aiaomr.score.locate.staff.numbers import read_printed_chain
from aiaomr.score.staff.rhythm import read_system_rhythm

ROOT = Path(__file__).resolve().parents[2]
HANABI = Path(r"E:/Bass Guitar/AIAOMR/打上花火/打上花火#1.png")
GALLERY = ROOT / "tests/fixtures/staff/gallery/export/page01.png"

pytestmark = pytest.mark.slow

_TS = [TimeSignature(measure=1, beats=4, beatType=4)]
#: display m10（印刷号 26）真值：附点八分 + 短梁 16 分 + tie 链。
M26 = [("quarter", 0, False), ("eighth", 1, False), ("16th", 0, False),
       ("eighth", 0, True), ("eighth", 0, False), ("eighth", 0, False),
       ("eighth", 0, False)]
#: display m12（印刷号 28）真值：两组 16 分 tie 链。
M28 = [("quarter", 0, False), ("eighth", 1, False), ("16th", 0, False),
       ("eighth", 1, True), ("16th", 0, False), ("16th", 0, True),
       ("eighth", 1, False)]


def _system_rhythms(image, pageset):
    rows: dict[int, object] = {}
    for system in pageset.pages[0].systems:
        band, sub_system = rso._system_band(
            np.asarray(image.convert("L"), dtype=np.uint8), system,
            (system.y1 - system.y0) / 4.0)
        for measure in read_system_rhythm(band, sub_system, _TS):
            rows[int(measure.measure)] = measure
    return rows


def _printed_to_display(pageset, image, value: int) -> int:
    chain = read_printed_chain(pageset, [image])
    for entry in chain.entries:
        if entry.value == value and entry.anchor_bar is not None:
            return int(entry.anchor_bar)
    raise AssertionError(f"号链里没有印刷号 {value}")


def _check(measure, expected) -> None:
    assert measure.sumMatches is True
    assert measure.sumReason == "complete"
    got = [(beat.duration, beat.dots, bool(beat.tie)) for beat in measure.beats]
    assert got == expected
    assert "beam_layers:2" in measure.beats[2].evidence


def test_hanabi_m26_m28_short_hook_is_16th() -> None:
    if not HANABI.exists():
        pytest.skip("缺少 打上花火#1.png")
    pageset, images = locate([str(HANABI)], 3)
    rhythms = _system_rhythms(images[0], pageset)

    _check(rhythms[_printed_to_display(pageset, images[0], 26)], M26)
    _check(rhythms[_printed_to_display(pageset, images[0], 28)], M28)


def test_gallery_dotted_eighth_16th_full_beams_unchanged() -> None:
    if not GALLERY.exists():
        pytest.skip("缺少 gallery page01.png")
    pageset, images = locate([str(GALLERY)], 3)
    rhythms = _system_rhythms(images[0], pageset)
    expected = [("eighth", 1, False), ("16th", 0, False)] * 4

    for measure in (14, 15):
        got = rhythms[measure]
        assert got.sumMatches is True
        assert [(beat.duration, beat.dots, bool(beat.tie)) for beat in got.beats] == expected
