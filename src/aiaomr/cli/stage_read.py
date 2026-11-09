"""read 阶段：几何读谱为主链，模型只复核可疑小节（R-22 / AD-10）；class-5 走几何完整优先合并。"""

from __future__ import annotations

import time

from ..kernel.contracts import MeasureRead, MeasureResult
from ..kernel.errors import ErrorCode
from ..measure.crop_plan import plan, plan_in_memory
from ..measure.read import read_systems
from ..score.geometry_measures import (
    GeometryReads, build_reads, merge_suspicious, unstable_measures)
from ..score.locate.class5 import fix_task_deg
from ..score.read_merge import merge_class5_stage
from ..score.rhythm_second_opinion import (
    abort_geometry, collect_geometry, refine_rhythms_with_tab_onsets, submit_geometry)
from ..score.route import (
    MODE_GEOMETRY,
    MODE_HYBRID,
    MODE_MODEL,
    MODEL_FALLBACK_RATIO,
    PageProfile,
    choose_route,
)
from .geometry_cache import (
    TAB_GEOMETRY,
    load_geometry_cache,
    load_tab_geometry,
    save_geometry_cache,
    save_tab_geometry,
)
from .budget import budget_measure_count
from .bridges import (
    attach_digit_geometry, collect_tab_facts, detect_slides as _geometry_slides,
    fill_read_hints as _fill_hints, load_crop_images, materialize_crops)
from .context import RunContext
from .control import Blocked, block, make_provider

#: 只有 class-3（电脑导出图）用内存裁片；class≠3 的模型模式保持旧写盘路径不变。
_MEMORY_CROP_CLASS = 3


def _tab_cache_hit(ctx: RunContext) -> bool:
    """TAB 证据缓存是否命中：命中时裁片只用于产任务元数据，不渲染像素。"""
    if "read" in ctx.args.force:
        return False
    return load_tab_geometry(
        ctx.out_dir / TAB_GEOMETRY, ctx.sha, ctx.pageset) is not None


def _plan_tasks(ctx: RunContext, render: bool = True) -> tuple[list, dict, dict]:
    """按页规划裁片任务（class-3 内存、其余写盘）；返回 `(tasks, 灰度数组, 新渲染 RGB)`。"""
    tasks: list = []
    images: dict = {}
    rendered: dict = {}
    skip_measures = {section.measure for section in ctx.skeleton.multiRest}
    memory = ctx.args.input_class == _MEMORY_CROP_CLASS
    for index, (page, image) in enumerate(zip(ctx.pageset.pages, ctx.images)):
        page_dir = ctx.out_dir / f"page{index + 1:02d}"
        if not memory:
            tasks.extend(
                plan(
                    image,
                    page.systems,
                    page_dir,
                    ctx.cfg,
                    page_index=index,
                    skip_measures=skip_measures,
                    reuse=bool(ctx.args.resume),
                )
            )
            continue
        page_tasks, page_images, page_rendered = plan_in_memory(
            image,
            page.systems,
            page_dir,
            ctx.cfg,
            page_index=index,
            skip_measures=skip_measures,
            render=render,
        )
        tasks.extend(page_tasks)
        images.update(page_images)
        rendered.update(page_rendered)
    return tasks, images, rendered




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

READ_MODE_GEOMETRY = MODE_GEOMETRY
READ_MODE_HYBRID = MODE_HYBRID
READ_MODE_MODEL = MODE_MODEL


def choose_read_mode(
    input_class: int,
    suspicious: int,
    total: int,
    profile: PageProfile | None = None,
    reporter=None,
    requested_ops=None,
) -> str:
    """按输入类别与几何可疑比例选读数模式：判据在 `score.route.choose_route`。

    `profile` 是定位阶段量的页面画像（可缺省）；`requested_ops` 是 route 阶段的 AI
    op 提案（`None` = 用默认管线，行为与 T1 等价）；给了 `reporter` 时顺带发
    `route.decided` 事件，把 op 组合/参数/置信度/理由/画像摘要写进事件流。
    """
    measured = (
        profile.with_read_stats(suspicious, total)
        if profile is not None
        else PageProfile.from_counts(suspicious, total)
    )
    decision = choose_route(measured, input_class, requested_ops=requested_ops)
    if reporter is not None:
        reporter.emit("read", "route.decided", **decision.payload(measured))
    return decision.mode


