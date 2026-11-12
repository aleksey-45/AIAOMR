"""T4 符号族真图回归（六兆年，`out/tmp/bench-symbol/run/rokunen` 冷 run；无产物跳过）。

m34：`(9) 9 (9) 14` 括号块曾被机器 abstain；m146：第 5 个 9 被连音弧污染；
m147：`10` 两个数字被弧线连成一块的残留缺口（不接线）；m69：附点二分音跨 3 拍长连音，
TAB 不印数字。语料来源与判据见 `docs/detectors.md`。
"""

from __future__ import annotations

from pathlib import Path

import pytest
from PIL import Image

from aiaomr.kernel.ir import TimeSignature
from aiaomr.score.tab.read import read_tab_facts

ROOT = Path(__file__).resolve().parents[2]
RUN = ROOT / "out" / "tmp" / "bench-symbol" / "run" / "rokunen"

pytestmark = [
    pytest.mark.slow,
    pytest.mark.skipif(not (RUN / "pageset.json").exists(),
                       reason="需要 out/tmp/bench-symbol/run/rokunen（T4 冷 run 产物）"),
]


@pytest.fixture(scope="module")
def rokunen_tab(check_glyphs_parts):
    parts = check_glyphs_parts(RUN)
    if parts is None:
        pytest.skip("需要 out/tmp/bench-symbol/run/rokunen（T4 冷 run 产物）")
    _tool, _run, tasks, systems, images = parts
    return read_tab_facts(tasks, systems, images, None)


def _labels(facts, measure: int):
    return facts.machine_labels_by_measure.get(measure, [])


def test_m34_parenthesized_blocks_are_tied_and_readable(rokunen_tab) -> None:
    """`(9)` 括号块：括号剥离后按 1 个字形标 tied，内层数字 9 读得出。"""
    blocks = rokunen_tab.blocks_by_measure[34]
    labels = _labels(rokunen_tab, 34)

    assert [block["tied"] for block in blocks] == [True, False, True, False]
    assert [block["glyphs"] for block in blocks] == [1, 1, 1, 2]
    assert labels[0] is not None and labels[0].labels == ("9",)
    assert labels[1] is not None and labels[1].labels == ("9",)
    assert labels[3] is not None and labels[3].labels == ("1", "4")


def test_m146_slur_polluted_digit_is_read(rokunen_tab) -> None:
    """连音弧压在数字上时（第 5 个 9）字形仍要分类出来，不再整块 abstain。"""
    labels = _labels(rokunen_tab, 146)

    assert all(label is not None for label in labels)
    assert labels[4] is not None and labels[4].labels == ("9",)


def test_m147_two_digit_legato_block_stays_abstain_evidence(rokunen_tab) -> None:
    """已知缺口：`10` 的两个数字被弧线连成一个超宽连通域，块仍 abstain（不接线，留证据）。

    修复它需要"无数字音的几何音高补齐"（T4c 的 R-12 方案），而该推理要接进读小节层；
    本轮样本只有 1 个（<3 门槛），按回退条款保留模型读数。
    """
    labels = _labels(rokunen_tab, 147)

    assert labels[4] is None
    suspect = [item for item in rokunen_tab.suspects if item["measure"] == 147]
    assert suspect and suspect[0]["reason"] == "glyph-count"


def test_m69_long_tie_marks_second_beat() -> None:
    """长连音弧（约 24 格）要认出：m69 第 2 拍是连音后半，读小节时按同弦同品延续。"""
    from aiaomr.kernel.contracts import PageSet
    from aiaomr.score.rhythm_second_opinion import geometry_by_measure

    pageset = PageSet.model_validate_json((RUN / "pageset.json").read_text(encoding="utf-8"))
    images = [Image.open(page.path).convert("RGB") for page in pageset.pages]
    found = geometry_by_measure(
        pageset, images, [TimeSignature(measure=1, beats=4, beatType=4)], [69]
    )

    beats = found[69].beats
    assert [bool(beat.tie) for beat in beats] == [False, True, False]
