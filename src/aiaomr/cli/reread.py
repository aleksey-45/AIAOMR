"""TAB 盲读复读：对可疑小节发起第二次调用，采纳条件 = 复读音数与机器块数一致。

复读沿用原小节裁片（含谱号区、不再放大），提示词只带 claim/expected，不带上一次读数
（盲读，保证两次读数独立）。模型访问仍然只经 L2；这里只编排调用与落盘。
"""

from __future__ import annotations

from ..kernel.contracts import MeasureResult, MeasureTask
from ..measure.read import read_systems
from ..score.verify.invariants import check_all
from .bridges import collect_tab_facts
from .context import RunContext
from .control import Blocked


def _build_reread_tasks(tasks: list, candidates: list[int], tab) -> list[MeasureTask]:
    """每个可疑小节的单独裁片任务；`expectedBlockCount` 用几何块数（AD-01）。"""
    task_by_measure: dict[int, MeasureTask] = {}
    for task in tasks:
        for box in task.measures:
            task_by_measure.setdefault(box.index, task)
    reread_tasks: list[MeasureTask] = []
    for measure_index in candidates:
        base = task_by_measure.get(measure_index)
        if base is None:
            continue
        box = next((item for item in base.measures if item.index == measure_index), None)
        if box is None:
            continue
        hints = dict(base.hints)
        hints["expectedBlockCount"] = len(tab.blocks_by_measure.get(measure_index) or [])
        reread_tasks.append(
            MeasureTask(
                system=base.system,
                measures=[box],
                crop=base.crop.model_copy(update={"kind": "reread"}),
                hints=hints,
                callId=f"reread-{base.callId}",
            )
        )
    return reread_tasks


def _load_cached_rereads(ctx: RunContext, reread_tasks: list) -> tuple[list[MeasureResult], list[MeasureTask]]:
    """`--resume` 时复用已付过钱的复读结果；返回 (缓存结果, 待读任务)。"""
    results: list[MeasureResult] = []
    pending: list[MeasureTask] = []
    for task in reread_tasks:
        cache_path = ctx.out_dir / "reread" / f"{task.callId}.json"
        if ctx.args.resume and cache_path.exists():
            results.append(MeasureResult.model_validate_json(cache_path.read_text(encoding="utf-8")))
        else:
            pending.append(task)
    return results, pending


def _emit_call_started(
    reporter, measure_by_call: dict[str, int], stage_name: str, event_name: str, **data
) -> None:
    """读小节的通用事件里只有 `read.call.started` 要翻译成复读事件。"""
    if event_name != "read.call.started":
        return
    call_id = data.get("callId")
    reporter.emit(
        "reread", "reread.started",
        alarmId=f"tab:{measure_by_call.get(call_id)}", callId=call_id,
    )


def _read_pending_rereads(
    ctx: RunContext, provider, pending: list, measure_by_call: dict[str, int]
) -> list[MeasureResult]:
    """读待复读任务：落盘并逐次过预算闸（单次 + 累计，消息与读小节同口径）。"""
    results: list[MeasureResult] = []
    for task, result in zip(
        pending,
        read_systems(
            pending, provider, ctx.cfg,
            emit=lambda *args, **data: _emit_call_started(
                ctx.reporter, measure_by_call, *args, **data
            ),
        ),
    ):
        (ctx.out_dir / "reread").mkdir(parents=True, exist_ok=True)
        (ctx.out_dir / "reread" / f"{task.callId}.json").write_text(
            result.model_dump_json(indent=1), encoding="utf-8"
        )
        if hasattr(provider, "cost_cny") and result.usage:
            code = ctx.guard.charge(
                ctx.reporter, ctx.out_dir, provider, result.usage, label="单次复读"
            )
            if code is not None:
                raise Blocked(code)
        results.append(result)
    return results


def _emit_finished(ctx: RunContext, candidates: list[int], adopted: list, base_call_by_measure: dict) -> None:
    for measure_index in candidates:
        ctx.reporter.emit(
            "reread", "reread.finished",
            alarmId=f"tab:{measure_index}",
            callId=f"reread-{base_call_by_measure.get(measure_index)}",
            changed=measure_index in adopted,
        )


def reread_suspects(ctx: RunContext, tab, alarms):
    """对可疑小节盲读复读；返回 (新的 reads, 新的 tab, 新的 alarms, 复读统计)。"""
    from ..score.tab.reread import candidate_measures, merge_reread

    info = {"candidates": 0, "adopted": 0, "rejected": 0, "calls": 0, "cached": 0}
    candidates = candidate_measures(ctx.reads, tab, alarms)
    info["candidates"] = len(candidates)
    reread_tasks = _build_reread_tasks(ctx.tasks, candidates, tab)
    results, pending = _load_cached_rereads(ctx, reread_tasks)
    info["cached"] = len(results)
    measure_by_call = {task.callId: task.measures[0].index for task in reread_tasks}
    if pending:
        results.extend(_read_pending_rereads(ctx, ctx.provider, pending, measure_by_call))
    info["calls"] = len(pending)
    candidate_reads = {
        result.reads[0].index: result.reads[0] for result in results if result.reads
    }
    reads, adopted, rejected = merge_reread(ctx.reads, candidate_reads, tab)
    info["adopted"] = len(adopted)
    info["rejected"] = len(rejected)
    base_call_by_measure = {task.measures[0].index: task.callId for task in ctx.tasks}
    _emit_finished(ctx, candidates, adopted, base_call_by_measure)
    if adopted:
        tab = collect_tab_facts(ctx.tasks, ctx.pageset, reads, images=ctx.crop_images or None)
        alarms = check_all(
            reads,
            ctx.skeleton,
            glyph_facts=tab.facts if tab is not None else None,
            digit_counts=tab.counts if tab is not None else None,
        )
    return reads, tab, alarms, info
