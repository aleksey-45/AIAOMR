"""read 阶段：几何读谱为主链，模型只复核可疑小节（R-22 / AD-10）。

流程：裁切规划 → 几何证据（逐拍节奏 + TAB 机器读数）→ 几何逐小节读数；判不准的
小节才调模型复核。模型不再逐小节读全谱，读小节的成本只剩可疑小节。
"""

from __future__ import annotations

import numpy as np
from PIL import Image

from ..kernel.contracts import MeasureRead, MeasureResult
from ..kernel.errors import ErrorCode
from ..measure.crop_plan import plan
from ..measure.read import read_systems
from ..score.geometry_measures import (
    GeometryReads, build_reads, dedupe_beat_notes, merge_suspicious, quarantine_unreadable,
    slides_of_measure, unstable_measures)
from ..score.rhythm_second_opinion import geometry_by_measure
from .geometry_cache import load_geometry_cache, save_geometry_cache
from .budget import budget_measure_count
from .bridges import attach_digit_geometry, collect_tab_facts
from .context import RunContext
from .control import Blocked, block, make_provider


def _plan_tasks(ctx: RunContext) -> list:
    """按页规划裁片任务；多小节休止的显示小节不进任务。"""
    tasks: list = []
    skip_measures = {section.measure for section in ctx.skeleton.multiRest}
    for index, (page, image) in enumerate(zip(ctx.pageset.pages, ctx.images)):
        tasks.extend(
            plan(
                image,
                page.systems,
                ctx.out_dir / f"page{index + 1:02d}",
                ctx.cfg,
                page_index=index,
                skip_measures=skip_measures,
            )
        )
    return tasks


def _fill_hints(ctx: RunContext, tasks: list) -> None:
    """把骨架里读到的拍号/调弦/调号塞进每个任务的提示（可疑小节复核用）。"""
    from ..score.verify.invariants import effective_ts

    for task in tasks:
        signature = effective_ts(ctx.skeleton.timeSignatures, task.measures[0].index)
        if signature is not None:
            task.hints["timeSignature"] = f"{signature.beats}/{signature.beatType}"
        key = None
        for event in ctx.skeleton.keySignatures:
            if event.measure <= task.measures[0].index:
                key = event.key
        if key:
            task.hints["keySignature"] = key
        task.hints["tuning"] = list(ctx.skeleton.tuning)
        task.hints["stringCount"] = len(ctx.skeleton.tuning)


def _split_cached(ctx: RunContext, tasks: list) -> tuple[int, list]:
    """`--resume` 时复用已付过钱的复核结果，返回 (缓存条数, 待读任务)。"""
    cached = 0
    pending: list = []
    for task in tasks:
        cache_path = ctx.out_dir / "measures" / f"{task.callId}.json"
        if ctx.args.resume and cache_path.exists() and "read" not in ctx.args.force:
            ctx.results.append(
                MeasureResult.model_validate_json(cache_path.read_text(encoding="utf-8"))
            )
            cached += 1
        else:
            pending.append(task)
    return cached, pending


def _read_pending(ctx: RunContext, provider, pending: list) -> None:
    """读待读任务：写每条结果、逐次过预算闸（单次 + 累计）。"""
    for task, result in zip(
        pending, read_systems(pending, provider, ctx.cfg, emit=ctx.reporter.emit)
    ):
        (ctx.out_dir / "measures").mkdir(parents=True, exist_ok=True)
        (ctx.out_dir / "measures" / f"{task.callId}.json").write_text(
            result.model_dump_json(indent=1), encoding="utf-8"
        )
        if hasattr(provider, "cost_cny") and result.usage:
            code = ctx.guard.charge(
                ctx.reporter, ctx.out_dir, provider, result.usage, label="单次调用"
            )
            if code is not None:
                raise Blocked(code)
        ctx.results.append(result)


GEOMETRY_CACHE = "rhythm-geometry.json"
#: 几何可疑比例超过该值时整首退回模型逐小节读（坏输入/非 class-3 的保底）。
MODEL_FALLBACK_RATIO = 0.50

READ_MODE_GEOMETRY = "geometry"
READ_MODE_HYBRID = "hybrid"
READ_MODE_MODEL = "model"


