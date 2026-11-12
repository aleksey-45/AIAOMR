"""verify 阶段：验算 + 机器节奏兜底 + 整合纠错 + 机器模板值覆盖；结果是 judgments.json 与报警清单。"""

from __future__ import annotations

from ..score.finalize_notes import finalize_notes
from ..score.rhythm_second_opinion import a1_suspect_measures, geometry_by_measure, merge_reads
from ..score.structure.symbol_evidence import evidence_payload
from ..score.tab.read import apply_machine_values
from ..score.verify.invariants import check_all
from ..score.verify.pitch_evidence import staff_pitch_evidence
from .bridges import collect_tab_facts
from .context import RunContext
from .geometry_cache import load_geometry_cache, save_geometry_cache
from .helpers import RHYTHM_GEOMETRY, write_json
from .reread import integrate_corrections
from .stage_input import CLASS5


def _apply_rhythm_second_opinion(ctx: RunContext, tab) -> dict:
    """A1 失败的小节用几何节奏兜底（AD-09）；只对没缓存的 suspect 小节跑 CV。"""
    suspects = a1_suspect_measures(ctx.reads, ctx.skeleton)
    if not suspects:
        return {"suspects": [], "adopted": [], "skipped": [], "cached": 0}
    geometry = load_geometry_cache(
        ctx.out_dir / RHYTHM_GEOMETRY, ctx.sha, ctx.skeleton.timeSignatures, ctx.pageset)
    missing = [measure for measure in suspects if measure not in geometry]
    if missing:
        geometry.update(geometry_by_measure(
            ctx.pageset, ctx.images, ctx.skeleton.timeSignatures, missing))
        save_geometry_cache(
            ctx.out_dir / RHYTHM_GEOMETRY, ctx.sha, ctx.skeleton.timeSignatures,
            ctx.pageset, geometry)
    reads, info = merge_reads(
        ctx.reads, ctx.skeleton, geometry, suspects=suspects,
        tab=tab, tasks=ctx.tasks, tuning=ctx.skeleton.tuning,
    )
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


def _task_indexes(tasks) -> set[int]:
    """裁片任务覆盖的小节号（多小节休止的显示小节不在任务里）。"""
    return {int(box.index) for task in tasks for box in task.measures}


def relations_for_judgements(ctx: RunContext) -> list[dict] | None:
    """class-5 结构图的 `judgements.relations[]`；没接线（class-3）返回 None → 不写字段。

    空的 relations（图建了但一条边都没有）也回 None：不给旧消费者加空字段的惊喜。
    """
    graphs = getattr(ctx, "structure_graphs", None)
    if not graphs:
        return None
    rows: list[dict] = []
    for graph in graphs:
        rows.extend(graph.judgement_edges())
    return rows or None


def _read_evidence_judgement(ctx: RunContext) -> dict | None:
    """class-5 的 `judgements.readEvidence`（missing_head 审核位）；class-3/未接线不写。"""
    if int(ctx.args.input_class) != CLASS5:
        return None
    return evidence_payload(getattr(ctx, "read_evidence", None))


def _read_parse_judgement(ctx: RunContext) -> dict | None:
    """class-5 的 `judgements.readParse`：read 阶段合并决策统计 + abstain 小节原因。

    class-3（或 class-5 没跑合并）返回 None → 不写字段。只追加判定证据，
    不改 A1–A9 语义与排序（`ctx.reads` 已经在 read 阶段定稿）。
    """
    if int(ctx.args.input_class) != CLASS5:
        return None
    summary = getattr(ctx, "parse_summary", None)
    if not summary:
        return None
    abstains = {
        str(int(measure)): str(reason)
        for measure, reason in getattr(ctx, "parse_abstains", {}).items()
    }
    return {**summary, "abstains": abstains}


def tab_facts_for_verify(ctx: RunContext):
    """优先复用 read 阶段 pass2 的 TabFacts；读数被复读/模型改过时重算。

    机器标签（A8/A8b 的几何侧）不吃模型种子，所以任务覆盖小节的读数不变时，
    pass2 的结果对 verify 完全等价；多小节休止补出来的读数不在任务里，不参与比较。
    """
    cached = ctx.tab_facts
    if cached is not None:
        indexes = _task_indexes(ctx.tasks)
        used = sorted(
            (read for read in ctx.reads if read.index in indexes), key=lambda read: read.index
        )
        if used == ctx.tab_facts_reads:
            return cached
    return collect_tab_facts(ctx.tasks, ctx.pageset, ctx.reads, images=ctx.crop_images or None)


