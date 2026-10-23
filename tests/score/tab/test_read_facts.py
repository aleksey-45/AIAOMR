"""`score/tab/read.py` 的中间流程测试：裁片数组 + 模型读数 → 字形标签 / A8 事实。"""

from __future__ import annotations

import numpy as np

from aiaomr.kernel.contracts import Crop, MeasureBox, MeasureRead, MeasureTask
from aiaomr.kernel.ir import Beat, Digit, Evidence, Note
from aiaomr.score.locate.tab.bars import find_bars
from aiaomr.score.tab.read import read_tab_facts
from aiaomr.score.verify.digit_check import check_digit_counts
from aiaomr.score.verify.digit_check import check_glyph_labels
from tests.fixtures.pages import one_system_page, paint_tab_digit, system_of

HEIGHT = 700
WIDTH = 1600
DEG = 12
TAB_SPACING = 18.0
BARS = (60, 400, 740, 1080, 1420)
EVIDENCE = Evidence(system=1, crop=[0, 0, WIDTH, HEIGHT], call="c1")


def _page_and_system():
    arr, bands = one_system_page(width=WIDTH, height=HEIGHT, deg=DEG, margin=160, bars=BARS)
    system = system_of(bands, tab_spacing=int(TAB_SPACING), page_width=WIDTH)
    system.measures = find_bars(arr, system, deg=float(DEG))
    # 合成页没有谱号区：headerX1 取一个小的固定值，避免整页被当成"引用条"跳过。
    system = system.model_copy(update={"headerX1": 100.0})
    return arr, system


def _measure_center(system, index: int) -> float:
    box = next(box for box in system.measures if box.index == index)
    return (box.x0 + box.x1) / 2.0


def _note(fret: int, digit: str) -> Note:
    return Note(
        string=2,
        fret=fret,
        tie=False,
        tieFromPrevious=False,
        digit=Digit(value=digit, glyphs=len(digit), bound=True),
        techniques=[],
        pitch=40,
        pitchClaim=None,
    )


def _build(digit_texts: dict[int, str], model_digits: dict[int, str]):
    """画 N 个小节（每小节一个字形），构造 tasks/systems/images/reads。"""
    arr, system = _page_and_system()
    row = system.tabLines[2]
    indices = sorted(int(index) for index in digit_texts)
    for measure_index in indices:
        paint_tab_digit(arr, row, int(_measure_center(system, measure_index)),
                        digit_texts[str(measure_index)], TAB_SPACING)

    tasks: list[MeasureTask] = []
    images: dict[str, np.ndarray] = {}
    reads: list[MeasureRead] = []
    for measure_index in indices:
        box = next(box for box in system.measures if box.index == measure_index)
        call_id = f"01s01p{measure_index:02d}"
        tasks.append(
            MeasureTask(
                system=system.id,
                measures=[MeasureBox(index=measure_index, x0=box.x0, x1=box.x1, width=box.x1 - box.x0)],
                crop=Crop(
                    path="", box=[0, 0, WIDTH, HEIGHT], kind="system",
                    px=WIDTH * HEIGHT, deg=float(DEG), has_clef=True,
                ),
                hints={"page": 1, "system": system.id, "hasStrip": False, "stripPx": 0},
                callId=call_id,
            )
        )
        images[call_id] = arr.copy()
        digit = model_digits[str(measure_index)]
        reads.append(
            MeasureRead(
                index=measure_index,
                beats=[Beat(duration="quarter", dots=0, rest=False,
                            notes=[_note(0 if digit == "X" else int(digit), digit)],
                            prov="read", evidence=EVIDENCE)],
            )
        )
    systems = {(1, system.id): system}
    return tasks, systems, images, reads


def test_digit_labels_are_recovered_and_agree() -> None:
    tasks, systems, images, reads = _build({"1": "6", "2": "6", "3": "6", "4": "6"},
                                           {"1": "6", "2": "6", "3": "6", "4": "6"})

    tab = read_tab_facts(tasks, systems, images, reads)

    assert tab.classes.get("6", 0) >= 4  # 4 个模型种子 + 1 个 SVG 先验
    for measure_index in (1, 2, 3, 4):
        label = tab.labels_by_measure[measure_index][0]
        assert label is not None and label.labels == ("6",) and label.value == 6
    assert check_glyph_labels(tab.facts) == []


