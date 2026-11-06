"""盲读复读编排：TAB 可疑小节（A8b 等）与非 TAB 报警（A1/A4b）两条链路。

复读沿用原小节裁片（含谱号区、不再放大），提示词只带报警规则与 claim/expected，
不带上一次读数（盲读，保证两次读数独立）。模型访问仍然只经 L2；这里只编排调用与落盘。
"""

from __future__ import annotations

from ..kernel.contracts import MeasureResult, MeasureTask
from ..measure.read import read_systems
from ..score.verify.invariants import check_all
from ..score.verify.reread_candidates import candidate_alarms, judge_candidate
from .bridges import collect_tab_facts
from .context import RunContext
from .control import Blocked


def _task_maps(tasks) -> dict[int, tuple]:
    """小节号 → (原裁片任务, 小节框)；同一小节只归属第一个任务。"""
    found: dict[int, tuple] = {}
    for task in tasks:
        for box in task.measures:
            found.setdefault(box.index, (task, box))
    return found


def _reread_task(base, box, hints: dict, call_id: str) -> MeasureTask:
    """原裁片 + 新 hints 的复读任务；裁片只改 kind，不重裁不放大。"""
    return MeasureTask(
        system=base.system,
        measures=[box],
        crop=base.crop.model_copy(update={"kind": "reread"}),
        hints=hints,
        callId=call_id,
    )


def _build_reread_tasks(tasks: list, candidates: list[int], tab) -> list[MeasureTask]:
    """TAB 可疑小节的单独裁片任务；`expectedBlockCount` 用几何块数（AD-01）。"""
    blocks = getattr(tab, "blocks_by_measure", None) or {}
    built: list[MeasureTask] = []
    for measure, (base, box) in sorted(_task_maps(tasks).items()):
        if measure not in candidates:
            continue
        hints = dict(base.hints)
        hints["expectedBlockCount"] = len(blocks.get(measure) or [])
        built.append(_reread_task(base, box, hints, f"reread-{base.callId}"))
    return built


def _build_alarm_reread_tasks(tasks: list, candidates: list[dict], tab) -> list[MeasureTask]:
    """报警小节的盲读任务：hints 只追加报警本身与 TAB 块数，不带上一遍读数。"""
    blocks = getattr(tab, "blocks_by_measure", None) or {}
    by_index = _task_maps(tasks)
    built: list[MeasureTask] = []
    for candidate in candidates:
        measure = int(candidate["measure"])
        found = by_index.get(measure)
        if found is None:
            continue
        base, box = found
        hints = dict(base.hints)
        hints["alarmReread"] = [dict(entry) for entry in candidate["alarms"]]
        if tab is not None:
            hints["expectedBlockCount"] = len(blocks.get(measure) or [])
        built.append(_reread_task(base, box, hints, f"reread-alarm-{base.callId}-m{measure}"))
    return built


def _load_cached_rereads(ctx: RunContext, reread_tasks: list) -> tuple[list, list]:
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
    reporter, alarm_id_by_call: dict[str, str], stage_name: str, event_name: str, **data
) -> None:
    """读小节的通用事件里只有 `read.call.started` 要翻译成复读事件。"""
    if event_name != "read.call.started":
        return
    call_id = data.get("callId")
    reporter.emit(
        "reread", "reread.started",
        alarmId=alarm_id_by_call.get(call_id), callId=call_id,
    )