def _submit_geometry(ctx: RunContext) -> tuple[dict, object]:
    """读几何缓存并在 plan 前提交几何池；提交口径是任务覆盖集的超集，collect 时按任务过滤。"""
    path = ctx.out_dir / GEOMETRY_CACHE
    cached = load_geometry_cache(path, ctx.sha, ctx.skeleton.timeSignatures, ctx.pageset)
    skip = {section.measure for section in ctx.skeleton.multiRest}
    wanted = sorted({
        int(box.index)
        for page in ctx.pageset.pages
        for system in page.systems
        for box in system.measures
        if int(box.index) not in skip
    })
    missing = [measure for measure in wanted if measure not in cached]
    job = submit_geometry(ctx.pageset, ctx.images, ctx.skeleton.timeSignatures, missing)
    return cached, job


def _collect_geometry(ctx: RunContext, cached: dict, tasks: list, job) -> dict:
    """收几何池结果并落盘：只保留任务覆盖的小节，缓存内容与旧路径一致。"""
    measures = sorted({int(box.index) for task in tasks for box in task.measures})
    job.collect_start = time.perf_counter()
    results = collect_geometry(job)
    job.collect_end = time.perf_counter()
    computed = dict(cached)
    computed.update(
        {measure: results[measure] for measure in measures if measure in results})
    if [measure for measure in measures if measure not in cached]:
        save_geometry_cache(ctx.out_dir / GEOMETRY_CACHE, ctx.sha,
                            ctx.skeleton.timeSignatures, ctx.pageset, computed)
    return {measure: computed[measure] for measure in measures if measure in computed}


def _tab_first_pass(ctx: RunContext, tasks: list, prepared: dict, derived: dict) -> tuple:
    """TAB 字形链第一遍 + 滑弦检测（不依赖几何节奏）；返回缓存命中标记或两遍的输入。"""
    path = ctx.out_dir / TAB_GEOMETRY
    if "read" not in ctx.args.force:
        cached = load_tab_geometry(path, ctx.sha, ctx.pageset)
        if cached is not None:
            return "cached", cached
    tab1 = collect_tab_facts(tasks, ctx.pageset, None, images=ctx.crop_images,
                             prepared=prepared, derived=derived)
    slides = _geometry_slides(ctx.pageset, ctx.crop_images, tasks)
    return "fresh", (tab1, slides)


def _tab_evidence(ctx: RunContext, rhythms: dict, tasks: list, first: tuple,
                  prepared: dict, derived: dict) -> tuple:  # noqa: E501 - 参数多
    """第二遍自举读：两遍共用 `prepared`/`derived`，并复用第一遍机器标签（T22d）。"""
    kind, payload = first
    if kind == "cached":
        return payload
    tab1, slides = payload
    if tab1 is None:
        return None, None, slides
    seeded = build_reads(
        rhythms,
        tab1.blocks_by_measure,
        tab1.machine_labels_by_measure,
        tasks,
        ctx.skeleton.tuning,
        slides,
    )
    tab2 = collect_tab_facts(
        tasks, ctx.pageset, list(seeded.reads), images=ctx.crop_images,
        prepared=prepared, derived=derived,
        machine_labels=tab1.machine_labels_by_measure)
    if tab2 is not None:
        save_tab_geometry(ctx.out_dir / TAB_GEOMETRY, ctx.sha, ctx.pageset, tab1, tab2, slides)
    return tab1, tab2, slides


def _apply_printed_chain(ctx: RunContext, reads: list[MeasureRead]) -> list[MeasureRead]:
    """M2：用印刷号链给显示小节填 `MeasureRead.printed`（只在读没有号时填，不覆盖模型号）。"""
    chain = getattr(ctx, "printed_chain", None)
    if chain is None:
        return reads
    values = {int(entry.anchor_bar): int(entry.value) for entry in chain.entries
              if entry.value is not None and entry.anchor_bar is not None}
    for read in reads:
        if read.printed is None and int(read.index) in values:
            read.printed = values[int(read.index)]
    return reads


