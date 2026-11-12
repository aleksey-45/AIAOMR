"""class-5 读数合并（C1b + P3a）：几何优先 + 硬约束校验 + 受约束模型兜底，无解 abstain。

class-3 不走这里：调用方只在 `input_class == 5` 时使用；其它输入继续 `merge_suspicious`。
口径（spec-structural-scoring §2.1/§3/§6，plan P3a）：
- 几何可疑原因 ⊆ `block_abstain`/`onset_beat_mismatch` → 先用模型读数的弦/品值补几何骨架，
  再校验几何候选（补值只换值，不动时值/tie 结构）；
- 逐小节调用 `select_parse`：几何通过硬约束 → 几何（即使模型也自洽）；几何不通过/缺失而
  模型通过 → 模型；两者都不通过 → 该小节 abstain（`unreadable=True`、空 beats，装配成
  休止小节；不补音符/休止）；
- info 保留旧键（kept/filled/fallback/no_model），新增 acceptedGeometry/acceptedModel/
  abstained/reasons（abstain 原因分布，供 `read.parse` 事件与 `judgements.readParse`）。
"""

from __future__ import annotations

from ..kernel.contracts import MeasureRead
from ..kernel.ir import Beat, Note, TimeSignature
from .structure.rhythm_parse import (
    ACCEPTED_GEOMETRY,
    ACCEPTED_MODEL,
    select_parse,
)
from .verify.invariants import effective_ts, expected_ticks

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
    """abstain evidence 里的违反码（`<source>:<code>`；missing/valid 不是违反码）。"""
    codes = []
    for item in evidence:
        _source, _sep, code = item.partition(":")
        if code and code not in ("missing", "valid") and code not in codes:
            codes.append(code)
    return codes


def _record_reasons(info: dict, evidence: tuple[str, ...]) -> None:
    for code in _abstain_codes(evidence):
        info["reasons"][code] = int(info["reasons"].get(code, 0)) + 1


def merge_class5_stage(
    input_class: int,
    reads: list[MeasureRead],
    suspicious: dict[int, list[str]],
    model_reads: dict[int, MeasureRead],
    *,
    time_signatures: list[TimeSignature] | None = None,
    tab_blocks: dict[int, int] | None = None,
) -> tuple[list[MeasureRead] | None, dict | None]:
    """stage_read 入口：class-3 返回 `(None, None)`（调用方继续旧 `merge_suspicious`）。

    `time_signatures`：骨架拍号表（拍和硬约束）；`tab_blocks`：每小节 TAB 攻击 onset 数
    （`tab_blocks=0/None` 视为无信息不校验）。
    """
    if not enabled(input_class):
        return None, None
    merged, info = merge_class5_reads(
        reads, suspicious, model_reads,
        time_signatures=time_signatures, tab_blocks=tab_blocks)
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
) -> tuple[list[MeasureRead], dict]:
    """返回 `(合并后读数, 追溯信息)`；只给 class-5 调用（abstain 小节写成 unreadable）。"""
    merged: list[MeasureRead] = []
    info: dict = {
        "kept": [], "filled": [], "fallback": [], "no_model": [],
        "acceptedGeometry": [], "acceptedModel": [], "abstained": [], "reasons": {},
    }
    for read in reads:
        index = int(read.index)
        model = model_reads.get(index)
        reasons = set(suspicious.get(index, []))
        expected = _expected_ticks_of(time_signatures, index)
        filled = 0
        if model is None:
            info["no_model"].append(index)
        elif reasons and reasons <= _MERGEABLE_REASONS:
            filled = _fill_from_model(read, model)
        parse = select_parse(
            index, read, model, expected, tab_blocks=_tab_blocks_of(tab_blocks, index))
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
        })
        _record_reasons(info, parse.evidence)
    merged.sort(key=lambda read: read.index)
    return merged, info