def stage_verify(ctx: RunContext) -> None:
    start = ctx.stage_begin("verify")
    tab = tab_facts_for_verify(ctx)
    alarms = check_all(
        ctx.reads,
        ctx.skeleton,
        glyph_facts=tab.facts if tab is not None else None,
        digit_counts=tab.counts if tab is not None else None,
    )
    correction_info = {"candidates": 0, "adopted": 0, "rejected": 0, "calls": 0,
                       "cached": 0, "accepted": [], "skipped": [], "error": None}
    # A1 失败的小节先用机器节奏兜底（R-21/AD-09）；采纳过就重算报警，
    # 让被兜底的 A1 离开报警清单（记录在 rhythmSecondOpinion）。
    rhythm_info = _apply_rhythm_second_opinion(ctx, tab)
    if rhythm_info["adopted"]:
        alarms = check_all(
            ctx.reads,
            ctx.skeleton,
            glyph_facts=tab.facts if tab is not None else None,
            digit_counts=tab.counts if tab is not None else None,
        )
    # 整合纠错（T6）：只把机器候选与证据发给模型，收到受限 corrections[]；
    # 采纳前过机器不变量（tick 和 / 块数同弦 / tie 配对），不通过就整组拒绝、原读保留。
    ctx.reads, tab, alarms, correction_info = integrate_corrections(ctx, tab, alarms)
    # 五线谱几何音高只作 A2 的独立对账证据：不采纳、不写 IR、不进报警（SP-07）。
    pitch_info = staff_pitch_evidence(
        ctx.reads, ctx.skeleton, ctx.pageset, ctx.images, alarms)
    judgements = {
        "alarms": [alarm.as_dict() for alarm in alarms],
        "tabSuspects": tab.suspects if tab is not None else [],
        "reread": {"candidates": 0, "adopted": 0, "rejected": 0, "calls": 0, "cached": 0},
        "rhythmSecondOpinion": rhythm_info,
        "alarmReread": {"candidates": 0, "adopted": 0, "rejected": 0,
                        "calls": 0, "cached": 0, "accepted": [], "skipped": []},
        "correction": correction_info,
        "staffPitch": pitch_info,
        "readMode": getattr(ctx, "read_mode", None),
    }
    # P1 关系证据落点：只有 class-5 接线时才有 relations（class-3 不写该字段）。
    relations = relations_for_judgements(ctx)
    if relations is not None:
        judgements["relations"] = relations
    # P3a 解析证据落点：class-5 才写 readParse（class-3 不写该字段）。
    read_parse = _read_parse_judgement(ctx)
    if read_parse is not None:
        judgements["readParse"] = read_parse
    # P4 证据图审核位落点：class-5 才写 readEvidence（class-3 不写该字段）。
    read_evidence = _read_evidence_judgement(ctx)
    if read_evidence is not None:
        judgements["readEvidence"] = read_evidence
    write_json(ctx.out_dir / "judgements.json", judgements)
    ctx.reporter.emit("verify", "verify.done", alarms=len(alarms),
                      rereadAdopted=0,
                      alarmRereadAdopted=0,
                      correctionAdopted=correction_info["adopted"],
                      correctionRejected=correction_info["rejected"],
                      staffPitchDisagree=pitch_info["disagree"])
    ctx.stage_end("verify", start, alarms=len(alarms))
    # TAB 值以机器读为准：装配前用机器模板值覆盖 fret/digit/pitch
    # （abstain/闷音/块数不符时保留模型值）。
    if tab is not None:
        ctx.reads = apply_machine_values(ctx.reads, tab, ctx.skeleton.tuning)
    # 所有覆盖（复读/二次意见/机器值）之后全曲只做一次最终化：去重、unreadable 隔离、
    # 跨小节 tie 重链与双向校验；报告由这里变成事件，score 层保持纯函数。
    ctx.reads, report = finalize_notes(
        ctx.reads, ctx.skeleton,
        unreadable=getattr(ctx, "unreadable_measures", frozenset()),
    )
    if report.duplicates:
        ctx.reporter.emit("verify", "read.duplicates", dropped=report.duplicates)
    if report.tieBroken:
        ctx.reporter.emit("verify", "finalize.tieBroken", level="warn",
                          count=len(report.tieBroken), broken=list(report.tieBroken))
    ctx.alarms = alarms
