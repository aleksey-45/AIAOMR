"""骨架读取（规格 §2.2）：分级用全局参数，缺项兜底并记来源。

S-01：骨架必须由视觉调用产出；P0–P3 缺项按兜底值补，**禁止**因缺项失败。
S-04/S-05：拍号/调号是事件列表，续行系统没印时**继承**上一值，"没印"不等于"变化"。

模型访问在 L2（`measure/global_facts.py`，§2.0 LAY-04）：这里只负责"拿到事实之后怎么用"
——分级、兜底、跨系统变化事件。本模块**禁止** import `providers/`，换模型时 L3 不改。
"""

from __future__ import annotations

from pathlib import Path

from ...kernel.config import Config
from ...kernel.contracts import Crop, MultiRestSection, Skeleton
from ...kernel.ir import KeySignature, SkeletonProvenance, Tempo, TimeSignature
from ...measure.global_facts import HeaderFacts, normalize_key, read_header_facts

# 标准调弦：4/5/6 弦，MIDI，低音弦在前。
_STANDARD_TUNING = {4: [28, 33, 38, 43], 5: [23, 28, 33, 38, 43], 6: [23, 28, 33, 38, 43, 48]}


def default_skeleton(
    title: str,
    string_count: int = 4,
    default_key: str = "CMajor",
    default_tempo: int = 120,
) -> Skeleton:
    return Skeleton(
        timeSignatures=[],
        keySignatures=[KeySignature(measure=1, key=default_key)],
        tempos=[Tempo(measure=1, bpm=default_tempo)],
        tuning=list(_STANDARD_TUNING.get(string_count, _STANDARD_TUNING[4])),
        stringCount=string_count,
        title=title,
        artist="",
        clefTranspose=-12,
        fretCount=24,
        provenance=SkeletonProvenance(
            timeSignatures="defaulted",
            tuning="derived",
            keySignatures="defaulted",
            tempos="defaulted",
            title="filename",
            artist="empty",
        ),
    )


def _fill_initial(skel: Skeleton, facts: HeaderFacts, cfg: Config) -> Skeleton:
    """把首页读到的东西填进骨架；缺项按 §2.2.1 兜底。"""
    tuning = facts.tuning
    if tuning and 4 <= len(tuning) <= 6 and all(
        later > earlier for earlier, later in zip(tuning, tuning[1:])
    ):
        skel.tuning = list(tuning)
        skel.stringCount = len(tuning)
        skel.provenance.tuning = "read"
    elif facts.stringCount and facts.stringCount in _STANDARD_TUNING:
        skel.stringCount = facts.stringCount
        skel.tuning = list(_STANDARD_TUNING[facts.stringCount])
        skel.provenance.tuning = "derived"

    signature = facts.timeSignature
    if signature and isinstance(signature, dict):
        beats = int(signature.get("beats", 0) or 0)
        beat_type = int(signature.get("beatType", 0) or 0)
        if beats > 0 and beat_type > 0:
            skel.timeSignatures = [TimeSignature(measure=1, beats=beats, beatType=beat_type)]
            skel.provenance.timeSignatures = "read"

    if facts.keySignature:
        key = normalize_key(facts.keySignature)
        skel.keySignatures = [KeySignature(measure=1, key=key)]
        skel.provenance.keySignatures = "read"

    if facts.tempo:
        skel.tempos = [Tempo(measure=1, bpm=int(facts.tempo))]
        skel.provenance.tempos = "read"

    if facts.title and facts.title.strip():
        skel.title = facts.title.strip()
        skel.provenance.title = "read"
    if facts.artist and facts.artist.strip():
        skel.artist = facts.artist.strip()
        skel.provenance.artist = "read"
    return skel


def apply_ts_inference(skel: Skeleton, bar_durations: list[int], min_measures: int = 3) -> Skeleton:
    """拍号读不出来时，用各小节时值的众数回填，来源标 `inferred`（§2.2.1 P0）。"""
    if skel.provenance.timeSignatures == "read":
        return skel
    durations = [value for value in bar_durations if value > 0]
    if len(durations) < min_measures:
        return skel
    values, _counts = _mode(durations)
    if values is None:
        return skel
    if values not in (2, 3, 4, 5, 6, 7, 8, 9, 12):
        return skel
    skel.timeSignatures = [TimeSignature(measure=1, beats=values, beatType=4)]
    skel.provenance.timeSignatures = "inferred"
    return skel


def _bar_dropped(bar, reason: str, **extra) -> dict:
    """越界结构条：记下模型给的行/小节/条数与被丢弃的原因（只做审计，不改结果）。"""
    return {"row": bar.row, "measure": bar.measure, "count": bar.count,
            "reason": reason, **extra}


