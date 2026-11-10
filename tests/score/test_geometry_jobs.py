"""T22b（10s L1）：几何进程池提前预热 + read 复用同一池（TDD）。"""

from __future__ import annotations

from types import SimpleNamespace

import pytest
from PIL import Image

from aiaomr.kernel.contracts import MeasureBox
from aiaomr.score import geometry_jobs


@pytest.fixture(autouse=True)
def _clean_pool():
    geometry_jobs.reset()
    yield
    geometry_jobs.reset()


def _fake_executor(instances: list, fail: bool = False):
    class FakeExecutor:
        def __init__(self, max_workers=None, mp_context=None, initializer=None):
            if fail:
                raise OSError("spawn denied")
            self.max_workers = max_workers
            self.initializer = initializer
            self.submits = []
            self.submit_calls = []
            self.map_calls = []
            self.shutdown_calls = 0
            instances.append(self)

        def submit(self, fn, *args, **kwargs):
            self.submits.append(fn)

            class FakeFuture:
                def __init__(self, value):
                    self._value = value

                def result(self, timeout=None):
                    return self._value

                def add_done_callback(self, callback):
                    callback(self)

            self.submit_calls.append(fn)
            return FakeFuture(fn(*args, **kwargs))

        def map(self, fn, items, chunksize=1):
            self.map_calls.append(list(items))
            return [fn(item) for item in items]

        def shutdown(self, wait=True, cancel_futures=False):
            self.shutdown_calls += 1

    return FakeExecutor


def test_prewarm_creates_pool_and_warmup_tasks(monkeypatch) -> None:
    """`prewarm` 提前建池，并按 worker 数提交预热任务（把 import 成本从 read 挪走）。"""
    instances: list = []
    monkeypatch.setattr(geometry_jobs, "ProcessPoolExecutor", _fake_executor(instances))

    assert geometry_jobs.prewarm(workers=4) is True
    assert len(instances) == 1
    assert instances[0].max_workers == 4
    assert len(instances[0].submits) == 4
    assert geometry_jobs.claim_pool() is instances[0]
    # 再次 prewarm 复用同一池，不重复创建。
    assert geometry_jobs.prewarm(workers=4) is True
    assert len(instances) == 1
    # wait_ready 在 locate 结束前 join 预热任务；重复调用是 no-op。
    assert geometry_jobs.wait_ready() is True
    assert geometry_jobs.wait_ready() is True
    assert instances[0].shutdown_calls == 0


def test_prewarm_failure_is_silent(monkeypatch) -> None:
    """起不了进程池（OSError）时 prewarm 返回 False、不抛；read 走自建池/串行回落。"""
    monkeypatch.setattr(geometry_jobs, "ProcessPoolExecutor", _fake_executor([], fail=True))
    assert geometry_jobs.prewarm(workers=4) is False
    assert geometry_jobs.wait_ready() is True
    assert geometry_jobs.claim_pool() is None


def _assert_timing_chain(job) -> dict[str, int]:
    """C5 时间线四个点都在，且 提交首 ≤ 池首完成 ≤ 提交末 ≤ 池末完成。"""
    timings = job.timings_ms(job.submit_first or 0.0)
    assert {"submitFirst", "submitLast", "poolFirstDone", "poolAllDone"} <= set(timings)
    assert timings["submitFirst"] == 0
    assert (
        timings["submitFirst"] <= timings["poolFirstDone"]
        <= timings["submitLast"] <= timings["poolAllDone"]
    )
    return timings


def _three_system_pageset():
    def system(system_id: int, indices: list[int]) -> SimpleNamespace:
        return SimpleNamespace(
            id=system_id, page=0,
            staffLines=[30.0, 66.0, 102.0, 136.0, 172.0],
            tabY0=0.0, tabY1=0.0, tabLines=[], headerX0=0.0, headerX1=0.0,
            measures=[MeasureBox(index=index, printed=None, x0=0.0, x1=100.0, width=100.0)
                      for index in indices],
        )

    pageset = SimpleNamespace(pages=[
        SimpleNamespace(deg=36.0, systems=[
            system(1, [1, 2]), system(2, [3, 4]), system(3, [5, 6])]),
    ])
    images = [Image.new("L", (10, 10))]
    return pageset, images, [1, 2, 3, 4, 5, 6]