def _with_multi_rest(ctx: RunContext, reads: list[MeasureRead]) -> list[MeasureRead]:
    """多小节休止的显示小节没进任务，补成"休止 + 条数"的读数。"""
    filled = list(reads)
    known = {read.index for read in filled}
    for section in ctx.skeleton.multiRest:
        if section.measure not in known:
            filled.append(MeasureRead(index=section.measure, beats=[], unreadable=False,
                                      multiRest=section.count))
    filled.sort(key=lambda read: read.index)
    return _apply_printed_chain(ctx, filled)


def _check_suspicious(ctx: RunContext, tasks: list, geometry: GeometryReads, provider) -> tuple[int, int, int]:
    """只对可疑小节调模型复核；返回 (模型调用数, 缓存数, 失败数)，失败不阻断。"""
    suspicious_tasks = [task for task in tasks if geometry.task_suspicious(task)]
    if not suspicious_tasks:
        ctx.reads = _with_multi_rest(ctx, list(geometry.reads))
        return 0, 0, 0
    ctx.total_measures = budget_measure_count(tasks, ctx.skeleton)
    ctx.guard.total_measures = ctx.total_measures
    attach_digit_geometry(suspicious_tasks, ctx.pageset, ctx.crop_images)
    cached, pending = _split_cached(ctx, suspicious_tasks)
    _read_pending(ctx, provider, pending)
    checks = {read.index: read for result in ctx.results for read in result.reads}
    failed = [result for result in ctx.results if result.errorCode is not None]
    if failed:
        ctx.reporter.emit("read", "read.check.failed", failed=len(failed),
                          measures=[read.index for result in failed for read in result.reads])
    ctx.provider = provider
    class5_reads, class5_info = merge_class5_stage(
        ctx.args.input_class, geometry.reads, geometry.suspicious, checks)
    if class5_info is None:
        merged = merge_suspicious(geometry, checks)
    else:
        merged = class5_reads
        ctx.reporter.emit("read", "read.class5.merge", path="hybrid", **class5_info)
        ctx.class5_merge_info = class5_info
    ctx.unreadable_measures = geometry.suspicious_indices() - set(checks)
    ctx.reads = _with_multi_rest(ctx, merged)
    return len(pending), cached, len(failed)


def _read_all_with_model(ctx: RunContext, tasks: list, provider) -> tuple[int, int]:
    """整首退回模型逐小节读（坏输入保底）：读全任务，结果覆盖几何读数。"""
    ctx.total_measures = budget_measure_count(tasks, ctx.skeleton)
    ctx.guard.total_measures = ctx.total_measures
    attach_digit_geometry(tasks, ctx.pageset, ctx.crop_images)
    cached, pending = _split_cached(ctx, tasks)
    _read_pending(ctx, provider, pending)
    checks = {read.index: read for result in ctx.results for read in result.reads}
    missing = [read for read in ctx.geometry_read.reads if read.index not in checks]
    if pending and all(result.errorCode is not None for result in ctx.results):
        code = ctx.results[0].errorCode or ErrorCode.E_VLM_SCHEMA
        raise Blocked(block(ctx.reporter, ctx.out_dir, "read", code, "模型读数全部失败"))
    merged = [checks.get(read.index, read) for read in ctx.geometry_read.reads]
    class5_reads, class5_info = merge_class5_stage(
        ctx.args.input_class, ctx.geometry_read.reads, ctx.geometry_read.suspicious, checks)
    if class5_info is not None:
        merged = class5_reads
        ctx.reporter.emit("read", "read.class5.merge", path="model", **class5_info)
        ctx.class5_merge_info = class5_info
    ctx.unreadable_measures = {read.index for read in missing}
    ctx.reads = _with_multi_rest(ctx, merged)
    return len(pending), cached

