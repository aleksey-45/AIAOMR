"""`score/rhythm_second_opinion.py`：A1 失败小节的几何节奏第二意见（R-21 / 终裁）。

只用合成数据（不读图）：几何读数由测试直接给，验证"什么情况下采纳、什么情况下不动"。
"""

from __future__ import annotations

import threading

import pytest

from aiaomr.kernel.contracts import Skeleton, SkeletonProvenance
from aiaomr.kernel.ir import Beat, Evidence, Note, TimeSignature
from aiaomr.score import rhythm_second_opinion as second_opinion
from aiaomr.score.rhythm_second_opinion import (
    from_cache, geometry_by_measure, merge_reads, to_cache)
from aiaomr.score.staff.rhythm_types import MeasureRhythm, RhythmBeat
from aiaomr.kernel.contracts import MeasureRead

EVIDENCE = Evidence(system=1, crop=[0, 0, 100, 100], call="test")


def _note(beat: Beat) -> Beat:
    return beat.model_copy(update={"notes": [Note(string=1, fret=3, pitch=36)]})


def _skeleton(beats: int = 4, beat_type: int = 4) -> Skeleton:
    return Skeleton(
        timeSignatures=[TimeSignature(measure=1, beats=beats, beatType=beat_type)],
        keySignatures=[], tempos=[], tuning=[28, 33, 38, 43], stringCount=4,
        title="t", artist="", provenance=SkeletonProvenance(
            timeSignatures="read", tuning="derived", keySignatures="defaulted",
            tempos="defaulted", title="filename", artist="empty"),
    )


def _read(index: int, beats: list[Beat]) -> MeasureRead:
    return MeasureRead(index=index, beats=beats)


def _beat(duration: str, dots: int = 0, rest: bool = False, with_note: bool = False) -> Beat:
    beat = Beat(duration=duration, dots=dots, rest=rest, evidence=EVIDENCE)
    return _note(beat) if with_note else beat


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


def test_merge_skips_when_note_counts_differ() -> None:
    """模型音符拍数 ≠ 几何非休止拍数：不敢把音符往几何骨架上挂，原样保留。"""
    read = _read(3, [
        _beat("eighth", with_note=True), _beat("eighth"),
        _beat("eighth", with_note=True), _beat("eighth", with_note=True),
    ])
    geo = _geo(3, [("quarter", 0, False), ("quarter", 0, False)])
    merged, info = merge_reads([read], _skeleton(), {3: geo})
    assert info["adopted"] == []
    assert info["skipped"][0]["measure"] == 3
    assert merged[0].beats == read.beats


def test_merge_skips_when_geometry_not_confident() -> None:
    """几何 status 非 ok / sumMatches False / abstain：不采纳。"""
    read = _read(4, [_beat("eighth", with_note=True), _beat("eighth")])
    for geo in (
        _geo(4, [("quarter", 0, False)], status="partial"),
        _geo(4, [("quarter", 0, False)], sum_matches=False),
        _geo(4, [("quarter", 0, False)], abstain="rest_unknown"),
    ):
        merged, info = merge_reads([read], _skeleton(), {4: geo})
        assert info["adopted"] == []
        assert merged[0].beats == read.beats


def test_merge_leaves_a1_ok_measures_alone() -> None:
    """A1 已经和的小节即使几何有别的读法也不动（只兜底失败小节）。"""
    read = _read(5, [
        _beat("quarter", with_note=True), _beat("quarter", with_note=True),
        _beat("quarter", with_note=True), _beat("quarter", with_note=True),
    ])
    geo = _geo(5, [("quarter", 0, False)] * 2)
    merged, info = merge_reads([read], _skeleton(), {5: geo})
    assert info["adopted"] == []
    assert merged[0].beats == read.beats


