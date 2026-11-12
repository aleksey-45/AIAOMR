"""class-5 读数合并（C1b + P3a + P3b-lite）：语义硬约束过滤 + 有序候选 + 结构分裁决。

class-3 不走这里：调用方只在 `input_class == 5` 时使用；其它输入继续 `merge_suspicious`。
口径（spec-structural-scoring §2.1/§3/§6，plan P3a + P3b-lite）：
- 几何可疑原因 ⊆ `block_abstain`/`onset_beat_mismatch` → 先用模型读数的弦/品值补几何骨架，
  再校验几何候选（补值只换值，不动时值/tie 结构）；
- 逐小节调用 `select_parse_ranked`：语义硬约束（拍和/空拍/休止带音/TAB 攻击数/tie 连续/
  缺 head 锚定）先过滤；几何与模型都通过时按锚定状态与结构一致性分排序裁决（外观分只
  tie-break；跨源平局沿用 P3a"几何主判"，同源近平局 abstain）；
- 都不过或无法锚定 → 该小节 abstain（`unreadable=True`、空 beats，装配成休止小节；
  不补音符/休止），reason 走闭集；
- info 保留旧键（kept/filled/fallback/no_model），新增 acceptedGeometry/acceptedModel/
  abstained/reasons（abstain 原因分布，供 `read.parse` 事件与 `judgements.readParse`）。
"""

from __future__ import annotations

from collections.abc import Mapping

from ..kernel.contracts import MeasureRead
from ..kernel.ir import Beat, Note, TimeSignature
from .structure.rhythm_parse import (
    ACCEPTED_GEOMETRY,
    ACCEPTED_MODEL,
    VIOLATIONS,
    select_parse_ranked,
)
from .structure.structural_score import ReadContext
from .verify.invariants import effective_ts, expected_ticks
from .verify.onset_anchor import onsets_of_blocks

#: 这些可疑原因只影响"块的弦/品值"，不动时值骨架，可保留几何并补块。
_MERGEABLE_REASONS = frozenset({"block_abstain", "onset_beat_mismatch"})


def enabled(input_class: int) -> bool:
    """class-5 专用；class-3 及别类继续走旧 `merge_suspicious`（字节级不变）。"""
    return int(input_class) == 5


def _expected_ticks_of(
    time_signatures: list[TimeSignature] | None, measure: int,
) -> int | None:
    """该小节生效拍号的 tick 和；没有拍号信息时返回 None（跳过拍和校验）。"""
    signature = effective_ts(list(time_signatures or ()), measure)
    return None if signature is None else expected_ticks(signature)


def _tab_blocks_of(tab_blocks: dict[int, int] | None, measure: int) -> int | None:
    """该小节的 TAB 攻击 onset 数；None 表示整份 TAB 无信息。"""
    if tab_blocks is None:
        return None
    return tab_blocks.get(int(measure))


def _apply_values(target: Beat, source: Beat) -> bool:
    """把模型拍的弦/品值换到几何拍上；保留几何的 tie 结构。"""
    if not source.notes or all(note.digit is None for note in source.notes):
        return False
    ties = [(note.tie, note.tieFromPrevious) for note in target.notes]
    target.notes = [
        Note(
            string=note.string, fret=note.fret,
            tie=ties[position][0] if position < len(ties) else note.tie,
            tieFromPrevious=(ties[position][1] if position < len(ties)
                             else note.tieFromPrevious),
            digit=note.digit, techniques=list(note.techniques),
            pitch=note.pitch, pitchClaim=note.pitchClaim,
        )
        for position, note in enumerate(source.notes)
    ]
    return True


def _silent_tie(beat: Beat) -> bool:
    return any(note.tieFromPrevious for note in beat.notes)


def _fill_from_model(geometry: MeasureRead, model: MeasureRead) -> int:
    """把模型音符按拍序填进几何的时值/连音骨架；只换弦/品，不换时间结构。

    - 模型音符拍数 ≥ 几何非休止拍数：按整段拍序逐拍换值（模型也会给静默连音后半读数）；
    - 模型漏读静默后半：跳过几何静默拍，按发声拍依次消费模型音符拍。
    返回填补/换值的拍数；静默 tie 后半由 `_refresh_silent_ties` 从前一拍复制。
    """
    sounding = [beat for beat in geometry.beats if not beat.rest]
    model_notes = [beat for beat in model.beats if not beat.rest and beat.notes]
    if not model_notes:
        return 0
    filled = 0
    if len(model_notes) >= len(sounding):
        for target, source in zip(sounding, model_notes):
            if _apply_values(target, source):
                filled += 1
        _refresh_silent_ties(geometry)
        return filled
    cursor = 0
    for target in sounding:
        if _silent_tie(target):
            continue
        if cursor >= len(model_notes):
            break
        if _apply_values(target, model_notes[cursor]):
            filled += 1
            cursor += 1
    _refresh_silent_ties(geometry)
    return filled