def choose_read_mode(input_class: int, suspicious: int, total: int) -> str:
    """按输入类别与几何可疑比例选读数模式：几何 / 混合 / 整首模型。"""
    if input_class != 3 or total <= 0:
        return READ_MODE_MODEL
    if suspicious / total > MODEL_FALLBACK_RATIO:
        return READ_MODE_MODEL
    if suspicious == 0:
        return READ_MODE_GEOMETRY
    return READ_MODE_HYBRID


def _geometry_rhythms(ctx: RunContext, tasks: list) -> dict:
    """几何节奏读数：缓存命中不算 CV，缺的小节按系统并行补算。"""
    measures = sorted({int(box.index) for task in tasks for box in task.measures})
    path = ctx.out_dir / GEOMETRY_CACHE
    cached = load_geometry_cache(path, ctx.sha, ctx.skeleton.timeSignatures, ctx.pageset)
    missing = [measure for measure in measures if measure not in cached]
    computed = dict(cached)
    if missing:
        computed.update(geometry_by_measure(
            ctx.pageset, ctx.images, ctx.skeleton.timeSignatures, missing))
        save_geometry_cache(path, ctx.sha, ctx.skeleton.timeSignatures, ctx.pageset, computed)
    return {measure: computed[measure] for measure in measures if measure in computed}


def _geometry_slides(ctx: RunContext, tasks: list) -> dict:
    """逐裁片检测 TAB 滑弦斜线（R-11），按小节汇总。"""
    systems = {
        (page_number, system.id): system
        for page_number, page in enumerate(ctx.pageset.pages, start=1)
        for system in page.systems
    }
    slides: dict = {}
    for task in tasks:
        page_number = int(task.hints.get("page", 1))
        system = systems.get((page_number, int(task.hints.get("system", task.system))))
        if system is None:
            continue
        image = np.asarray(Image.open(task.crop.path).convert("L"), dtype=np.float32)
        for measure, items in slides_of_measure(image, task, system).items():
            slides.setdefault(measure, []).extend(items)
    return slides


def _with_multi_rest(ctx: RunContext, reads: list[MeasureRead]) -> list[MeasureRead]:
    """多小节休止的显示小节没进任务，补成"休止 + 条数"的读数。"""
    filled = list(reads)
    known = {read.index for read in filled}
    for section in ctx.skeleton.multiRest:
        if section.measure not in known:
            filled.append(MeasureRead(index=section.measure, beats=[], unreadable=False,
                                      multiRest=section.count))
    filled.sort(key=lambda read: read.index)
    return filled


def _check_suspicious(ctx: RunContext, tasks: list, geometry: GeometryReads, provider) -> tuple[int, int, int]:
    """只对可疑小节调模型复核；返回 (模型调用数, 缓存数, 失败数)，失败不阻断。"""
    suspicious_tasks = [
        task for task in tasks
        if any(int(box.index) in geometry.suspicious for box in task.measures)
    ]
    if not suspicious_tasks:
        ctx.reads = _with_multi_rest(ctx, list(geometry.reads))
        return 0, 0, 0
    ctx.total_measures = budget_measure_count(tasks, ctx.skeleton)
    ctx.guard.total_measures = ctx.total_measures
    attach_digit_geometry(suspicious_tasks, ctx.pageset, ctx.images)
    cached, pending = _split_cached(ctx, suspicious_tasks)
    _read_pending(ctx, provider, pending)
    checks = {read.index: read for result in ctx.results for read in result.reads}
    failed = [result for result in ctx.results if result.errorCode is not None]
    if failed:
        ctx.reporter.emit("read", "read.check.failed", failed=len(failed),
                          measures=[read.index for result in failed for read in result.reads])
    ctx.provider = provider
    merged = merge_suspicious(geometry, checks)
    missing = {index for index in geometry.suspicious if index not in checks}
    merged, dropped = dedupe_beat_notes(merged)
    if dropped:
        ctx.reporter.emit("read", "read.duplicates", dropped=dropped)
    ctx.reads = _with_multi_rest(ctx, quarantine_unreadable(merged, missing))
    return len(pending), cached, len(failed)


