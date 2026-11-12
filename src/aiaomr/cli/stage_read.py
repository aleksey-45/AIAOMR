"""read 阶段：几何读谱为主链，模型只复核可疑小节（R-22 / AD-10）；class-5 走几何完整优先合并。"""

from __future__ import annotations

import time

from ..kernel.contracts import MeasureRead, MeasureResult
from ..kernel.errors import ErrorCode
from ..measure.read import read_systems
from ..score.class5.ink_read import refine_with_ink
from ..score.geometry_measures import (
    GeometryReads,
    build_reads,
    merge_suspicious,
    unstable_measures,
)
from ..score.locate.class5 import fix_task_deg
from ..score.read_merge import (
    merge_class5_stage,
    parse_contexts,
    parse_payload,
    tab_attack_onset_xs,
    tab_attack_onsets,
)
from ..score.rhythm_second_opinion import (
    abort_geometry,
    collect_geometry,
    refine_rhythms_with_tab_onsets,
    submit_geometry,
)
from ..score.route import (
    MODE_GEOMETRY,
    MODE_HYBRID,
    MODE_MODEL,
    MODEL_FALLBACK_RATIO,
    PageProfile,
    choose_route,
)
from ..score.structure.graph import graphs_counts
from ..score.structure.pages import extract_page_graphs
from ..score.structure.symbol_evidence import collect_read_evidence, evidence_stats
from .bridges import attach_digit_geometry, collect_tab_facts, load_crop_images, materialize_crops
from .bridges import detect_slides as _geometry_slides
from .bridges import fill_read_hints as _fill_hints
from .budget import budget_measure_count
from .context import RunContext
from .control import Blocked, block, make_provider
from .geometry_cache import save_geometry_cache
from .geometry_evidence import (
    MEMORY_CROP_CLASS,
)
from .geometry_evidence import (
    collect_geometry as _collect_geometry,
)
from .geometry_evidence import (
    plan_tasks as _plan_tasks,
)
from .geometry_evidence import (
    submit_geometry as _submit_geometry,
)
from .geometry_evidence import (
    tab_cache_hit as _tab_cache_hit,
)
from .geometry_evidence import (
    tab_evidence as _tab_evidence,
)
from .geometry_evidence import (
    tab_first_pass as _tab_first_pass,
)
from .helpers import RHYTHM_GEOMETRY, write_json
from .stage_input import CLASS5

#: 兼容 re-export：几何证据链实现已搬到 `geometry_evidence.py`，旧私有名仍从本模块可取。
_MEMORY_CROP_CLASS = MEMORY_CROP_CLASS


def _split_cached(ctx: RunContext, tasks: list) -> tuple[int, list]:
    """`--resume` 时复用已付过钱的复核结果，返回 (缓存条数, 待读任务)。"""
    cached = 0
    pending: list = []
    for task in tasks:
        cache_path = ctx.out_dir / "measures" / f"{task.callId}.json"
        if ctx.args.resume and cache_path.exists() and "read" not in ctx.args.force:
            try:
                ctx.results.append(
                    MeasureResult.model_validate_json(cache_path.read_text(encoding="utf-8"))
                )
            except (OSError, ValueError):
                # 半截/损坏的缓存当 miss：重读并由 write_json 原子覆盖。
                pending.append(task)
            else:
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
        write_json(
            ctx.out_dir / "measures" / f"{task.callId}.json", result.model_dump(mode="json")
        )
        if hasattr(provider, "cost_cny") and result.usage:
            code = ctx.guard.charge(
                ctx.reporter, ctx.out_dir, provider, result.usage, label="单次调用"
            )
            if code is not None:
                raise Blocked(code)
        ctx.results.append(result)


READ_MODE_GEOMETRY = MODE_GEOMETRY
READ_MODE_HYBRID = MODE_HYBRID
READ_MODE_MODEL = MODE_MODEL


