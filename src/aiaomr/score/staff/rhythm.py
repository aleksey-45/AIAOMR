"""音符级节奏组装：小节归属 + 符号证据 + 时值（§2.11 SP-09..SP-11）；判不准 abstain 不猜。

候选生成在 `locate/staff/`、时值换算在 `duration.py`、数据结构在 `rhythm_types.py`。
"""

from __future__ import annotations

from collections.abc import Sequence

import numpy as np

from ...kernel.contracts import System
from ...kernel.ir import TimeSignature
from ..locate.staff.beams import find_beams, incident_counts
from ..locate.staff.dots import find_dots
from ..locate.staff.flags import (
    FlagMark,
    count_flag_hooks,
    find_flags,
    window_bounds,
)
from ..locate.staff.heads import NoteHead, find_noteheads
from ..locate.staff.rests import RestMark, exclusion_boxes, find_rests, settle_rests
from ..locate.staff.stems import Stem, find_stems
from ..locate.staff.ties import find_ties
from ..verify.invariants import effective_ts, expected_ticks, ticks_of_duration
from ..verify.onset_anchor import TabOnset, recover_missing_heads
from .duration import note_duration
from .rhythm_types import (
    BEAM_FLAG_CONFLICT,
    FLAG_UNKNOWN,
    HEAD_FILL_UNKNOWN,
    LEVELS_GT_3,
    MULTI_REST,
    NO_SYMBOLS,
    REST_UNKNOWN,
    STEM_MISSING,
    SUM_COMPLETE,
    SUM_MULTI_REST,
    SUM_NO_SYMBOLS,
    SUM_NO_TIME_SIGNATURE,
    SUM_OVERFILLED,
    SUM_SYMBOLS_UNKNOWN,
    SUM_UNDERFILLED,
    MeasureNoteSet,
    MeasureRhythm,
    RhythmBeat,
    RhythmNote,
    Symbols,
)

# 休止字形类别 → 时值名（R-19；bar 在拍序列里不产拍，单独处理）。
_REST_DURATIONS = {"rect_sits": "half", "rect_hangs": "whole", "squiggle": "quarter"}
_HOOK_DURATIONS = {1: "eighth", 2: "16th", 3: "32nd"}


def _infer_deg(system: System) -> float | None:
    """不传 deg 时由五条谱线反算：deg = (last - first) / 4。"""
    lines = list(system.staffLines)
    if len(lines) < 5:
        return None
    deg = (float(lines[-1]) - float(lines[0])) / 4.0
    return deg if deg > 0 else None


def _measure_of(x: float, system: System) -> int | None:
    """半开区间归属：`x0 <= x < x1`；落在所有小节框外面的候选丢掉。"""
    for box in system.measures:
        if box.x0 <= x < box.x1:
            return box.index
    return None


def _read_symbols(
    arr: np.ndarray,
    system: System,
    deg: float,
    onsets: Sequence[TabOnset] | None = None,
    supplementary: Sequence[TabOnset] = (),
    base_candidates: Sequence[object] | None = None,
) -> Symbols:
    """休止先出（rest-first）：bar/rect 类休止框从符头搜索里屏蔽，最后用符干/横梁裁决。

    `onsets`/`supplementary` 与 `read_system` 同口径（R-20，可选）：非空时先用
    `recover_missing_heads` 补回 TAB anchor 缺口，再走同一套符号链；默认不进入该路径。
    `base_candidates` 非空时跳过基础带 NCC 扫描（G3b：GPU 只替换这一段），其余闸门原样。
    """
    rests = find_rests(arr, system, deg)
    exclude = exclusion_boxes(rests)
    heads = find_noteheads(arr, system, deg, exclude=exclude,
                           base_candidates=base_candidates)
    if onsets:
        heads = recover_missing_heads(
            arr, system, deg, onsets, heads, exclude=exclude,
            supplementary=supplementary,
        ).heads
    stems = find_stems(arr, system, deg, heads)
    beams = find_beams(arr, system, deg, stems)
    incidents = incident_counts(stems, beams)
    flags = find_flags(arr, system, deg, stems, beams)
    rests = settle_rests(rests, heads, stems, beams, deg)
    return Symbols(
        heads=heads,
        rests=rests,
        stems=stems,
        beams=beams,
        incidents=incidents,
        flags=flags,
        flag_hooks=_shared_stem_flag_hooks(arr, stems, heads, flags, deg),
        tied_heads=frozenset(find_ties(arr, system, deg, heads, stems)),
    )