def _read_all_with_model(ctx: RunContext, tasks: list, provider) -> tuple[int, int]:
    """整首退回模型逐小节读（坏输入保底）：读全任务，结果覆盖几何读数。"""
    ctx.total_measures = budget_measure_count(tasks, ctx.skeleton)
    ctx.guard.total_measures = ctx.total_measures
    attach_digit_geometry(tasks, ctx.pageset, ctx.images)
    cached, pending = _split_cached(ctx, tasks)
    _read_pending(ctx, provider, pending)
    checks = {read.index: read for result in ctx.results for read in result.reads}
    missing = [read for read in ctx.geometry_read.reads if read.index not in checks]
    if pending and all(result.errorCode is not None for result in ctx.results):
        code = ctx.results[0].errorCode or ErrorCode.E_VLM_SCHEMA
        raise Blocked(block(ctx.reporter, ctx.out_dir, "read", code, "模型读数全部失败"))
    merged = [checks.get(read.index, read) for read in ctx.geometry_read.reads]
    failed = {read.index for read in missing}
    merged, dropped = dedupe_beat_notes(merged)
    if dropped:
        ctx.reporter.emit("read", "read.duplicates", dropped=dropped)
    ctx.reads = _with_multi_rest(ctx, quarantine_unreadable(merged, failed))
    return len(pending), cached


def stage_read(ctx: RunContext) -> None:
    start = ctx.stage_begin("read")
    tasks = _plan_tasks(ctx)
    if not tasks:
        raise Blocked(
            block(ctx.reporter, ctx.out_dir, "read", ErrorCode.E_NO_SYSTEM, "裁切规划没有产出任务")
        )
    _fill_hints(ctx, tasks)
    ctx.tasks = tasks
    tab = collect_tab_facts(tasks, ctx.pageset, None)
    rhythms = _geometry_rhythms(ctx, tasks)
    slides = _geometry_slides(ctx, tasks)
    geometry = build_reads(
        rhythms,
        tab.blocks_by_measure if tab is not None else {},
        tab.machine_labels_by_measure if tab is not None else {},
        tasks,
        ctx.skeleton.tuning,
        slides,
    )
    # 自举第二遍：用第一遍几何读数当弱种子重新分类字形（机器读为准），并把
    # 两遍不一致的小节记 warning（不覆盖读数、留给复核/报告）。
    if tab is not None:
        seeded = collect_tab_facts(tasks, ctx.pageset, list(geometry.reads))
        if seeded is not None:
            geometry = build_reads(
                rhythms,
                seeded.blocks_by_measure,
                seeded.machine_labels_by_measure,
                tasks,
                ctx.skeleton.tuning,
                slides,
            )
            geometry.warnings = unstable_measures(
                tab.machine_labels_by_measure, seeded.machine_labels_by_measure)
    ctx.geometry_read = geometry
    provider = make_provider(ctx.args, ctx.out_dir)
    ctx.provider = provider
    mode = choose_read_mode(ctx.args.input_class, len(geometry.suspicious),
                            len(geometry.reads))
    ctx.read_mode = mode
    if mode == READ_MODE_MODEL:
        calls, cached = _read_all_with_model(ctx, tasks, provider)
    else:
        calls, cached, _failed = _check_suspicious(ctx, tasks, geometry, provider)
    ctx.reporter.emit(
        "read", "read.done", calls=calls, cached=cached, mode=mode,
        systems=len(ctx.pageset.pages), geometryMeasures=len(geometry.reads),
        suspicious=len(geometry.suspicious),
    )
    ctx.stage_end("read", start, calls=calls, cached=cached, mode=mode,
                  suspicious=len(geometry.suspicious))
    if ctx.args.until == "read":
        ctx.stopped = True


def collect_reads(ctx: RunContext) -> None:
    """读数已在 `stage_read` 里汇总好（几何主链）；旧调用点保留为空操作防重复覆盖。"""
    if ctx.reads or ctx.skeleton is None:
        return
    reads = [read for result in ctx.results for read in result.reads]
    ctx.reads = _with_multi_rest(ctx, reads)