def build_read_relations(ctx: RunContext, tab=None) -> list | None:
    """class-5 才构建结构关系图并挂到 ctx；返回 None 表示不接线（class-3 路径）。

    class-3 在这里立即返回：不构建、不发事件、不写 `judgements.relations`（字节不变）。
    class-5 构建失败只发 warn 事件、返回 None，不阻断交付（结构层是实验接线）。
    """
    if int(ctx.args.input_class) != CLASS5:
        return None
    try:
        graphs = extract_page_graphs(ctx.pageset, ctx.images, tab=tab)
    except Exception as exc:  # noqa: BLE001 - 实验接线失败只报警，不阻断 read 交付
        ctx.reporter.emit(
            "read", "read.relations", level="warn", version=1, systems=0,
            error=type(exc).__name__, message=str(exc)[:300],
        )
        return None
    ctx.structure_graphs = graphs
    ctx.reporter.emit("read", "read.relations", version=1, **graphs_counts(graphs))
    return graphs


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


#: P3b-plumb 旁路 helper 的实现移到 `score/read_merge.py`；旧私有名继续从本模块可取。
_tab_attack_onset_xs = tab_attack_onset_xs
_tab_attack_onsets = tab_attack_onsets
_parse_contexts = parse_contexts


def _finish_read(ctx: RunContext) -> None:
    """`--until read` 到此为止（其它阶段继续）。"""
    ctx.stopped = ctx.args.until == "read"


def _collect_read_evidence(ctx: RunContext) -> None:
    """class-5 read 后处理：证据图 missing_head 审核位（只读，不改 IR/决策）。"""
    if int(ctx.args.input_class) != CLASS5:
        ctx.read_evidence = None
        return
    started = time.perf_counter()
    ctx.read_evidence = collect_read_evidence(ctx.pageset, ctx.images)
    payload = evidence_stats(ctx.read_evidence)
    payload["path"] = "read"
    payload["wallMs"] = int((time.perf_counter() - started) * 1000)
    ctx.reporter.emit("read", "read.evidence", **payload)


def _apply_parse(ctx: RunContext, class5_info: dict, merged: list, path: str) -> None:
    """发 `read.parse` 并把统计挂到 ctx，供 verify 写 `judgements.readParse`（class-5 only）。"""
    ctx.parse_summary = parse_payload(class5_info, len(merged))
    ctx.parse_abstains = {
        int(item["measure"]): str(item["reason"]) for item in class5_info["abstained"]
    }
    ctx.reporter.emit("read", "read.parse", path=path, **ctx.parse_summary)


def _check_suspicious(
    ctx: RunContext, tasks: list, geometry: GeometryReads, provider, tab=None,
) -> tuple[int, int, int]:
    """只对可疑小节调模型复核；返回 (模型调用数, 缓存数, 失败数)，失败不阻断。"""
    suspicious_tasks = [task for task in tasks if geometry.task_suspicious(task)]
    if not suspicious_tasks:
        ctx.reads = _with_multi_rest(ctx, list(geometry.reads))
        return 0, 0, 0
    ctx.guard.total_measures = budget_measure_count(tasks, ctx.skeleton)
    attach_digit_geometry(suspicious_tasks, ctx.pageset, ctx.crop_images)
    cached, pending = _split_cached(ctx, suspicious_tasks)
    _read_pending(ctx, provider, pending)
    checks = {read.index: read for result in ctx.results for read in result.reads}
    failed = [result for result in ctx.results if result.errorCode is not None]
    if failed:
        ctx.reporter.emit("read", "read.check.failed", failed=len(failed),
                          measures=[read.index for result in failed for read in result.reads])
    ctx.provider = provider
    class5 = int(ctx.args.input_class) == CLASS5
    onset_xs = _tab_attack_onset_xs(tab, tasks) if class5 else None
    tab_blocks = (None if onset_xs is None
                  else {index: len(values) for index, values in onset_xs.items()})
    class5_reads, class5_info = merge_class5_stage(
        ctx.args.input_class, geometry.reads, geometry.suspicious, checks,
        time_signatures=ctx.skeleton.timeSignatures,
        tab_blocks=tab_blocks,
        geometry_evidence=(
            _parse_contexts(geometry, tasks, onset_xs) if class5 else None))
    if class5_info is None:
        merged = merge_suspicious(geometry, checks)
    else:
        merged = class5_reads
        ctx.reporter.emit("read", "read.class5.merge", path="hybrid",
                          kept=class5_info["kept"], filled=class5_info["filled"],
                          fallback=class5_info["fallback"],
                          no_model=class5_info["no_model"])
        _apply_parse(ctx, class5_info, merged, "hybrid")
    ctx.unreadable_measures = geometry.suspicious_indices() - set(checks)
    ctx.reads = _with_multi_rest(ctx, merged)
    return len(pending), cached, len(failed)


