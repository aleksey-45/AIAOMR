"""T17：TAB 两遍链共享 `_prepare_task` 的 run 内记忆化（输出逐字段等价）。

用合成页画 TAB 数字（同 tests/score/tab/test_read_facts.py 的画法），只用机器读，
不依赖任何真实 run 产物。
"""

from __future__ import annotations

from collections import defaultdict

import numpy as np

from aiaomr.kernel.contracts import Crop, MeasureBox, MeasureRead, MeasureTask
from aiaomr.kernel.ir import Beat, Digit, Evidence, Note
from aiaomr.score.locate.tab.bars import find_bars
from aiaomr.score.tab import facts_scan as tab_impl
from aiaomr.score.tab.read import read_tab_facts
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
    return arr, system.model_copy(update={"headerX1": 100.0})


def _measure_center(system, index: int) -> float:
    box = next(box for box in system.measures if box.index == index)
    return (box.x0 + box.x1) / 2.0


def _note(fret: int, digit: str) -> Note:
    return Note(
        string=2, fret=fret, tie=False, tieFromPrevious=False,
        digit=Digit(value=digit, glyphs=len(digit), bound=True),
        techniques=[], pitch=40, pitchClaim=None,
    )


def _build(indices: tuple[int, ...]):
    """每个小节画一个 TAB 数字，构造 tasks/systems/images/reads（每片图是独立数组）。"""
    arr, system = _page_and_system()
    row = system.tabLines[2]
    for measure_index in indices:
        paint_tab_digit(arr, row, int(_measure_center(system, measure_index)),
                        "6", TAB_SPACING)

    tasks: list[MeasureTask] = []
    images: dict[str, np.ndarray] = {}
    reads: list[MeasureRead] = []
    for measure_index in indices:
        box = next(box for box in system.measures if box.index == measure_index)
        call_id = f"01s01p{measure_index:02d}"
        tasks.append(MeasureTask(
            system=system.id,
            measures=[MeasureBox(index=measure_index, x0=box.x0, x1=box.x1,
                                 width=box.x1 - box.x0)],
            crop=Crop(path="", box=[0, 0, WIDTH, HEIGHT], kind="system",
                      px=WIDTH * HEIGHT, deg=float(DEG), has_clef=True),
            hints={"page": 1, "system": system.id, "hasStrip": False, "stripPx": 0},
            callId=call_id,
        ))
        images[call_id] = arr.copy()  # 每片独立数组：用 id() 就能反查 callId
        reads.append(MeasureRead(index=measure_index, beats=[
            Beat(duration="quarter", dots=0, rest=False, notes=[_note(6, "6")],
                 prov="read", evidence=EVIDENCE)]))
    return tasks, {(1, system.id): system}, images, reads


def _count_prepare_calls(monkeypatch):
    """计数 `_prepare_task` 里的两次扫描；按图对象 id 归到 callId。"""
    scanned: dict[int, list[str]] = defaultdict(list)
    glyphs: dict[int, list[str]] = defaultdict(list)

    def scan(image, layout, string_count):
        scanned[id(image)].append("scan")
        return original_scan(image, layout, string_count)

    def glyph(image, blocks, spacing, line_rows):
        glyphs[id(image)].append("glyphs")
        return original_glyph(image, blocks, spacing, line_rows)

    original_scan = tab_impl.scan_blocks_in_crop
    original_glyph = tab_impl.glyphs_of
    monkeypatch.setattr(tab_impl, "scan_blocks_in_crop", scan)
    monkeypatch.setattr(tab_impl, "glyphs_of", glyph)
    return scanned, glyphs


def _counts_by_call(images, calls: dict[int, list[str]], ids: dict[str, int]) -> dict[str, int]:
    return {call_id: len(calls[ids[call_id]]) for call_id in images}


def test_prepare_task_memoized_across_passes(monkeypatch) -> None:
    """pass1+pass2 共用 `prepared` 时同一 callId 只扫描/切字形一次，输出逐字段相等。"""
    tasks, systems, images, reads = _build((1, 2, 3))
    ids = {call_id: id(image) for call_id, image in images.items()}
    scanned, glyphs = _count_prepare_calls(monkeypatch)

    prepared: dict = {}
    pass1 = read_tab_facts(tasks, systems, images, None, prepared=prepared)
    pass2 = read_tab_facts(tasks, systems, images, reads, prepared=prepared)

    assert _counts_by_call(images, scanned, ids) == {call_id: 1 for call_id in images}
    assert _counts_by_call(images, glyphs, ids) == {call_id: 1 for call_id in images}

    # 与不传 prepared 的旧路径（每个 pass 各自重算）逐字段相等。
    fresh1 = read_tab_facts(tasks, systems, images, None)
    fresh2 = read_tab_facts(tasks, systems, images, reads)
    assert pass1.labels_by_measure == fresh1.labels_by_measure
    assert pass1.blocks_by_measure == fresh1.blocks_by_measure
    assert pass1.suspects == fresh1.suspects
    assert pass2.labels_by_measure == fresh2.labels_by_measure
    assert pass2.blocks_by_measure == fresh2.blocks_by_measure
    assert pass2.suspects == fresh2.suspects
    assert pass2.machine_labels_by_measure == fresh2.machine_labels_by_measure
    assert pass2.abstained_blocks == fresh2.abstained_blocks
    assert pass2.classes == fresh2.classes


def test_prepare_task_recomputes_without_prepared(monkeypatch) -> None:
    """不传 `prepared`（默认 None）保持旧行为：每次调用都重新扫描。"""
    tasks, systems, images, reads = _build((1,))
    ids = {call_id: id(image) for call_id, image in images.items()}
    scanned, _glyphs = _count_prepare_calls(monkeypatch)

    read_tab_facts(tasks, systems, images, None)
    read_tab_facts(tasks, systems, images, reads)

    assert _counts_by_call(images, scanned, ids) == {call_id: 2 for call_id in images}