def _refresh_silent_ties(geometry: MeasureRead) -> None:
    """静默连音后半没有自己的块：块值被模型改写后，复制前一拍的新值。"""
    previous: list[Note] | None = None
    for beat in geometry.beats:
        if beat.rest:
            previous = None
            continue
        if _silent_tie(beat) and previous:
            beat.notes = [
                note.model_copy(update={
                    "tieFromPrevious": True, "tie": False, "digit": None,
                    "techniques": [],
                })
                for note in previous
            ]
        previous = beat.notes


def _abstain_codes(evidence: tuple[str, ...]) -> list[str]:
    """abstain evidence 里的违反码（`<source>:<code>`；只有闭集里的码计数）。"""
    codes = []
    for item in evidence:
        _source, _sep, code = item.partition(":")
        if code in VIOLATIONS and code not in codes:
            codes.append(code)
    return codes


def _record_reasons(info: dict, evidence: tuple[str, ...]) -> None:
    for code in _abstain_codes(evidence):
        info["reasons"][code] = int(info["reasons"].get(code, 0)) + 1


def tab_attack_onset_xs(tab, tasks: list) -> dict[int, tuple[float, ...]] | None:
    """TAB 攻击 onset 的页面 x：非 tied 块按 x 聚类（P3a 硬约束口径，不数 raw 块数）。

    括号连音块（`tied=True`）是"不重新弹"，不算攻击；同一 x 的多弦块是和弦、算一个 onset。
    花火 display 5（4 块/3 攻击）与雨爱 display 82/84（1 块/0 攻击）是必须排除 raw len 的
    真实反例；`tab` 缺失返回 None（无信息，不校验）。
    """
    if tab is None or not getattr(tab, "blocks_by_measure", None):
        return None
    onsets: dict[int, tuple[float, ...]] = {}
    for task in tasks:
        deg = float(task.crop.deg)
        for box in task.measures:
            index = int(box.index)
            blocks = [block for block in tab.blocks_by_measure.get(index, [])
                      if not block.get("tied")]
            found = onsets_of_blocks({index: blocks}, deg) if blocks else []
            onsets[index] = tuple(float(onset.x) for onset in found)
    return onsets


def tab_attack_onsets(tab, tasks: list) -> dict[int, int] | None:
    """TAB 攻击 onset 数（由 `tab_attack_onset_xs` 派生）。"""
    xs = tab_attack_onset_xs(tab, tasks)
    if xs is None:
        return None
    return {index: len(values) for index, values in xs.items()}


def parse_contexts(
    geometry, tasks: list, onset_xs: dict[int, tuple[float, ...]] | None,
) -> dict[int, ReadContext] | None:
    """class-5 决策层旁路证据：逐拍 x、rhythm evidence token、TAB 攻击 onset x、格距。

    只用于结构分与"onset 间距自洽"软约束，不写 kernel/IR；class-3 不调用。
    """
    beat_xs = getattr(geometry, "beat_xs", None) or {}
    tokens = getattr(geometry, "tokens", None) or {}
    if not beat_xs:
        return None
    deg_of = {
        int(box.index): float(task.crop.deg)
        for task in tasks for box in task.measures
    }
    contexts: dict[int, ReadContext] = {}
    for index, xs in beat_xs.items():
        index = int(index)
        contexts[index] = ReadContext(
            beat_xs=tuple(xs),
            tokens=tokens.get(index),
            tab_onsets_x=(onset_xs or {}).get(index),
            deg=deg_of.get(index),
        )
    return contexts or None


def parse_payload(class5_info: dict, total: int) -> dict:
    """`read.parse` 事件的 data：决策计数 + abstain 原因分布 + coverage。"""
    accepted = (len(class5_info["acceptedGeometry"])
                + len(class5_info["acceptedModel"]))
    return {
        "version": 1,
        "counts": {
            "acceptedGeometry": len(class5_info["acceptedGeometry"]),
            "acceptedModel": len(class5_info["acceptedModel"]),
            "abstained": len(class5_info["abstained"]),
        },
        "reasons": dict(class5_info["reasons"]),
        "coverage": round(accepted / total, 4) if total else 0.0,
        "measures": total,
    }


