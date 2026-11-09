"""T22d：TAB pass2 复用 pass1 结果（机器标签 / 归一化字形）的等价测试。

合成页画 TAB 数字（同 tests/score/tab/test_read_facts.py 的画法），只比 pass2 输出是否逐字段相同。
"""

from __future__ import annotations

from collections import defaultdict

import numpy as np

from aiaomr.kernel.contracts import Crop, MeasureBox, MeasureRead, MeasureTask
from aiaomr.kernel.ir import Beat, Digit, Evidence, Note
from aiaomr.score.locate.tab.bars import find_bars
from aiaomr.score.tab import facts as tab_facts
from aiaomr.score.tab.read import read_tab_facts
from tests.fixtures.pages import one_system_page, paint_tab_digit, system_of

HEIGHT = 700
WIDTH = 1600
DEG = 12
TAB_SPACING = 18.0
BARS = (60, 400, 740, 1080, 1420)
EVIDENCE = Evidence(system=1, crop=[0, 0, WIDTH, HEIGHT], call="c1")


def _build(indices: tuple[int, ...]):
    arr, bands = one_system_page(width=WIDTH, height=HEIGHT, deg=DEG, margin=160, bars=BARS)
    system = system_of(bands, tab_spacing=int(TAB_SPACING), page_width=WIDTH)
    system.measures = find_bars(arr, system, deg=float(DEG))
    system = system.model_copy(update={"headerX1": 100.0})
    row = system.tabLines[2]
    for measure_index in indices:
        box = next(box for box in system.measures if box.index == measure_index)
        paint_tab_digit(arr, row, int((box.x0 + box.x1) / 2.0), "6", TAB_SPACING)
    tasks, images, reads = [], {}, []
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
        images[call_id] = arr.copy()
        reads.append(MeasureRead(index=measure_index, beats=[
            Beat(duration="quarter", dots=0, rest=False, notes=[
                Note(string=2, fret=6, tie=False, tieFromPrevious=False,
                     digit=Digit(value="6", glyphs=1, bound=True),
                     techniques=[], pitch=40, pitchClaim=None)],
                 prov="read", evidence=EVIDENCE)]))
    return tasks, {(1, system.id): system}, images, reads


def _fields(tab) -> tuple:
    return (tab.blocks_by_measure, tab.labels_by_measure, tab.suspects,
            tab.machine_labels_by_measure, tab.abstained_blocks, tab.classes,
            tab.removed)


def test_pass2_reuses_pass1_machine_labels(monkeypatch) -> None:
    """pass2 传入 pass1 的机器标签时不再重跑 `_machine_labels`，输出与自算逐字段相同。"""
    tasks, systems, images, reads = _build((1, 2, 3))
    prepared: dict = {}
    derived: dict = {}
    tab1 = read_tab_facts(tasks, systems, images, None, prepared=prepared, derived=derived)

    calls: list[int] = []
    original = tab_facts._machine_labels
    monkeypatch.setattr(tab_facts, "_machine_labels",
                        lambda *args, **kwargs: calls.append(1) or original(*args, **kwargs))

    reused = read_tab_facts(tasks, systems, images, reads, prepared=prepared, derived=derived,
                            machine_labels=tab1.machine_labels_by_measure)
    assert calls == []  # 复用时没有调用 `_machine_labels`
    fresh = read_tab_facts(tasks, systems, images, reads)
    assert calls == [1]  # 对照路径照常算一次
    assert _fields(reused) == _fields(fresh)
    assert reused.machine_labels_by_measure == tab1.machine_labels_by_measure


def test_pass2_reuses_normalized_glyphs(monkeypatch) -> None:
    """pass2 复用 pass1 的归一化字形：`normalize` 不再重复调用，输出不变。"""
    tasks, systems, images, reads = _build((1, 2))
    prepared: dict = {}
    derived: dict = {}
    tab1 = read_tab_facts(tasks, systems, images, None, prepared=prepared, derived=derived)

    count: list[int] = []
    original = tab_facts.normalize
    monkeypatch.setattr(tab_facts, "normalize",
                        lambda mask: count.append(1) or original(mask))
    reused = read_tab_facts(tasks, systems, images, reads, prepared=prepared, derived=derived,
                            machine_labels=tab1.machine_labels_by_measure)
    assert count == []  # 归一化字形全部来自 derived
    fresh = read_tab_facts(tasks, systems, images, reads)
    assert _fields(reused) == _fields(fresh)


def test_pass2_reuse_is_deterministic() -> None:
    """同一输入连续两次复用路径：输出逐字段/逐样本相同（近邻投票确定性）。"""
    tasks, systems, images, reads = _build((1, 2, 3))
    prepared: dict = {}
    derived: dict = {}
    tab1 = read_tab_facts(tasks, systems, images, None, prepared=prepared, derived=derived)
    first = read_tab_facts(tasks, systems, images, reads, prepared=prepared, derived=derived,
                           machine_labels=tab1.machine_labels_by_measure)
    second = read_tab_facts(tasks, systems, images, reads, prepared=prepared, derived=derived,
                            machine_labels=tab1.machine_labels_by_measure)
    assert _fields(first) == _fields(second)
    assert [sample.mask.tolist() for sample in first.samples] == [
        sample.mask.tolist() for sample in second.samples]


def test_parallel_classify_matches_serial(monkeypatch) -> None:
    """线程池分类（T22d ②）与串行逐字段相同：标签/机器标签/suspects/样本一致。"""
    tasks, systems, images, reads = _build((1, 2, 3))
    monkeypatch.setattr(tab_facts, "_CLASSIFY_THREADS", 1)
    serial = read_tab_facts(tasks, systems, images, None)
    serial2 = read_tab_facts(tasks, systems, images, reads)
    monkeypatch.setattr(tab_facts, "_CLASSIFY_THREADS", 4)
    parallel = read_tab_facts(tasks, systems, images, None)
    parallel2 = read_tab_facts(tasks, systems, images, reads)
    assert _fields(serial) == _fields(parallel)
    assert _fields(serial2) == _fields(parallel2)
    assert list(serial.labels_by_measure) == list(parallel.labels_by_measure)


def test_parallel_classify_deterministic(monkeypatch) -> None:
    """线程池分类连续三次输出完全相同（无竞态/并列裁决漂移）。"""
    tasks, systems, images, reads = _build((1, 2, 3))
    monkeypatch.setattr(tab_facts, "_CLASSIFY_THREADS", 4)
    runs = [read_tab_facts(tasks, systems, images, reads) for _ in range(3)]
    assert _fields(runs[0]) == _fields(runs[1]) == _fields(runs[2])