def test_merge_rebuilds_beat_list_and_reports_sums() -> None:
    """拍数不同但音符拍数一致：按几何骨架重建拍列表（含休止），报告改前/改后拍和。"""
    read = _read(6, [
        _beat("eighth", with_note=True), _beat("eighth"),
        _beat("eighth", with_note=True), _beat("eighth"),
    ])
    geo = _geo(6, [("quarter", 0, False), ("quarter", 0, True),
                   ("quarter", 0, False), ("quarter", 0, True)])
    merged, info = merge_reads([read], _skeleton(), {6: geo})
    adopted = info["adopted"][0]
    assert (adopted["claimed"], adopted["expected"], adopted["after"]) == (16, 32, 32)
    assert adopted["mode"] == "rebuild"
    beats = merged[0].beats
    assert [beat.rest for beat in beats] == [False, True, False, True]
    assert [beat.duration for beat in beats] == ["quarter"] * 4
    assert sum(1 for beat in beats if beat.notes) == 2


def test_second_opinion_band_constant_is_locked() -> None:
    """AD-09 的读数带高与串行阈值是 §5.2 登记值；改它们先改规格。"""
    assert second_opinion._SECOND_OPINION_BAND_DEG == 8.0
    assert second_opinion._SECOND_OPINION_SERIAL_TASKS == 2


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


def test_merge_skips_machine_rebuild_when_tab_blocks_do_not_match() -> None:
    """TAB 块数与几何非休止拍数不一致（配对不齐）→ 不采纳，保留模型读数并记原因。"""
    read = _read(8, [_beat("quarter", with_note=True)] * 5)
    geo = _geo(8, [("quarter", 0, False)] * 4)
    merged, info = merge_reads(
        [read], _skeleton(), {8: geo},
        tab=_machine_tab(8, 3), tasks=[_machine_task(8)], tuning=[28, 33, 38, 43],
    )
    assert info["adopted"] == []
    assert info["skipped"][0] == {"measure": 8, "reason": "note_count_mismatch"}
    assert merged[0].beats == read.beats


def test_geometry_by_measure_reads_only_systems_with_wanted_measures(monkeypatch) -> None:
    """只对含目标小节的系统跑几何读数；多页都处理；并行路径结果与系统顺序无关。"""
    from types import SimpleNamespace

    from PIL import Image

    from aiaomr.kernel.contracts import MeasureBox
    from aiaomr.score.staff.rhythm_types import MeasureRhythm, RhythmBeat

    def _system(system_id: int, indices: list[int]) -> SimpleNamespace:
        return SimpleNamespace(
            id=system_id,
            page=0,
            staffLines=[30.0, 66.0, 102.0, 136.0, 172.0],
            tabY0=0.0,
            tabY1=0.0,
            tabLines=[],
            headerX0=0.0,
            headerX1=0.0,
            measures=[MeasureBox(index=i, printed=None, x0=0.0, x1=100.0, width=100.0)
                      for i in indices],
        )

    pageset = SimpleNamespace(pages=[
        SimpleNamespace(deg=36.0, systems=[_system(1, [1, 2]), _system(2, [3, 4])]),
        SimpleNamespace(deg=36.0, systems=[_system(3, [5, 6])]),
    ])
    images = [Image.new("L", (10, 10)), Image.new("L", (10, 10))]
    read_systems: list[int] = []

    def fake_read(arr, system, time_signatures):
        read_systems.append(system.id)
        return [
            MeasureRhythm(
                measure=box.index,
                beats=(RhythmBeat(x=0.0, duration="quarter", dots=0, rest=False,
                                 evidence=("fake",)),),
                status="ok", abstain=None, sumMatches=True, sumReason="complete",
            )
            for box in system.measures
        ]

    monkeypatch.setattr(second_opinion, "read_system_rhythm", fake_read)
    found = geometry_by_measure(pageset, images, [], {2, 6})

    assert sorted(read_systems) == [1, 3]  # 不含目标小节的系统 2 不读
    assert sorted(found) == [2, 6]
    assert found[2].measure == 2 and found[6].measure == 6