def stage_read(ctx: RunContext) -> None:
    start = ctx.stage_begin("read")
    read_t0 = time.perf_counter(); timings: dict[str, int] = {}
    memory = ctx.args.input_class == _MEMORY_CROP_CLASS
    cache_hit = memory and _tab_cache_hit(ctx)
    cached, job = _submit_geometry(ctx)
    try:
        plan_at = time.perf_counter()
        tasks, images, rendered = _plan_tasks(ctx, render=not cache_hit)
        timings["planStart"] = int((plan_at - read_t0) * 1000)
        timings["planEnd"] = int((time.perf_counter() - read_t0) * 1000)
        if not tasks:
            raise Blocked(
                block(ctx.reporter, ctx.out_dir, "read", ErrorCode.E_NO_SYSTEM,
                      "裁切规划没有产出任务")
            )
        _fill_hints(ctx.skeleton, tasks)
        if ctx.args.input_class == 5: fix_task_deg(ctx.pageset, tasks)
        ctx.tasks = tasks
        ctx.crop_images = images if memory else load_crop_images(tasks)
        prepared, derived = {}, {}  # 两遍链共用：裁片预处理 / pass1 归一化字形
        first_pass = _tab_first_pass(ctx, tasks, prepared, derived)
        rhythms = _collect_geometry(ctx, cached, tasks, job)
        timings.update(job.timings_ms(read_t0))
        job = None
    finally:
        if job is not None:
            abort_geometry(job)
    pass2_at = time.perf_counter()
    tab1, tab2, slides = _tab_evidence(ctx, rhythms, tasks, first_pass, prepared, derived)
    timings["pass2Start"] = int((pass2_at - read_t0) * 1000)
    timings["pass2End"] = int((time.perf_counter() - read_t0) * 1000)
    if ctx.args.input_class == 5:
        blocks = (tab2.blocks_by_measure if tab2 is not None
                  else (tab1.blocks_by_measure if tab1 is not None else {}))
        rhythms = refine_rhythms_with_tab_onsets(
            ctx.pageset, ctx.images, ctx.skeleton.timeSignatures, rhythms, blocks)
        save_geometry_cache(ctx.out_dir / GEOMETRY_CACHE, ctx.sha,
                            ctx.skeleton.timeSignatures, ctx.pageset, rhythms)
    tab = tab2 if tab2 is not None else tab1
    geometry = build_reads(
        rhythms,
        tab.blocks_by_measure if tab is not None else {},
        tab.machine_labels_by_measure if tab is not None else {},
        tasks,
        ctx.skeleton.tuning,
        slides,
    )
    if tab2 is not None:
        geometry.warnings = unstable_measures(
            tab1.machine_labels_by_measure, tab2.machine_labels_by_measure)
        ctx.tab_facts = tab2
        ctx.tab_facts_reads = sorted(geometry.reads, key=lambda read: read.index)
    ctx.geometry_read = geometry
    provider = make_provider(ctx.args, ctx.out_dir)
    ctx.provider = provider
    mode = choose_read_mode(
        ctx.args.input_class,
        geometry.suspicious_count,
        len(geometry.reads),
        profile=getattr(ctx, "profile", None),
        reporter=ctx.reporter,
        requested_ops=getattr(ctx, "requested_ops", None),
    )
    ctx.read_mode = mode
    if memory:
        need_crops = (mode != READ_MODE_GEOMETRY or tab2 is None
                      or bool(tab2.suspects) or bool(tab2.abstained_blocks))
        if need_crops:
            if not ctx.crop_images:
                tasks, ctx.crop_images, rendered = _plan_tasks(ctx, render=True)
                _fill_hints(ctx.skeleton, tasks)
                ctx.tasks = tasks
            materialize_crops(tasks, rendered)
    if mode == READ_MODE_MODEL:
        calls, cached = _read_all_with_model(ctx, tasks, provider)
    else:
        calls, cached, _failed = _check_suspicious(ctx, tasks, geometry, provider)
    timings["readWall"] = int((time.perf_counter() - read_t0) * 1000)
    ctx.reporter.emit(
        "read", "read.done", calls=calls, cached=cached, mode=mode,
        systems=len(ctx.pageset.pages), geometryMeasures=len(geometry.reads),
        suspicious=geometry.suspicious_count, timings=timings,
    )
    ctx.stage_end("read", start, calls=calls, cached=cached, mode=mode,
                  suspicious=geometry.suspicious_count)
    if ctx.args.until == "read":
        ctx.stopped = True


def collect_reads(ctx: RunContext) -> None:
    """读数已在 `stage_read` 里汇总好（几何主链）；旧调用点保留为空操作防重复覆盖。"""
    if ctx.reads or ctx.skeleton is None:
        return
    reads = [read for result in ctx.results for read in result.reads]
    ctx.reads = _with_multi_rest(ctx, reads)