def _read_all_with_model(ctx: RunContext, tasks: list, provider, tab=None) -> tuple[int, int]:
    """整首退回模型逐小节读（坏输入保底）：读全任务，结果覆盖几何读数。"""
    ctx.guard.total_measures = budget_measure_count(tasks, ctx.skeleton)
    attach_digit_geometry(tasks, ctx.pageset, ctx.crop_images)
    cached, pending = _split_cached(ctx, tasks)
    _read_pending(ctx, provider, pending)
    checks = {read.index: read for result in ctx.results for read in result.reads}
    missing = [read for read in ctx.geometry_read.reads if read.index not in checks]
    if pending and all(result.errorCode is not None for result in ctx.results):
        code = ctx.results[0].errorCode or ErrorCode.E_VLM_SCHEMA
        raise Blocked(block(ctx.reporter, ctx.out_dir, "read", code, "模型读数全部失败"))
    merged = [checks.get(read.index, read) for read in ctx.geometry_read.reads]
    class5 = int(ctx.args.input_class) == CLASS5
    onset_xs = _tab_attack_onset_xs(tab, tasks) if class5 else None
    tab_blocks = (None if onset_xs is None
                  else {index: len(values) for index, values in onset_xs.items()})
    class5_reads, class5_info = merge_class5_stage(
        ctx.args.input_class, ctx.geometry_read.reads, ctx.geometry_read.suspicious, checks,
        time_signatures=ctx.skeleton.timeSignatures,
        tab_blocks=tab_blocks,
        geometry_evidence=(
            _parse_contexts(ctx.geometry_read, tasks, onset_xs) if class5 else None))
    if class5_info is not None:
        merged = class5_reads
        ctx.reporter.emit("read", "read.class5.merge", path="model",
                          kept=class5_info["kept"], filled=class5_info["filled"],
                          fallback=class5_info["fallback"],
                          no_model=class5_info["no_model"])
        _apply_parse(ctx, class5_info, merged, "model")
    ctx.unreadable_measures = {read.index for read in missing}
    ctx.reads = _with_multi_rest(ctx, merged)
    return len(pending), cached


def stage_read(ctx: RunContext) -> None:
    start = ctx.stage_begin("read")
    read_t0 = time.perf_counter()
    timings: dict[str, int] = {}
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
        if ctx.args.input_class == CLASS5:
            fix_task_deg(ctx.pageset, tasks)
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
    if ctx.args.input_class == CLASS5:
        blocks = (tab2.blocks_by_measure if tab2 is not None
                  else (tab1.blocks_by_measure if tab1 is not None else {}))
        cut_stats: dict = {}
        rhythms = refine_rhythms_with_tab_onsets(
            ctx.pageset, ctx.images, ctx.skeleton.timeSignatures, rhythms, blocks,
            stats=cut_stats)
        if any(cut_stats.get(key) for key in
               ("band_adopted", "disagreements")):
            ctx.reporter.emit("read", "read.class5.cut_consensus", **cut_stats)
        rhythms, ink_info = refine_with_ink(
            ctx.pageset, ctx.images, ctx.skeleton.timeSignatures, rhythms)
        if ink_info:
            ctx.reporter.emit("read", "read.class5.ink", **ink_info)
        save_geometry_cache(ctx.out_dir / RHYTHM_GEOMETRY, ctx.sha,
                            ctx.skeleton.timeSignatures, ctx.pageset, rhythms)
    tab = tab2 if tab2 is not None else tab1
    build_read_relations(ctx, (tab1, tab2))  # class-5 才构建；class-3 立即返回（读链不变）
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
    _collect_read_evidence(ctx)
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
        calls, cached = _read_all_with_model(ctx, tasks, provider, tab)
    else:
        calls, cached, _failed = _check_suspicious(ctx, tasks, geometry, provider, tab)
    timings["readWall"] = int((time.perf_counter() - read_t0) * 1000)
    ctx.reporter.emit(
        "read", "read.done", calls=calls, cached=cached, mode=mode,
        systems=len(ctx.pageset.pages), geometryMeasures=len(geometry.reads),
        suspicious=geometry.suspicious_count, timings=timings,
    )
    ctx.stage_end("read", start, calls=calls, cached=cached, mode=mode,
                  suspicious=geometry.suspicious_count)
    _finish_read(ctx)