def apply_structure(
    skel: Skeleton,
    bars: list[tuple[int, object]],
    pageset,
    emit=None,
) -> Skeleton:
    """把结构读到的（页号, 行号, 行内小节号, 条数）映射成全局显示小节。

    这里只做映射与越界过滤；"哪些小节是多小节休止"由骨架阶段的模型判定，
    读小节时 score 直接跳过这些显示小节（RD-12）。越界条不再静默丢弃：有 `emit`
    时记 `skeleton.structure.dropped` 警告（补格前后行内格数变化要看得到）。
    """
    sections: dict[int, MultiRestSection] = {}
    dropped: list[dict] = []
    for page_number, bar in bars:
        if not 1 <= page_number <= len(pageset.pages):
            dropped.append(_bar_dropped(bar, "page_out_of_range", pages=len(pageset.pages)))
            continue
        page = pageset.pages[page_number - 1]
        systems = [system for system in page.systems if system.measures]
        if not 1 <= bar.row <= len(systems):
            dropped.append(_bar_dropped(bar, "row_out_of_range", rows=len(systems)))
            continue
        system = systems[bar.row - 1]
        if not 1 <= bar.measure <= len(system.measures):
            dropped.append(_bar_dropped(
                bar, "measure_out_of_range", measures=len(system.measures)))
            continue
        measure = system.measures[bar.measure - 1].index
        if measure not in sections:
            sections[measure] = MultiRestSection(
                page=page_number,
                system=system.id,
                measure=measure,
                count=bar.count,
            )
    if dropped and emit is not None:
        emit("skeleton", "skeleton.structure.dropped", level="warn", bars=dropped)
    skel.multiRest = [sections[key] for key in sorted(sections)]
    return skel


def apply_header(skel: Skeleton, facts: HeaderFacts, measure: int) -> Skeleton:
    """某个系统头部读到的变化点；没印的项是 null，继承上一值，不生成变化事件（S-05）。"""
    signature = facts.timeSignature
    if signature and isinstance(signature, dict):
        beats = int(signature.get("beats", 0) or 0)
        beat_type = int(signature.get("beatType", 0) or 0)
        if beats > 0 and beat_type > 0:
            last = skel.timeSignatures[-1] if skel.timeSignatures else None
            if last is None or (last.beats, last.beatType) != (beats, beat_type):
                skel.timeSignatures.append(
                    TimeSignature(measure=measure, beats=beats, beatType=beat_type)
                )
    if facts.keySignature:
        key = normalize_key(facts.keySignature)
        last = skel.keySignatures[-1] if skel.keySignatures else None
        if last is None or last.key != key:
            skel.keySignatures.append(KeySignature(measure=measure, key=key))
    if facts.tempo:
        last = skel.tempos[-1] if skel.tempos else None
        if last is None or last.bpm != facts.tempo:
            skel.tempos.append(Tempo(measure=measure, bpm=int(facts.tempo)))
    return skel


def read_skeleton(
    header_crop: Crop,
    provider,
    cfg: Config,
    emit=None,
    hints: dict | None = None,
    on_usage=None,
) -> Skeleton:
    """读首页头部：拍号、调号、调弦、弦数、速度、曲名、作者。

    视觉调用委托给 L2（`read_header_facts`）；这里只做兜底与事件（S-01）。
    `on_usage` 用来把这次调用的 usage 交给编排层记账（骨架调用也进预算闸）。
    """
    hints = hints or {}
    path = Path(header_crop.path)
    title = hints.get("title") or (path.stem if cfg.skeleton.title_from_filename else "")
    skeleton = default_skeleton(
        title,
        int(hints.get("stringCount", 4)),
        default_key=cfg.skeleton.default_key,
        default_tempo=cfg.skeleton.default_tempo,
    )

    call_id = hints.get("callId", "skeleton")
    if emit is not None:
        emit("skeleton", "skeleton.started", callId=call_id)
    facts, error, usage = read_header_facts(
        header_crop,
        provider,
        call_id=call_id,
        page=int(hints.get("page", 1)),
        string_count=int(hints.get("stringCount", 4)),
    )
    if on_usage is not None and usage:
        on_usage(usage)
    if facts is None:
        # S-01：失败不阻断，按兜底值继续；错误留给上层记事件
        if emit is not None:
            emit("skeleton", "skeleton.failed", error=(error or "")[:300])
        return skeleton

    skeleton = _fill_initial(skeleton, facts, cfg)
    if emit is not None:
        emit("skeleton", "skeleton.done", title=skeleton.title)
    return skeleton


def _mode(values: list[int]) -> tuple[int | None, int]:
    counts: dict[int, int] = {}
    for value in values:
        counts[value] = counts.get(value, 0) + 1
    if not counts:
        return None, 0
    best = max(counts.items(), key=lambda item: item[1])
    return best[0], best[1]