def _shared_stem_flag_hooks(
    arr: np.ndarray,
    stems: Sequence[Stem],
    heads: Sequence[NoteHead],
    flags: Sequence[FlagMark],
    deg: float,
) -> dict[int, int | None]:
    """符尾钩数表；共享符干的钩数在窗口跨过其它头时复核（S10 bars 73/74/77 实测）。

    `find_flags` 的旗窗口按符干长度朝符干一侧开，共享符干会被和弦中间的头污染；这里只把
    自由端到最近自带头那段交给 `count_flag_hooks` 重数：复核为 0 的丢掉，单符干用原值。
    """
    hooks: dict[int, int | None] = {mark.stem: mark.hooks for mark in flags}
    for index, stem in enumerate(stems):
        if len(stem.head_indices) < 2 or stem.direction is None:
            continue
        if hooks.get(index, 0) in (0, None):
            continue
        own = [heads[head_index] for head_index in stem.head_indices
               if 0 <= head_index < len(heads)]
        if not own:
            continue
        free = stem.top if stem.direction == "up" else stem.bottom
        nearest = min(own, key=lambda head: abs(head.y - free))
        side = abs(nearest.y - free) - nearest.height / 2.0
        if side <= 0.0:
            hooks[index] = 0
            continue
        if stem.direction == "up":
            probe = Stem(x=stem.x, top=stem.top, bottom=stem.top + side,
                         thickness=stem.thickness, direction="up",
                         head_indices=stem.head_indices)
        else:
            probe = Stem(x=stem.x, top=stem.bottom - side, bottom=stem.bottom,
                         thickness=stem.thickness, direction="down",
                         head_indices=stem.head_indices)
        bounds = window_bounds(probe, deg, arr.shape)
        if bounds is None:
            hooks[index] = None
            continue
        x_left, y_top, x_right, y_bottom = bounds
        window = arr[y_top:y_bottom, x_left:x_right]
        stem_x = int(round(probe.x)) - x_left
        clipped, _score = count_flag_hooks(window, stem_x, probe.direction, deg)
        hooks[index] = clipped
    return hooks


def _stem_index_of_head(stems: Sequence[Stem]) -> dict[int, int]:
    """符头下标 → 符干下标；共享符干的每个头都映射到同一根干（R-15 补充）。"""
    mapping: dict[int, int] = {}
    for stem_index, stem in enumerate(stems):
        for head_index in stem.head_indices:
            mapping[head_index] = stem_index
    return mapping


def _duration_of(
    head: NoteHead,
    symbols: Symbols,
    stem_index: int | None,
    dots: int,
) -> tuple[str | None, int, int, int, tuple[str, ...], str | None]:
    """一个符头的（时值, 附点, 横梁, 符尾, 证据, abstain 原因）。"""
    fill_evidence = (
        "head_unknown" if head.filled is None
        else ("head_filled" if head.filled else "head_hollow")
    )
    if head.filled is None:
        # 实心/空心判不出时，时值根本无从判起；这个原因优先于"没配到符干"。
        evidence = (fill_evidence, "stem_missing" if stem_index is None else "head_fill_unknown",
                    f"dot:{dots}")
        return None, dots, 0, 0, evidence, HEAD_FILL_UNKNOWN
    if stem_index is None:
        if head.filled is False:
            # 空心 + 无干 = whole（whole 本来就没有符干，见 duration.py 的映射表）；
            # 这里不能一律报 stem_missing，否则全音符整小节 abstain。
            return "whole", dots, 0, 0, (fill_evidence, "stem_absent", f"dot:{dots}"), None
        evidence = (fill_evidence, "stem_missing", f"dot:{dots}")
        return None, dots, 0, 0, evidence, STEM_MISSING
    beams = symbols.incidents[stem_index]
    hooks = symbols.flag_hooks.get(stem_index, 0)
    if hooks is None:
        evidence = (fill_evidence, f"beam_layers:{beams}", "flag_unknown", f"dot:{dots}")
        return None, dots, beams, 0, evidence, FLAG_UNKNOWN
    flags = int(hooks)
    evidence = (fill_evidence, f"beam_layers:{beams}", f"flag_hooks:{flags}", f"dot:{dots}")
    duration = note_duration(head.filled, True, beams, flags)
    if duration is not None:
        return duration, dots, beams, flags, evidence, None
    if head.filled is None:
        reason = HEAD_FILL_UNKNOWN
    elif beams and flags:
        reason = BEAM_FLAG_CONFLICT
    elif beams + flags > 3:
        reason = LEVELS_GT_3
    else:
        reason = STEM_MISSING
    return None, dots, beams, flags, evidence + (reason,), reason