def merge_class5_stage(
    input_class: int,
    reads: list[MeasureRead],
    suspicious: dict[int, list[str]],
    model_reads: dict[int, MeasureRead],
    *,
    time_signatures: list[TimeSignature] | None = None,
    tab_blocks: dict[int, int] | None = None,
    geometry_evidence: Mapping[int, ReadContext] | None = None,
) -> tuple[list[MeasureRead] | None, dict | None]:
    """stage_read 入口：class-3 返回 `(None, None)`（调用方继续旧 `merge_suspicious`）。

    `time_signatures`：骨架拍号表（拍和硬约束）；`tab_blocks`：每小节 TAB 攻击 onset 数
    （`tab_blocks=0/None` 视为无信息不校验）；`geometry_evidence`：P3b-plumb 旁路证据
    （逐拍 x / rhythm evidence token / TAB 攻击 onset x / 格距），不进 kernel/IR。
    """
    if not enabled(input_class):
        return None, None
    merged, info = merge_class5_reads(
        reads, suspicious, model_reads,
        time_signatures=time_signatures, tab_blocks=tab_blocks,
        geometry_evidence=geometry_evidence)
    payload = {
        "kept": len(info["kept"]), "filled": info["filled"],
        "fallback": info["fallback"], "no_model": info["no_model"],
        "acceptedGeometry": info["acceptedGeometry"],
        "acceptedModel": info["acceptedModel"],
        "abstained": info["abstained"], "reasons": info["reasons"],
    }
    return merged, payload


def merge_class5_reads(
    reads: list[MeasureRead],
    suspicious: dict[int, list[str]],
    model_reads: dict[int, MeasureRead],
    *,
    time_signatures: list[TimeSignature] | None = None,
    tab_blocks: dict[int, int] | None = None,
    geometry_evidence: Mapping[int, ReadContext] | None = None,
) -> tuple[list[MeasureRead], dict]:
    """返回 `(合并后读数, 追溯信息)`；只给 class-5 调用（abstain 小节写成 unreadable）。"""
    merged: list[MeasureRead] = []
    info: dict = {
        "kept": [], "filled": [], "fallback": [], "no_model": [],
        "acceptedGeometry": [], "acceptedModel": [], "abstained": [], "reasons": {},
    }
    geometry_table = {int(read.index): read for read in reads}
    model_table = {int(index): read for index, read in model_reads.items()}
    # 先做全部 fill（值补进几何骨架），再做逐小节裁决：tie 邻居校验看到的是补全后的读数。
    fills: dict[int, int] = {}
    for read in reads:
        index = int(read.index)
        model = model_reads.get(index)
        reasons = set(suspicious.get(index, []))
        if model is not None and reasons and reasons <= _MERGEABLE_REASONS:
            fills[index] = _fill_from_model(read, model)
    for read in reads:
        index = int(read.index)
        model = model_reads.get(index)
        expected = _expected_ticks_of(time_signatures, index)
        filled = fills.get(index, 0)
        if model is None:
            info["no_model"].append(index)
        base = (geometry_evidence or {}).get(index)
        geometry_context = ReadContext(
            previous=geometry_table.get(index - 1),
            following=geometry_table.get(index + 1),
            previous_known=index > 1,
            beat_xs=None if base is None else base.beat_xs,
            tokens=None if base is None else base.tokens,
            tab_onsets_x=None if base is None else base.tab_onsets_x,
            deg=None if base is None else base.deg,
            appearance_score=0.0 if base is None else base.appearance_score,
        )
        model_context = ReadContext(
            previous=model_table.get(index - 1),
            following=model_table.get(index + 1),
            previous_known=index > 1,
        )
        parse = select_parse_ranked(
            index, read, model, expected,
            tab_blocks=_tab_blocks_of(tab_blocks, index),
            geometry_context=geometry_context,
            model_context=model_context,
        )
        if parse.decision == ACCEPTED_GEOMETRY:
            merged.append(read)
            info["acceptedGeometry"].append(index)
            if filled:
                info["filled"].append({"measure": index, "beats": filled})
            else:
                info["kept"].append(index)
            continue
        if parse.decision == ACCEPTED_MODEL:
            merged.append(model)
            info["fallback"].append(index)
            info["acceptedModel"].append(index)
            continue
        # 无解：如实弃权。空读数 + unreadable 沿用既有装配语义（写成休止小节）。
        merged.append(MeasureRead(index=index, beats=[], unreadable=True))
        info["abstained"].append({
            "measure": index,
            "reason": parse.reason,
            "evidence": list(parse.evidence),
            "structuralScore": parse.structural_score,
            "margin": parse.margin,
        })
        _record_reasons(info, parse.evidence)
    merged.sort(key=lambda read: read.index)
    return merged, info
