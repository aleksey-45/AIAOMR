"""复读/整合编排：机器候选 → L2 受限 correction 请求 → L3 机器不变量采纳。

历史链路（T2 之前）是"盲读复读"：同一裁片再读一遍模型，再按不变量替换。T6 改为
**整合请求**：不再送图重读整段，只把机器候选与证据（逐拍几何节奏、TAB 块候选/分数、
报警 claim/expected、全局约束）发给 L2，模型只输出受限 `corrections[]`；采纳规则在
`score/integrate.py`（机器不变量不通过就整组拒绝、原读数保留并报警）。

盲读独立性：请求 payload 只含机器事实（`build_correction_facts`），**不含第一次读数**。
`construct` 与账单仍在本层：`--resume`/缓存命中不重复付费，调用走预算闸。
旧的逐小节盲读函数保留（未被 stage_verify 调用），供历史测试与回退参考。
"""

from __future__ import annotations

from ..kernel.contracts import MeasureResult, MeasureTask
from ..measure.correction import CorrectionError, request_corrections
from ..measure.read import read_systems
from ..score.integrate import apply_corrections, build_correction_facts
from ..score.verify.invariants import check_all
from ..score.verify.reread_candidates import candidate_alarms, judge_candidate
from .bridges import collect_tab_facts
from .context import RunContext
from .control import Blocked
from .geometry_cache import load_geometry_cache

#: 几何节奏缓存（与 verify/read 共用同一文件，命中时不重跑 CV）。
_GEOMETRY_CACHE = "rhythm-geometry.json"


def _blocks_with_mute_evidence(tab) -> dict | None:
    """把 machine_labels 的 mute/X 标签合进 TAB 块，供 mute 采纳按 onset 配对取证。

    `apply_corrections` 的 mute 证据入口读块上的 `mute`/`label` 字段；`blocks_by_measure`
    本身只有 string/tied/glyphs，所以这里按块序与 `machine_labels_by_measure` 对齐补上。
    """
    blocks_by_measure = getattr(tab, "blocks_by_measure", None)
    if not blocks_by_measure:
        return None
    labels_by_measure = getattr(tab, "machine_labels_by_measure", None) or {}
    merged: dict[int, list[dict]] = {}
    for measure, blocks in blocks_by_measure.items():
        labels = labels_by_measure.get(measure) or []
        enriched: list[dict] = []
        for index, block in enumerate(blocks):
            item = dict(block)
            label = labels[index] if index < len(labels) else None
            if label is not None:
                item["mute"] = bool(getattr(label, "mute", False))
                if item["mute"]:
                    item["label"] = "X"
                elif getattr(label, "value", None) is not None:
                    item["label"] = str(label.value)
            enriched.append(item)
        merged[measure] = enriched
    return merged


def _correction_candidates(ctx: RunContext, tab, alarms) -> list[int]:
    """整合请求的候选小节：TAB 可疑块 + A8b + A1/A4b + unreadable。"""
    from ..score.tab.reread import candidate_measures

    candidates: set[int] = set()
    if tab is not None:
        candidates.update(candidate_measures(ctx.reads, tab, alarms))
    for candidate in candidate_alarms(alarms, ctx.reads, tab):
        candidates.add(int(candidate["measure"]))
    for read in ctx.reads:
        if read.unreadable:
            candidates.add(int(read.index))
    return sorted(index for index in candidates if index > 0)


def _charge_correction(ctx: RunContext, provider, usages) -> None:
    if not usages or not hasattr(provider, "cost_cny"):
        return
    for usage in usages:
        code = ctx.guard.charge(
            ctx.reporter, ctx.out_dir, provider, usage, label="整合纠错", stage="verify")
        if code is not None:
            raise Blocked(code)


def _integration_events(ctx: RunContext, candidates: list[int], adopted: list[int]) -> None:
    ctx.reporter.emit("reread", "reread.started", alarmId="correction",
                      callId="correction", candidates=len(candidates))
    adopted_set = set(adopted)
    for measure in candidates:
        ctx.reporter.emit("reread", "reread.finished", alarmId=f"correction:{measure}",
                          callId="correction", changed=measure in adopted_set)


def integrate_corrections(ctx: RunContext, tab, alarms):
    """整合请求：机器候选 → 受限 corrections → 机器不变量采纳；返回 (reads, tab, alarms, info)。

    失败（无 key/网络/schema）只记 warning 并保留原读数，不阻断（报警不阻断的延伸）。
    """
    info = {"candidates": 0, "adopted": 0, "rejected": 0, "calls": 0, "cached": 0,
            "accepted": [], "skipped": [], "error": None}
    candidates = _correction_candidates(ctx, tab, alarms)
    info["candidates"] = len(candidates)
    if not candidates:
        return ctx.reads, tab, alarms, info
    geometry = load_geometry_cache(
        ctx.out_dir / _GEOMETRY_CACHE, ctx.sha, ctx.skeleton.timeSignatures, ctx.pageset)
    try:
        facts = build_correction_facts(
            ctx.reads, ctx.skeleton, geometry, tab, alarms, candidates)
        force = "verify" in getattr(ctx.args, "force", [])
        outcome = request_corrections(
            facts, ctx.provider, ctx.out_dir, ctx.sha, force=force)
    except Blocked:
        raise
    except CorrectionError as exc:
        info["error"] = exc.code.value
        info["calls"] = exc.attempts
        _charge_correction(ctx, ctx.provider, exc.usage)
        ctx.reporter.emit("reread", "reread.failed", level="warn",
                          code=exc.code.value, message=exc.message[:300])
        _integration_events(ctx, candidates, [])
        return ctx.reads, tab, alarms, info
    except Exception as exc:  # noqa: BLE001 - 整合是增强层，任何异常只回落原读数
        info["error"] = type(exc).__name__
        ctx.reporter.emit("reread", "reread.failed", level="warn",
                          code=type(exc).__name__, message=str(exc)[:300])
        _integration_events(ctx, candidates, [])
        return ctx.reads, tab, alarms, info
    _charge_correction(ctx, ctx.provider, outcome.usage)
    info["calls"] = outcome.attempts
    info["cached"] = int(outcome.cached)
    try:
        reads, report = apply_corrections(
            ctx.reads, outcome.corrections, skeleton=ctx.skeleton,
            tab_blocks=_blocks_with_mute_evidence(tab))
    except Blocked:
        raise
    except Exception as exc:  # noqa: BLE001 - 采纳失败只回退原读数，不阻断交付
        info["error"] = type(exc).__name__
        ctx.reporter.emit("reread", "reread.failed", level="warn",
                          code=type(exc).__name__, message=str(exc)[:300])
        _integration_events(ctx, candidates, [])
        return ctx.reads, tab, alarms, info
    info["adopted"] = len(report.adopted)
    info["rejected"] = len({item["measure"] for item in report.rejected})
    info["accepted"] = list(report.applied)
    info["skipped"] = list(report.rejected)
    _integration_events(ctx, candidates, list(report.adopted))
    if not report.adopted:
        return ctx.reads, tab, alarms, info
    if tab is not None:
        refreshed = collect_tab_facts(
            ctx.tasks, ctx.pageset, reads, images=ctx.crop_images or None)
        tab = refreshed or tab
    alarms = check_all(
        reads, ctx.skeleton,
        glyph_facts=tab.facts if tab is not None else None,
        digit_counts=tab.counts if tab is not None else None,
    )
    return reads, tab, alarms, info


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