def test_misread_digit_fires_a8() -> None:
    """第 4 小节模型把 6 读成 3：字形库把它投回 6，A8 报出来。"""
    tasks, systems, images, reads = _build({"1": "6", "2": "6", "3": "6", "4": "6"},
                                           {"1": "6", "2": "6", "3": "6", "4": "3"})

    tab = read_tab_facts(tasks, systems, images, reads)
    alarms = check_glyph_labels(tab.facts)

    assert len(alarms) == 1
    alarm = alarms[0]
    assert alarm.rule == "A8" and alarm.measure == 4
    assert alarm.claimed == "3" and alarm.expected == "6"


def test_mute_x_is_labeled_like_digits() -> None:
    tasks, systems, images, reads = _build({"1": "X", "2": "X", "3": "X", "4": "X"},
                                           {"1": "X", "2": "X", "3": "X", "4": "X"})

    tab = read_tab_facts(tasks, systems, images, reads)

    label = tab.labels_by_measure[1][0]
    assert label is not None and label.labels == ("X",) and label.mute is True
    assert label.value is None  # 不是品数
    assert check_glyph_labels(tab.facts) == []


def test_mute_x_mismatch_fires_like_a_digit() -> None:
    tasks, systems, images, reads = _build({"1": "X", "2": "X", "3": "X", "4": "X"},
                                           {"1": "X", "2": "X", "3": "X", "4": "6"})

    tab = read_tab_facts(tasks, systems, images, reads)
    alarms = check_glyph_labels(tab.facts)

    assert len(alarms) == 1
    assert alarms[0].claimed == "6" and alarms[0].expected == "X"


def test_single_sample_class_abstains() -> None:
    tasks, systems, images, reads = _build({"1": "5"}, {"1": "5"})

    tab = read_tab_facts(tasks, systems, images, reads)

    assert tab.labels_by_measure[1][0] is None
    assert tab.abstained_blocks >= 1
    assert tab.facts[0].geom_label is None
    assert check_glyph_labels(tab.facts) == []

def test_underread_measure_is_flagged_by_a8b() -> None:
    """模型只读出 1 个音，但几何有 2 个块 → A8b 抓漏读。"""
    arr, system = _page_and_system()
    row = system.tabLines[2]
    paint_tab_digit(arr, row, int(_measure_center(system, 1)), "6", TAB_SPACING)
    paint_tab_digit(arr, row, int(_measure_center(system, 1)) + 80, "6", TAB_SPACING)

    box = next(box for box in system.measures if box.index == 1)
    call_id = "01s01p01"
    task = MeasureTask(
        system=system.id,
        measures=[MeasureBox(index=1, x0=box.x0, x1=box.x1, width=box.x1 - box.x0)],
        crop=Crop(path="", box=[0, 0, WIDTH, HEIGHT], kind="system",
                  px=WIDTH * HEIGHT, deg=float(DEG), has_clef=True),
        hints={"page": 1, "system": system.id, "hasStrip": False, "stripPx": 0},
        callId=call_id,
    )
    read = MeasureRead(
        index=1,
        beats=[Beat(duration="quarter", dots=0, rest=False,
                    notes=[_note(6, "6")], prov="read", evidence=EVIDENCE)],
    )

    tab = read_tab_facts([task], {(1, system.id): system}, {call_id: arr}, [read])
    alarms = check_digit_counts(tab.counts)

    assert tab.counts[0].blocks == 2 and tab.counts[0].notes == 1
    assert tab.counts[0].unpaired_blocks == 1
    assert [alarm.rule for alarm in alarms] == ["A8b"]


def test_machine_read_needs_no_model_reads() -> None:
    """不传 reads：只用 SVG 模板读 TAB，返回块和标签，不产 A8/A8b 事实。"""
    tasks, systems, images, _reads = _build({"1": "6", "2": "6"},
                                            {"1": "6", "2": "6"})

    tab = read_tab_facts(tasks, systems, images)  # 纯机器读

    assert set(tab.blocks_by_measure) == {1, 2}
    assert tab.facts == []
    assert tab.counts == []
    assert tab.samples == []
    for measure_index in (1, 2):
        assert len(tab.labels_by_measure[measure_index]) == len(tab.blocks_by_measure[measure_index])
    assert len(tab.suspects) == tab.abstained_blocks