def test_geometry_cache_roundtrip() -> None:
    """几何读数缓存：序列化再还原要逐拍一致；版本/读数带不符时整份作废。"""
    geo = {2: _geo(2, [("quarter", 0, False), ("quarter", 0, True)])}
    raw = to_cache(geo)
    back = from_cache(raw)
    assert back == geo
    assert from_cache({"version": 5, "bandDeg": 8.0, "measures": {}}) == {}
    assert from_cache({"version": 6, "bandDeg": 1.0, "measures": {}}) == {}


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


def _three_system_pageset():
    """3 个系统（3 条谱带 > 串行阈值）的合成 pageset，用来走进程池分支。"""
    from types import SimpleNamespace

    from PIL import Image

    from aiaomr.kernel.contracts import MeasureBox

    def _system(system_id: int, indices: list[int]) -> SimpleNamespace:
        return SimpleNamespace(
            id=system_id,
            page=0,
            staffLines=[30.0, 66.0, 102.0, 136.0, 172.0],
            tabY0=0.0,
            tabY1=0.0,
            tabLines=[],
            headerX0=0.0,
            headerX1=0.0,
            measures=[MeasureBox(index=i, printed=None, x0=0.0, x1=100.0, width=100.0)
                      for i in indices],
        )

    pageset = SimpleNamespace(pages=[
        SimpleNamespace(deg=36.0, systems=[
            _system(1, [1, 2]), _system(2, [3, 4]), _system(3, [5, 6])]),
    ])
    images = [Image.new("L", (10, 10))]
    return pageset, images, [1, 2, 3, 4, 5, 6]


def _fake_rhythm_read(record: list[int]):
    def fake_read(arr, system, time_signatures):
        record.append(system.id)
        return [
            MeasureRhythm(
                measure=box.index,
                beats=(RhythmBeat(x=0.0, duration="quarter", dots=0, rest=False,
                                  evidence=("fake",)),),
                status="ok", abstain=None, sumMatches=True, sumReason="complete",
            )
            for box in system.measures
        ]

    return fake_read


@pytest.mark.parametrize("error", [PermissionError, OSError])
def test_geometry_by_measure_falls_back_to_serial_when_pool_unavailable(
    monkeypatch, error
) -> None:
    """受限环境（容器/CI/沙箱）进程池起不来时必须降级串行，不能 traceback。"""
    pageset, images, wanted = _three_system_pageset()
    record: list[int] = []
    monkeypatch.setattr(second_opinion, "read_system_rhythm", _fake_rhythm_read(record))

    class BrokenPool:
        def __init__(self, *args, **kwargs):
            raise error("named pipe / spawn denied")

    monkeypatch.setattr(second_opinion, "ProcessPoolExecutor", BrokenPool)
    found = second_opinion.geometry_by_measure(pageset, images, [], set(wanted))

    assert sorted(record) == [1, 2, 3]
    assert sorted(found) == wanted
    assert all(found[index].status == "ok" for index in wanted)


def test_geometry_by_measure_pool_path_matches_serial_results(monkeypatch) -> None:
    """进程池分支（mock 成进程内执行）与串行结果逐字段一致，且 worker 初始化钉住
    OpenCV 内部线程数为 1（防止 20 worker × N 线程过度订阅）。"""
    pageset, images, wanted = _three_system_pageset()
    record: list[int] = []
    monkeypatch.setattr(second_opinion, "read_system_rhythm", _fake_rhythm_read(record))

    pools: list = []

    class InlinePool:
        def __init__(self, max_workers=None, mp_context=None, initializer=None):
            self.initializer = initializer
            self.max_workers = max_workers
            self.shutdown_calls = 0
            pools.append(self)

        def __enter__(self):
            return self

        def __exit__(self, *exc_info):
            return False

        def map(self, func, iterable, chunksize=1):
            return [func(item) for item in iterable]

        def shutdown(self, wait=True, cancel_futures=False):
            self.shutdown_calls += 1

    monkeypatch.setattr(second_opinion, "ProcessPoolExecutor", InlinePool)
    parallel = second_opinion.geometry_by_measure(pageset, images, [], set(wanted))

    monkeypatch.setattr(second_opinion, "_SECOND_OPINION_SERIAL_TASKS", 100)
    record.clear()
    serial = second_opinion.geometry_by_measure(pageset, images, [], set(wanted))

    assert len(pools) == 1
    assert pools[0].initializer is second_opinion._init_worker
    assert pools[0].shutdown_calls == 1
    assert parallel == serial
    assert sorted(record) == [1, 2, 3]


