"""几何 CV 进程池：池生命周期（提前 spawn/预热/复用）与 Job/Producer 实现。

T21 审计：池路径里「启动+首波」≈4.6–5.0 s（15 个 spawn worker 各自 import）。本模块：
1) locate 阶段 `prewarm()` 提前建池并提交预热任务，`wait_ready()` 在 locate 结束前 join，
   把 worker 启动/import 的 CPU 记在 locate 阶段内，不污染 route/skeleton 的阶段计时；
2) `submit_geometry/collect_geometry/abort_geometry` 的通用实现（Job/Producer）。裁片带准备、
   worker 入口、串行读函数由 `rhythm_second_opinion` 以可调用参数注入，保持它作为 facade
   与现有测试的 monkeypatch 缝。
失败一律静默（prewarm False / claim None / wait 超时），调用方照旧自建池或串行。
"""

from __future__ import annotations

import atexit
import multiprocessing
import os
from concurrent.futures import ProcessPoolExecutor
from dataclasses import dataclass

_pool: ProcessPoolExecutor | None = None
_workers: int = 0
_warmups: list = []
_prewarm_failed = False


def worker_count(tasks: int, workers: int | None = None) -> int:
    """worker 数：3/4 逻辑核（20 核→15），不超过任务数；显式 `workers` 只给测试/测量。"""
    if workers is not None:
        return max(1, min(tasks, workers))
    return min(tasks, max(2, (os.cpu_count() or 1) * 3 // 4))


def _init_worker() -> None:
    """worker 启动：OpenCV 线程收到 1，并预导入读逻辑（把 import 成本留在预热阶段）。"""
    import cv2

    cv2.setNumThreads(1)
    import aiaomr.score.rhythm_second_opinion  # noqa: F401 - 预热 import


def _warm_worker() -> None:
    """预热任务：无业务；只为逼出 worker 进程启动 + `_init_worker` 里的 import。"""
    return None


def prewarm(workers: int | None = None) -> bool:
    """提前建池并按 worker 数提交预热任务；已建池直接复用。失败返回 False（不抛）。"""
    global _pool, _workers, _warmups, _prewarm_failed
    if _pool is not None:
        return True
    if _prewarm_failed:
        return False
    count = worker_count(10 ** 6, workers)
    pool = None
    try:
        pool = ProcessPoolExecutor(
            max_workers=count,
            mp_context=multiprocessing.get_context("spawn"),
            initializer=_init_worker,
        )
        warmups = [pool.submit(_warm_worker) for _ in range(count)]
    except (OSError, PermissionError, RuntimeError):
        # 受限环境/平台不支持：静默回落，read 阶段自建池或串行。
        if pool is not None:
            pool.shutdown(wait=False, cancel_futures=True)
        _prewarm_failed = True
        return False
    _pool, _workers, _warmups = pool, count, warmups
    return True


def wait_ready(timeout: float = 60.0) -> bool:
    """join 预热任务（默认在 locate 阶段结束前调用）；超时/失败返回 False，不抛。"""
    global _warmups
    pending, _warmups = _warmups, []
    if not pending:
        return True
    slice_timeout = timeout / max(1, len(pending))
    for future in pending:
        try:
            future.result(timeout=slice_timeout)
        except Exception:  # noqa: BLE001 - 预热失败不影响主链路（read 会再等任务本身）
            return False
    return True


def claim_pool() -> ProcessPoolExecutor | None:
    """领取已预热的池；没有（未预热/预热失败）返回 None。"""
    return _pool


@dataclass
class GeometryJob:
    """`submit_geometry()` 的句柄：提交不阻塞，`collect_geometry()` 才等 worker 结果。"""

    wanted: set[int]
    bands: list
    time_signatures: list
    read_task: object = None
    serial: bool = False
    pool: ProcessPoolExecutor | None = None
    results: object = None
    owns_pool: bool = True  # 自建池 collect 后关闭；预热共享池交给本模块生命周期管


def submit_geometry(
    measures,
    bands: list,
    time_signatures,
    payloads_of,
    read_task,
    *,
    executor_factory=ProcessPoolExecutor,
    initializer=None,
    serial_tasks: int = 2,
) -> GeometryJob:
    """通用提交逻辑：bands 由调用方准备，`payloads_of(bands, signatures)` 产 payload。"""
    wanted = set(measures)
    job = GeometryJob(wanted, list(bands), time_signatures, read_task=read_task)
    if not job.bands or len(job.bands) <= serial_tasks:
        job.serial = True
        return job
    signatures = [signature.model_dump() for signature in time_signatures]
    payloads = payloads_of(job.bands, signatures)
    executor = claim_pool()
    owned = executor is None
    pool = None
    try:
        if executor is None:
            pool = executor_factory(
                max_workers=worker_count(len(payloads)),
                mp_context=multiprocessing.get_context("spawn"),
                initializer=initializer,
            )
            executor = pool
        job.pool = executor
        job.owns_pool = owned
        job.results = executor.map(read_task, payloads)
    except (OSError, PermissionError):
        # 受限环境起不了进程池/通道：降级串行；worker 业务异常仍在 collect 时抛。
        if pool is not None:
            pool.shutdown(wait=False, cancel_futures=True)
        job.pool = None
        job.owns_pool = False
        job.serial = True
    return job


def collect_geometry(job: GeometryJob, serial_read) -> dict:
    """等结果并汇总（只保留 wanted 小节）；共享预热池不在 collect 里关闭。"""
    if not job.bands:
        return {}
    if job.serial:
        jobs = [serial_read(band, system) for band, system in job.bands]
    else:
        try:
            jobs = list(job.results)
        except (OSError, PermissionError):
            jobs = None
        finally:
            if job.owns_pool and job.pool is not None:
                job.pool.shutdown(wait=True)
            job.pool = None
        if jobs is None:
            jobs = [serial_read(band, system) for band, system in job.bands]
    return {measure.measure: measure for system_jobs in jobs
            for measure in system_jobs if measure.measure in job.wanted}


def abort_geometry(job: GeometryJob) -> None:
    """放弃未收集的几何任务（异常路径）：不等 worker；共享预热池只丢句柄、不关。"""
    if job.pool is not None and job.owns_pool:
        job.pool.shutdown(wait=False, cancel_futures=True)
    job.pool = None


def reset() -> None:
    """关闭并清空单例；生产只在 atexit 调用，测试里用于隔离。"""
    global _pool, _workers, _warmups, _prewarm_failed
    pool, _pool = _pool, None
    _workers, _warmups, _prewarm_failed = 0, [], False
    if pool is not None:
        try:
            pool.shutdown(wait=False, cancel_futures=True)
        except Exception:  # noqa: BLE001 - 退出路径不因关闭失败而崩
            pass


atexit.register(reset)
