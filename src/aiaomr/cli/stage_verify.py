"""verify 阶段：验算 + 盲读复读 + 机器模板值覆盖；结果是 judgments.json 与报警清单。"""

from __future__ import annotations

import json

from ..score.rhythm_second_opinion import (
    a1_suspect_measures, from_cache, geometry_by_measure, merge_reads, to_cache)
from ..score.tab.read import apply_machine_values
from ..score.verify.invariants import check_all
from .bridges import collect_tab_facts
from .context import RunContext
from .helpers import write_json
from .reread import reread_suspects

#: 几何节奏读数缓存：按输入 SHA + 拍号复用，重跑/`--resume` 不再重复跑 CV。
_GEOMETRY_CACHE = "rhythm-geometry.json"


def _cached_geometry(ctx: RunContext) -> dict:
    """读几何节奏缓存；输入或拍号变了就当没缓存。"""
    path = ctx.out_dir / _GEOMETRY_CACHE
    if not path.exists():
        return {}
    try:
        raw = json.loads(path.read_text(encoding="utf-8"))
    except json.JSONDecodeError:
        return {}
    signatures = [signature.model_dump() for signature in ctx.skeleton.timeSignatures]
    if raw.get("inputSha256") != ctx.sha or raw.get("timeSignatures") != signatures:
        return {}
    return from_cache(raw)


def _save_geometry_cache(ctx: RunContext, geometry: dict) -> None:
    signatures = [signature.model_dump() for signature in ctx.skeleton.timeSignatures]
    write_json(
        ctx.out_dir / _GEOMETRY_CACHE,
        {"inputSha256": ctx.sha, "timeSignatures": signatures, **to_cache(geometry)},
    )


def _apply_rhythm_second_opinion(ctx: RunContext) -> dict:
    """A1 失败的小节用几何节奏兜底（AD-09）；只对没缓存的 suspect 小节跑 CV。"""
    suspects = a1_suspect_measures(ctx.reads, ctx.skeleton)
    if not suspects:
        return {"suspects": [], "adopted": [], "skipped": [], "cached": 0}
    geometry = _cached_geometry(ctx)
    missing = [measure for measure in suspects if measure not in geometry]
    if missing:
        geometry.update(geometry_by_measure(
            ctx.pageset, ctx.images, ctx.skeleton.timeSignatures, missing))
        _save_geometry_cache(ctx, geometry)
    reads, info = merge_reads(ctx.reads, ctx.skeleton, geometry, suspects=suspects)
    ctx.reads = reads
    info["cached"] = len(suspects) - len(missing)
    if info["adopted"]:
        ctx.reporter.emit(
            "verify", "rhythm.secondOpinion",
            adopted=[item["measure"] for item in info["adopted"]],
            skipped=[item["measure"] for item in info["skipped"]],
            cached=info["cached"],
        )
    return info


def stage_verify(ctx: RunContext) -> None:
    start = ctx.stage_begin("verify")
    tab = collect_tab_facts(ctx.tasks, ctx.pageset, ctx.reads)
    alarms = check_all(
        ctx.reads,
        ctx.skeleton,
        glyph_facts=tab.facts if tab is not None else None,
        digit_counts=tab.counts if tab is not None else None,
    )
    reread_info = {"candidates": 0, "adopted": 0, "rejected": 0, "calls": 0, "cached": 0}
    if tab is not None:
        ctx.reads, tab, alarms, reread_info = reread_suspects(ctx, tab, alarms)
    # 复读之后再做节奏第二意见（R-21/AD-09）：A1 失败的小节用几何节奏兜底；
    # 采纳过就重算报警，让被兜底的 A1 离开报警清单（记录在 rhythmSecondOpinion）。
    rhythm_info = _apply_rhythm_second_opinion(ctx)
    if rhythm_info["adopted"]:
        alarms = check_all(
            ctx.reads,
            ctx.skeleton,
            glyph_facts=tab.facts if tab is not None else None,
            digit_counts=tab.counts if tab is not None else None,
        )
    write_json(
        ctx.out_dir / "judgements.json",
        {
            "alarms": [alarm.as_dict() for alarm in alarms],
            "tabSuspects": tab.suspects if tab is not None else [],
            "reread": reread_info,
            "rhythmSecondOpinion": rhythm_info,
        },
    )
    ctx.reporter.emit("verify", "verify.done", alarms=len(alarms),
                      rereadAdopted=reread_info["adopted"])
    ctx.stage_end("verify", start, alarms=len(alarms))
    # TAB 值以机器读为准：装配前用机器模板值覆盖 fret/digit/pitch
    # （abstain/闷音/块数不符时保留模型值）。
    if tab is not None:
        ctx.reads = apply_machine_values(ctx.reads, tab, ctx.skeleton.tuning)
    ctx.tab = tab
    ctx.alarms = alarms