def test_init_worker_pins_opencv_threads() -> None:
    """worker 初始化把 OpenCV 内部线程收到 1（外层已按谱带分进程）。"""
    import cv2

    previous = cv2.getNumThreads()
    try:
        second_opinion._init_worker()
        assert cv2.getNumThreads() == 1
    finally:
        cv2.setNumThreads(previous)


def _threaded_pool(stamps: list[str], release: threading.Event):
    """模拟进程池：`map` 立刻返回迭代器，后台线程等 `release` 设位后才真正产结果。"""

    class ThreadedPool:
        instances: list = []

        def __init__(self, max_workers=None, mp_context=None, initializer=None):
            self.max_workers = max_workers
            self.initializer = initializer
            self.shutdown_calls = 0
            ThreadedPool.instances.append(self)

        def map(self, func, iterable, chunksize=1):
            items = list(iterable)
            self._results: list = []
            self._thread = threading.Thread(target=self._run, args=(func, items))
            self._thread.start()
            return self._iter()

        def _run(self, func, items):
            release.wait(timeout=5.0)
            stamps.append("pool_results")
            self._results = [func(item) for item in items]
            stamps.append("pool_done")

        def _iter(self):
            self._thread.join()
            yield from self._results

        def shutdown(self, wait=True, cancel_futures=False):
            self.shutdown_calls += 1

    return ThreadedPool


def test_submit_geometry_defers_pool_wait_until_collect(monkeypatch) -> None:
    """`submit_geometry` 只提交、不等 worker；`collect_geometry` 才等结果（父进程可先做 plan/TAB）。

    worker 数按 3/4 逻辑核（20 核 → 14，实测比 20 个 worker 快 1.5–2 s），worker 初始化仍钉
    OpenCV 线程数。
    """
    import os

    pageset, images, wanted = _three_system_pageset()
    stamps: list[str] = []
    release = threading.Event()
    monkeypatch.setattr(second_opinion, "read_system_rhythm", _fake_rhythm_read([]))
    pool = _threaded_pool(stamps, release)
    monkeypatch.setattr(second_opinion, "ProcessPoolExecutor", pool)

    job = second_opinion.submit_geometry(pageset, images, [], set(wanted))
    assert "pool_results" not in stamps  # 提交没有等 worker
    assert pool.instances[0].max_workers == min(
        3, max(2, (os.cpu_count() or 1) * 3 // 4))
    assert pool.instances[0].initializer is second_opinion._init_worker

    release.set()  # 放行 worker：collect 才开始等结果
    found = second_opinion.collect_geometry(job)
    assert sorted(found) == wanted
    assert stamps.count("pool_results") == 1
    assert pool.instances[0].shutdown_calls == 1


def test_collect_geometry_propagates_worker_error(monkeypatch) -> None:
    """worker 业务异常不在提交时抛，收集时照原样抛出（不静默吞）。"""
    pageset, images, wanted = _three_system_pageset()
    monkeypatch.setattr(second_opinion, "read_system_rhythm", _fake_rhythm_read([]))

    class ErroringPool:
        def __init__(self, **_kwargs) -> None:
            pass

        def map(self, func, iterable, chunksize=1):
            def results():
                raise ValueError("worker boom")
                yield  # pragma: no cover

            return results()

        def shutdown(self, wait=True, cancel_futures=False) -> None:
            pass

    monkeypatch.setattr(second_opinion, "ProcessPoolExecutor", ErroringPool)
    job = second_opinion.submit_geometry(pageset, images, [], set(wanted))
    with pytest.raises(ValueError, match="worker boom"):
        second_opinion.collect_geometry(job)
