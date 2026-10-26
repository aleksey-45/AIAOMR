"""verify 阶段：验算 + 盲读复读 + 机器模板值覆盖；结果是 judgments.json 与报警清单。"""

from __future__ import annotations

from ..score.tab.read import apply_machine_values
from ..score.verify.invariants import check_all
from .bridges import collect_tab_facts
from .context import RunContext
from .helpers import write_json
from .reread import reread_suspects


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
    write_json(
        ctx.out_dir / "judgements.json",
        {
            "alarms": [alarm.as_dict() for alarm in alarms],
            "tabSuspects": tab.suspects if tab is not None else [],
            "reread": reread_info,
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