def test_read_reuses_prewarmed_pool_streaming(monkeypatch) -> None:
    """read 复用预热池并按 C4 流式提交（submit 而非 map）；collect 不关共享池。"""
    from aiaomr.score import rhythm_second_opinion as rso

    instances: list = []
    monkeypatch.setattr(geometry_jobs, "ProcessPoolExecutor", _fake_executor(instances))
    assert geometry_jobs.prewarm(workers=4)
    monkeypatch.setattr(rso, "_read_task", lambda payload: [])
    monkeypatch.setattr(rso, "read_system_rhythm",
                        lambda band, system, signatures: [])

    pageset, images, wanted = _three_system_pageset()
    job = rso.submit_geometry(pageset, images, [], set(wanted))
    assert job.serial is False
    assert job.owns_pool is False
    assert len(job.futures) == 3  # 3 个系统带 → 3 次流式提交
    assert instances[0].map_calls == []  # 共享池不走 map（流式 submit）
    _assert_timing_chain(job)
    found = rso.collect_geometry(job)
    assert found == {}
    assert instances[0].shutdown_calls == 0  # 共享池不在 collect 里关闭


def test_streaming_submit_interleaves_band_production(monkeypatch) -> None:
    """流式提交：首个 band submit 发生在全部 band 产出之前（C4 不"先全算后提交"）。"""
    order: list[tuple[str, int]] = []

    class FakeFuture:
        def result(self, timeout=None):
            return []

        def add_done_callback(self, callback):
            callback(self)

    class Pool:
        def submit(self, fn, payload):
            order.append(("submit", payload))
            fn(payload)
            return FakeFuture()

    monkeypatch.setattr(geometry_jobs, "claim_pool", lambda: Pool())

    def bands():
        for index in range(3):
            order.append(("band", index))
            yield index

    job = geometry_jobs.submit_geometry(
        {1}, bands, 3, [], lambda band, signatures: band, lambda payload: [])
    assert job.serial is False
    assert [item for item in order if item[0] == "submit"] == [
        ("submit", 0), ("submit", 1), ("submit", 2)]
    assert order.index(("submit", 0)) < order.index(("band", 2))  # 首提交早于末 band
    _assert_timing_chain(job)


def test_owned_pool_still_shutdown(monkeypatch) -> None:
    """没有预热池时仍自建池，并在 collect 后关闭（原 T9 语义不变）。"""
    from aiaomr.score import rhythm_second_opinion as rso

    instances: list = []
    monkeypatch.setattr(rso, "ProcessPoolExecutor", _fake_executor(instances))
    monkeypatch.setattr(rso, "_read_task", lambda payload: [])
    monkeypatch.setattr(rso, "read_system_rhythm",
                        lambda band, system, signatures: [])

    pageset, images, wanted = _three_system_pageset()
    job = rso.submit_geometry(pageset, images, [], set(wanted))
    assert job.owns_pool is True
    rso.collect_geometry(job)
    assert instances[0].shutdown_calls == 1


def test_prewarm_gate_skips_early_stops_and_resume(monkeypatch) -> None:
    """locate 阶段的预热门控：只有多页 class-3 冷跑才预热/join。"""
    from aiaomr.cli import stage_locate

    calls: list[str] = []
    monkeypatch.setattr(geometry_jobs, "prewarm", lambda workers=None: calls.append("prewarm") or True)
    monkeypatch.setattr(geometry_jobs, "wait_ready", lambda timeout=60.0: calls.append("wait") or True)

    def ctx(until: str, resume: bool, class_: int = 3, pages: int = 2):
        return SimpleNamespace(
            args=SimpleNamespace(until=until, resume=resume, input_class=class_),
            pages=[f"p{index}.png" for index in range(pages)])

    stage_locate._prewarm_geometry_pool(ctx("read", False))
    stage_locate._wait_geometry_pool(ctx("read", False))
    assert calls == ["prewarm", "wait"]
    for until in ("input", "preprocess", "locate", "skeleton"):
        stage_locate._prewarm_geometry_pool(ctx(until, False))
        stage_locate._wait_geometry_pool(ctx(until, False))
    stage_locate._prewarm_geometry_pool(ctx("read", True))       # warm 不预热
    stage_locate._prewarm_geometry_pool(ctx("read", False, class_=1))  # 非 class-3 不预热
    stage_locate._prewarm_geometry_pool(ctx("read", False, pages=1))   # 单页不预热
    assert calls == ["prewarm", "wait"]
