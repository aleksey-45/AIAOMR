"""read 阶段：裁切规划 → 提示词灌骨架事实 → 逐小节读 → 落盘 → 成本闸。

读小节是唯一会花大钱的阶段，成本累计也从骨架阶段接过来继续算（§7）。
"""

from __future__ import annotations

from ..kernel.contracts import MeasureRead, MeasureResult
from ..kernel.errors import ErrorCode
from ..measure.crop_plan import plan
from ..measure.read import read_systems
from .budget import budget_measure_count
from .bridges import attach_digit_geometry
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
    """把骨架里读到的拍号/调弦/调号塞进每个任务的提示（A2 之后才验得动空弦音高）。"""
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
    """`--resume` 时复用已付过钱的读小节结果，返回 (缓存条数, 待读任务)。"""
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


def stage_read(ctx: RunContext) -> None:
    start = ctx.stage_begin("read")
    tasks = _plan_tasks(ctx)
    if not tasks:
        raise Blocked(
            block(ctx.reporter, ctx.out_dir, "read", ErrorCode.E_NO_SYSTEM, "裁切规划没有产出任务")
        )
    _fill_hints(ctx, tasks)
    attach_digit_geometry(tasks, ctx.pageset, ctx.images)
    provider = make_provider(ctx.args, ctx.out_dir)
    ctx.total_measures = budget_measure_count(tasks, ctx.skeleton)
    ctx.guard.total_measures = ctx.total_measures
    cached, pending = _split_cached(ctx, tasks)
    _read_pending(ctx, provider, pending)
    if ctx.results and all(result.errorCode is not None for result in ctx.results):
        code = ctx.results[0].errorCode or ErrorCode.E_VLM_SCHEMA
        raise Blocked(block(ctx.reporter, ctx.out_dir, "read", code, "所有调用都失败"))
    ctx.reporter.emit(
        "read", "read.done", calls=len(pending), cached=cached,
        systems=len(ctx.pageset.pages),
    )
    ctx.stage_end("read", start, calls=len(pending), cached=cached)
    ctx.tasks = tasks
    ctx.provider = provider
    if ctx.args.until == "read":
        ctx.stopped = True


def collect_reads(ctx: RunContext) -> None:
    """汇总逐小节读数；多小节休止的显示小节没送模型，补成"休止 + 条数"的读数。"""
    reads = [read for result in ctx.results for read in result.reads]
    if ctx.skeleton is not None:
        for section in ctx.skeleton.multiRest:
            if all(read.index != section.measure for read in reads):
                reads.append(
                    MeasureRead(
                        index=section.measure,
                        beats=[],
                        unreadable=False,
                        multiRest=section.count,
                    )
                )
    reads.sort(key=lambda read: read.index)
    ctx.reads = reads
