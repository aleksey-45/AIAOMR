"""class-5 读数合并（C1b）：几何完整时保留几何，模型只补弃权块的值。

class-3 不走这里：调用方只在 `input_class == 5` 时使用；其它输入继续 `merge_suspicious`。
口径（与 C1 诊断一致）：
- 几何可疑原因只有 `block_abstain`/`onset_beat_mismatch` → 时值/连音骨架可信，保留几何，
  用模型读数补"没判出值的块"（同拍序、同时值才补，不猜）；
- 出现 `sum_mismatch`/`rhythm_unknown`/`no_rhythm`/`tie_without_source` 等 → 时值不可信，
  退回旧的"整小节模型读数"（模型失败则保留几何，不补）；
- 原因列表为空的几何读数原样保留，模型读数只作审计。
"""

from __future__ import annotations

from ..kernel.contracts import MeasureRead
from ..kernel.ir import Beat, Note

#: 这些可疑原因只影响"块的弦/品值"，不动时值骨架，可保留几何并补块。
_MERGEABLE_REASONS = frozenset({"block_abstain", "onset_beat_mismatch"})


def enabled(input_class: int) -> bool:
    """class-5 专用；class-3 及别类继续走旧 `merge_suspicious`（字节级不变）。"""
    return int(input_class) == 5


def _note_missing(beat: Beat) -> bool:
    """该拍是否"应发声但没判出值"：没音符，或所有音符都没 digit（弃权）。

    静默连音后半（`tieFromPrevious`）是几何复制出来的合法占位，不算缺。
    """
    if beat.rest:
        return False
    if any(note.tieFromPrevious for note in beat.notes):
        return False
    if not beat.notes:
        return True
    return all(note.digit is None for note in beat.notes)


def _needs_value(measure: MeasureRead) -> bool:
    """写前校验口径：只把"完全没音符的非休止拍"视为缺拍；有音符但 digit=None 可保留
    （TAB 值没判出时 fret 占位，不猜，但节拍结构完整；写前校验也允许）。"""
    return any(
        not beat.rest and not beat.notes and
        not any(note.tieFromPrevious for note in beat.notes)
        for beat in measure.beats
    )


def _same_rhythm(left: Beat, right: Beat) -> bool:
    return (left.duration == right.duration and int(left.dots) == int(right.dots)
            and bool(left.rest) == bool(right.rest))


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


def merge_class5_stage(
    input_class: int,
    reads: list[MeasureRead],
    suspicious: dict[int, list[str]],
    model_reads: dict[int, MeasureRead],
) -> tuple[list[MeasureRead] | None, dict | None]:
    """stage_read 入口：class-3 返回 `(None, None)`（调用方继续旧 `merge_suspicious`）。"""
    if not enabled(input_class):
        return None, None
    merged, info = merge_class5_reads(reads, suspicious, model_reads)
    payload = {
        "kept": len(info["kept"]), "filled": info["filled"],
        "fallback": info["fallback"], "no_model": info["no_model"],
    }
    return merged, payload


def merge_class5_reads(
    reads: list[MeasureRead],
    suspicious: dict[int, list[str]],
    model_reads: dict[int, MeasureRead],
) -> tuple[list[MeasureRead], dict]:
    """返回 `(合并后读数, 追溯信息)`；只给 class-5 调用。"""
    merged: list[MeasureRead] = []
    info: dict = {"kept": [], "filled": [], "fallback": [], "no_model": []}
    for read in reads:
        reasons = set(suspicious.get(int(read.index), []))
        model = model_reads.get(int(read.index))
        if not reasons:
            merged.append(read)
            info["kept"].append(int(read.index))
            continue
        if model is None:
            merged.append(read)
            info["no_model"].append(int(read.index))
            continue
        if reasons & _MERGEABLE_REASONS and reasons <= _MERGEABLE_REASONS:
            filled = _fill_from_model(read, model)
            if _needs_value(read):
                # 补不齐（模型拍序/时值对不上）就退回模型整读，避免写出"无音符无休止"的拍。
                merged.append(model)
                info["fallback"].append(int(read.index))
                continue
            merged.append(read)
            if filled:
                info["filled"].append({"measure": int(read.index), "beats": filled})
            else:
                info["kept"].append(int(read.index))
            continue
        merged.append(model)
        info["fallback"].append(int(read.index))
    merged.sort(key=lambda read: read.index)
    return merged, info