def read_system_notes(
    arr: np.ndarray,
    system: System,
    deg: float | None = None,
    onsets: Sequence[TabOnset] | None = None,
    supplementary: Sequence[TabOnset] = (),
) -> list[MeasureNoteSet]:
    """把五线谱上的符头读成逐小节音符时值（SP-09/SP-10）；不判休止、不校验小节和。

    每个 `MeasureBox` 都交一条 `MeasureNoteSet`（空盒也交）；`onsets`/`supplementary`
    （R-20）非空时先补回缺口符头，再逐头配干/横梁/符尾。
    """
    if deg is None:
        inferred = _infer_deg(system)
        if inferred is None:
            return [MeasureNoteSet(measure=box.index, notes=(), abstain=None)
                    for box in system.measures]
        deg = inferred
    symbols = _read_symbols(arr, system, deg, onsets, supplementary)
    dot_marks = find_dots(
        arr, system, deg, symbols.heads, rests=symbols.rests,
        stems=symbols.stems, beams=symbols.beams, flags=symbols.flags)
    dot_counts = {mark.anchor_index: mark.count for mark in dot_marks if mark.anchor == "head"}
    stem_of_head = _stem_index_of_head(symbols.stems)
    by_measure: dict[int, list[tuple[RhythmNote, str | None]]] = {
        box.index: [] for box in system.measures
    }
    for head_index, head in enumerate(symbols.heads):
        measure = _measure_of(head.x, system)
        if measure is None:
            continue
        duration, dots, beams, flags, evidence, reason = _duration_of(
            head, symbols, stem_of_head.get(head_index), dot_counts.get(head_index, 0)
        )
        by_measure[measure].append((
            RhythmNote(
                x=float(head.x),
                duration=duration,
                dots=dots,
                beams=beams,
                flags=flags,
                evidence=evidence,
            ),
            reason,
        ))
    result: list[MeasureNoteSet] = []
    for box in system.measures:
        entries = sorted(by_measure[box.index], key=lambda item: item[0].x)
        notes = tuple(note for note, _reason in entries)
        abstain = next((reason for _note, reason in entries if reason is not None), None)
        result.append(MeasureNoteSet(measure=box.index, notes=notes, abstain=abstain))
    return result


def _rest_duration(mark: RestMark) -> str | None:
    """休止字形类别 → 时值名；`bar`/`unknown`/钩数认不出返回 `None`。"""
    if mark.kind in _REST_DURATIONS:
        return _REST_DURATIONS[mark.kind]
    if mark.kind == "hook":
        return _HOOK_DURATIONS.get(mark.hooks)
    return None


def _measure_sum(
    beats: tuple[RhythmBeat, ...],
    status: str,
    time_signatures: list[TimeSignature],
    measure: int,
) -> tuple[bool | None, str]:
    """拍和判定：只记录、不判错、不补休止（SP-11）。"""
    signature = effective_ts(time_signatures, measure)
    if signature is None:
        return None, SUM_NO_TIME_SIGNATURE
    if status != "ok":
        return None, SUM_SYMBOLS_UNKNOWN
    ticks = sum(ticks_of_duration(beat.duration, beat.dots) for beat in beats)
    expected = expected_ticks(signature)
    if ticks == expected:
        return True, SUM_COMPLETE
    if ticks < expected:
        return False, SUM_UNDERFILLED
    return False, SUM_OVERFILLED