def _read_pending_rereads(
    ctx: RunContext, provider, pending: list, alarm_id_by_call: dict[str, str]
) -> list[MeasureResult]:
    """读待复读任务：落盘并逐次过预算闸（单次 + 累计，消息与读小节同口径）。"""
    results: list[MeasureResult] = []
    for task, result in zip(
        pending,
        read_systems(
            pending, provider, ctx.cfg,
            emit=lambda *args, **data: _emit_call_started(
                ctx.reporter, alarm_id_by_call, *args, **data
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


def _emit_finished(
    ctx: RunContext, measures: list[int], adopted: list[int],
    alarm_id_by_measure: dict[int, str], call_id_by_measure: dict[int, str],
) -> None:
    for measure in measures:
        ctx.reporter.emit(
            "reread", "reread.finished",
            alarmId=alarm_id_by_measure.get(measure),
            callId=call_id_by_measure.get(measure),
            changed=measure in adopted,
        )


def _merge_alarm_reads(reads: list, candidates: list[dict], by_measure: dict[int, object]):
    """把复读读数并回 reads；返回 (新 reads, 采纳小节, 采纳明细, 拒绝明细)。"""
    by_candidate = {int(candidate["measure"]): candidate for candidate in candidates}
    merged: list = []
    adopted: list[int] = []
    accepted: list[dict] = []
    skipped: list[dict] = []
    for read in reads:
        entry = by_candidate.get(read.index)
        if entry is None:
            merged.append(read)
            continue
        decision = judge_candidate(read, by_measure.get(read.index), entry)
        if not decision["adopted"]:
            merged.append(read)
            skipped.append({"measure": read.index, "reason": decision["reason"]})
            continue
        merged.append(by_measure[read.index])
        adopted.append(read.index)
        accepted.append({
            "measure": read.index,
            "rules": entry["rules"],
            "alarms": entry["alarms"],
            "after": decision["after"],
        })
    return merged, sorted(adopted), accepted, skipped


def reread_suspects(ctx: RunContext, tab, alarms):
    """对 TAB 可疑小节盲读复读；返回 (新的 reads, 新的 tab, 新的 alarms, 复读统计)。"""
    from ..score.tab.reread import candidate_measures, merge_reread

    info = {"candidates": 0, "adopted": 0, "rejected": 0, "calls": 0, "cached": 0}
    candidates = candidate_measures(ctx.reads, tab, alarms)
    info["candidates"] = len(candidates)
    reread_tasks = _build_reread_tasks(ctx.tasks, candidates, tab)
    results, pending = _load_cached_rereads(ctx, reread_tasks)
    info["cached"] = len(results)
    alarm_id_by_call = {
        task.callId: f"tab:{task.measures[0].index}" for task in reread_tasks
    }
    if pending:
        results.extend(_read_pending_rereads(ctx, ctx.provider, pending, alarm_id_by_call))
    info["calls"] = len(pending)
    candidate_reads = {
        result.reads[0].index: result.reads[0] for result in results if result.reads
    }
    reads, adopted, rejected = merge_reread(ctx.reads, candidate_reads, tab)
    info["adopted"] = len(adopted)
    info["rejected"] = len(rejected)
    base_call_by_measure = {task.measures[0].index: task.callId for task in ctx.tasks}
    _emit_finished(
        ctx, candidates, adopted,
        {measure: f"tab:{measure}" for measure in candidates},
        {measure: f"reread-{base_call_by_measure.get(measure)}" for measure in candidates},
    )
    if adopted:
        tab = collect_tab_facts(ctx.tasks, ctx.pageset, reads, images=ctx.crop_images or None)
        alarms = check_all(
            reads,
            ctx.skeleton,
            glyph_facts=tab.facts if tab is not None else None,
            digit_counts=tab.counts if tab is not None else None,
        )
    return reads, tab, alarms, info


def reread_alarms(ctx: RunContext, tab, alarms):
    """A1/A4b 报警小节盲读复读；返回 (新的 reads, 新的 tab, 新的 alarms, 统计)。"""
    info = {"candidates": 0, "adopted": 0, "rejected": 0, "calls": 0, "cached": 0,
            "accepted": [], "skipped": []}
    candidates = candidate_alarms(alarms, ctx.reads, tab)
    info["candidates"] = len(candidates)
    tasks = _build_alarm_reread_tasks(ctx.tasks, candidates, tab)
    if not tasks:
        return ctx.reads, tab, alarms, info
    by_measure = {int(candidate["measure"]): candidate for candidate in candidates}
    call_id_by_measure = {task.measures[0].index: task.callId for task in tasks}
    alarm_id_by_measure = {
        measure: f"{by_measure[measure]['rules'][0]}:{measure}"
        for measure in call_id_by_measure
    }
    alarm_id_by_call = {
        call_id: alarm_id_by_measure[measure]
        for measure, call_id in call_id_by_measure.items()
    }
    results, pending = _load_cached_rereads(ctx, tasks)
    info["cached"] = len(results)
    if pending:
        results.extend(_read_pending_rereads(ctx, ctx.provider, pending, alarm_id_by_call))
    info["calls"] = len(pending)
    reads_by_measure = {
        read.index: read for result in results for read in result.reads
    }
    reads, adopted, accepted, skipped = _merge_alarm_reads(ctx.reads, candidates, reads_by_measure)
    info["adopted"] = len(adopted)
    info["rejected"] = len(skipped)
    info["accepted"] = accepted
    info["skipped"] = skipped
    _emit_finished(
        ctx, sorted(call_id_by_measure), adopted, alarm_id_by_measure, call_id_by_measure)
    if adopted:
        if tab is not None:
            refreshed = collect_tab_facts(
                ctx.tasks, ctx.pageset, reads, images=ctx.crop_images or None)
            tab = refreshed or tab
        alarms = check_all(
            reads,
            ctx.skeleton,
            glyph_facts=tab.facts if tab is not None else None,
            digit_counts=tab.counts if tab is not None else None,
        )
    return reads, tab, alarms, info
