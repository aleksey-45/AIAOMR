"""复读/整合编排：机器候选 → L2 受限 correction 请求 → L3 机器不变量采纳。

历史链路（T2 之前）是"盲读复读"：同一裁片再读一遍模型，再按不变量替换。T6 改为
**整合请求**：不再送图重读整段，只把机器候选与证据（逐拍几何节奏、TAB 块候选/分数、
报警 claim/expected、全局约束）发给 L2，模型只输出受限 `corrections[]`；采纳规则在
`score/integrate.py`（机器不变量不通过就整组拒绝、原读数保留并报警）。

盲读独立性：请求 payload 只含机器事实（`build_correction_facts`），**不含第一次读数**。
账单仍在本层：`--resume`/缓存命中不重复付费，调用走预算闸。旧的逐小节盲读链路已随
T6 移除，这里只保留整合请求入口。
"""

from __future__ import annotations

from ..measure.correction import CorrectionError, request_corrections
from ..score.integrate import apply_corrections, build_correction_facts
from ..score.verify.invariants import check_all
from ..score.verify.reread_candidates import candidate_alarms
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