def read_system_rhythm(
    arr: np.ndarray,
    system: System,
    time_signatures: list[TimeSignature],
    deg: float | None = None,
    onsets: Sequence[TabOnset] | None = None,
    supplementary: Sequence[TabOnset] = (),
    base_candidates: Sequence[object] | None = None,
) -> list[MeasureRhythm]:
    """逐小节逐拍节奏（SP-09..SP-11）：判不准就 abstain，不补、不猜；`base_candidates` 见
    `_read_symbols`（G3b：GPU 只替换基础带 NCC 扫描）。"""
    if deg is None:
        inferred = _infer_deg(system)
        if inferred is None:
            return [
                MeasureRhythm(measure=box.index, beats=(), status="unknown",
                              abstain=NO_SYMBOLS, sumMatches=False,
                              sumReason=SUM_NO_SYMBOLS)
                for box in system.measures
            ]
        deg = inferred
    symbols = _read_symbols(arr, system, deg, onsets, supplementary, base_candidates)
    rests = symbols.rests
    all_dots = find_dots(
        arr, system, deg, symbols.heads, rests=rests,
        stems=symbols.stems, beams=symbols.beams, flags=symbols.flags)
    dots_by_head = {mark.anchor_index: mark.count for mark in all_dots if mark.anchor == "head"}
    dots_by_rest = {mark.anchor_index: mark.count for mark in all_dots if mark.anchor == "rest"}
    stem_of_head = _stem_index_of_head(symbols.stems)
    entries: dict[int, list[tuple[float, RhythmBeat, str | None]]] = {
        box.index: [] for box in system.measures
    }
    for head_index, head in enumerate(symbols.heads):
        measure = _measure_of(head.x, system)
        if measure is None:
            continue
        duration, dots, beams, flags, evidence, reason = _duration_of(
            head, symbols, stem_of_head.get(head_index), dots_by_head.get(head_index, 0)
        )
        entries[measure].append((
            float(head.x),
            RhythmBeat(x=float(head.x), duration=duration, dots=dots,
                       rest=False, evidence=evidence,
                       tie=head_index in symbols.tied_heads),
            reason,
        ))
    bars: set[int] = set()
    for rest_index, rest in enumerate(rests):
        centre_x = rest.x + rest.width / 2.0
        measure = _measure_of(centre_x, system)
        if measure is None:
            continue
        dots = dots_by_rest.get(rest_index, 0)
        if rest.kind == "bar":
            bars.add(measure)
            continue
        duration = _rest_duration(rest)
        reason = None if duration is not None else REST_UNKNOWN
        evidence = (
            f"rest_kind:{rest.kind}",
            f"rest_hooks:{rest.hooks}" if rest.hooks is not None else "rest_hooks:0",
            f"rest_dots:{dots}",
        )
        entries[measure].append((
            centre_x,
            RhythmBeat(x=centre_x, duration=duration, dots=dots, rest=True, evidence=evidence),
            reason,
        ))

    result: list[MeasureRhythm] = []
    for box in system.measures:
        ordered = sorted(entries[box.index], key=lambda item: item[0])
        beats = tuple(beat for _x, beat, _reason in ordered)
        reasons = [reason for _x, _beat, reason in ordered if reason is not None]
        if box.index in bars:
            result.append(MeasureRhythm(
                measure=box.index, beats=(), status="unknown", abstain=MULTI_REST,
                sumMatches=False, sumReason=SUM_MULTI_REST,
            ))
            continue
        if not beats:
            result.append(MeasureRhythm(
                measure=box.index, beats=(), status="unknown", abstain=NO_SYMBOLS,
                sumMatches=False, sumReason=SUM_NO_SYMBOLS,
            ))
            continue
        determined = [beat for beat in beats if beat.duration is not None]
        if reasons:
            status = "partial" if determined else "unknown"
        else:
            status = "ok"
        abstain = reasons[0] if reasons else None
        sum_matches, sum_reason = _measure_sum(beats, status, time_signatures, box.index)
        result.append(MeasureRhythm(
            measure=box.index, beats=beats, status=status, abstain=abstain,
            sumMatches=sum_matches, sumReason=sum_reason,
        ))
    return result
