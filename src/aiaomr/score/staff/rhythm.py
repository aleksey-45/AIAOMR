"""音符级节奏组装：小节归属 + 符号证据 + 时值（§2.11 SP-09..SP-11）；判不准 abstain 不猜。

候选生成在 `locate/staff/`、时值换算在 `duration.py`、数据结构在 `rhythm_types.py`。
"""

from __future__ import annotations

from collections.abc import Sequence

import numpy as np

from ...kernel.contracts import System
from ...kernel.ir import TimeSignature
from ..locate.staff.appearance_calibration import log_page_appearance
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
from .grid import infer_deg, measure_of
from .rhythm_types import (
    BEAM_FLAG_CONFLICT,
    BEAM_GROUP_CONFLICT,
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


def _read_symbols(
    arr: np.ndarray,
    system: System,
    deg: float,
    onsets: Sequence[TabOnset] | None = None,
    supplementary: Sequence[TabOnset] = (),
    cut: float | None = None,
    group_beam_layers: bool = False,
) -> Symbols:
    """休止先出（rest-first）：bar/rect 框先屏蔽、用符干/横梁裁决。
    `onsets`/`supplementary` 同 `read_system` 口径（R-20）；`cut` 按页复用二值化阈值；
    `group_beam_layers=True` 用组级梁层裁决（class-5），冲突干记 `None`。"""
    rests = find_rests(arr, system, deg, cut=cut)
    exclude = exclusion_boxes(rests)
    # 视频尺度 16 分休止（hook/2）的两个圆点会被符头检测当成音符：rest-first 一并屏蔽。
    exclude = exclude + [(mark.x, mark.y, mark.x + mark.width, mark.y + mark.height)
                         for mark in rests if mark.kind == "hook" and mark.hooks == 2]
    heads = find_noteheads(arr, system, deg, exclude=exclude, cut=cut)
    if onsets:
        heads = recover_missing_heads(
            arr, system, deg, onsets, heads, exclude=exclude,
            supplementary=supplementary, cut=cut,
        ).heads
    stems = find_stems(arr, system, deg, heads, cut=cut)
    beams = find_beams(arr, system, deg, stems, cut=cut)
    incidents = incident_counts(stems, beams)
    group_layers: tuple[int | None, ...] | None = None
    if group_beam_layers and beams:
        from ..structure.beam_groups import group_beam_layers as _group_layers_of
        _verdicts, layers = _group_layers_of(beams, [stem.x for stem in stems], deg)
        group_layers = tuple(layers.get(index, 0) for index in range(len(stems)))
    flags = find_flags(arr, system, deg, stems, beams, cut=cut)
    rests = settle_rests(rests, heads, stems, beams, deg)
    symbols = Symbols(
        heads=heads,
        rests=rests,
        stems=stems,
        beams=beams,
        incidents=incidents,
        flags=flags,
        flag_hooks=_shared_stem_flag_hooks(arr, stems, heads, flags, deg, cut=cut),
        tied_heads=frozenset(find_ties(arr, system, deg, heads, stems, cut=cut)),
        beam_group_layers=group_layers,
    )
    log_page_appearance(symbols, system, deg)
    return symbols


def _shared_stem_flag_hooks(
    arr: np.ndarray,
    stems: Sequence[Stem],
    heads: Sequence[NoteHead],
    flags: Sequence[FlagMark],
    deg: float,
    cut: float | None = None,
) -> dict[int, int | None]:
    """符尾钩数表；共享符干的钩数在窗口跨过其它头时复核（S10 bars 73/74/77 实测）。

    `find_flags` 的旗窗口会跨到共享干上的其它头：只把自由端到最近自带头那段交给
    `count_flag_hooks` 重数，复核为 0 的丢掉，单符干用原值。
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
        clipped, _score = count_flag_hooks(window, stem_x, probe.direction, deg, cut=cut)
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
    layers = symbols.beam_group_layers
    if layers is not None:
        beams = layers[stem_index]
        if beams is None:
            evidence = (fill_evidence, BEAM_GROUP_CONFLICT, f"dot:{dots}")
            return None, dots, 0, 0, evidence, BEAM_GROUP_CONFLICT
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
    cut: float | None = None,
    group_beam_layers: bool = False,
) -> list[MeasureNoteSet]:
    """把五线谱上的符头读成逐小节音符时值（SP-09/SP-10）；不判休止、不校验小节和。

    每个 `MeasureBox` 都交一条 `MeasureNoteSet`（空盒也交）；`onsets`/`supplementary`
    （R-20）非空时先补缺口符头；`group_beam_layers=True` 时用组级梁层裁决（class-5）。
    """
    if deg is None:
        inferred = infer_deg(system)
        if inferred is None:
            return [MeasureNoteSet(measure=box.index, notes=(), abstain=None)
                    for box in system.measures]
        deg = inferred
    symbols = _read_symbols(arr, system, deg, onsets, supplementary, cut=cut,
                            group_beam_layers=group_beam_layers)
    dot_marks = find_dots(
        arr, system, deg, symbols.heads, rests=symbols.rests,
        stems=symbols.stems, beams=symbols.beams, flags=symbols.flags, cut=cut)
    dot_counts = {mark.anchor_index: mark.count for mark in dot_marks if mark.anchor == "head"}
    stem_of_head = _stem_index_of_head(symbols.stems)
    by_measure: dict[int, list[tuple[RhythmNote, str | None]]] = {
        box.index: [] for box in system.measures
    }
    for head_index, head in enumerate(symbols.heads):
        measure = measure_of(head.x, system)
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
    cut: float | None = None,
    group_beam_layers: bool = False,
) -> list[MeasureRhythm]:
    """把五线谱读成逐小节逐拍节奏（SP-09..SP-11）；判不准就 abstain，不补、不猜。

    音符走 `note_duration`、休止走 `RestMark.kind`；`status` 只记符号判没判出，小节拍和
    另用 `sumMatches`/`sumReason` 记录（SP-11）。`cut` 给了就按页复用二值化阈值并透传给
    全部检测器（class-5 每页一次）；`group_beam_layers=True` 走组级梁层裁决。
    """
    if deg is None:
        inferred = infer_deg(system)
        if inferred is None:
            return [MeasureRhythm(measure=box.index, beats=(), status="unknown",
                                  abstain=NO_SYMBOLS, sumMatches=False,
                                  sumReason=SUM_NO_SYMBOLS)
                    for box in system.measures]
        deg = inferred
    symbols = _read_symbols(arr, system, deg, onsets, supplementary, cut=cut,
                            group_beam_layers=group_beam_layers)
    rests = symbols.rests
    all_dots = find_dots(
        arr, system, deg, symbols.heads, rests=rests,
        stems=symbols.stems, beams=symbols.beams, flags=symbols.flags, cut=cut)
    dots_by_head = {mark.anchor_index: mark.count for mark in all_dots if mark.anchor == "head"}
    dots_by_rest = {mark.anchor_index: mark.count for mark in all_dots if mark.anchor == "rest"}
    stem_of_head = _stem_index_of_head(symbols.stems)
    entries: dict[int, list[tuple[float, RhythmBeat, str | None]]] = {
        box.index: [] for box in system.measures
    }
    for head_index, head in enumerate(symbols.heads):
        measure = measure_of(head.x, system)
        if measure is None:
            continue
        duration, dots, _beams, _flags, evidence, reason = _duration_of(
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
        measure = measure_of(centre_x, system)
        if measure is None:
            continue
        dots = dots_by_rest.get(rest_index, 0)
        if rest.kind == "bar":
            bars.add(measure)
            continue
        duration = _rest_duration(rest)
        reason = None if duration is not None else REST_UNKNOWN
        evidence = (f"rest_kind:{rest.kind}",
                    f"rest_hooks:{rest.hooks}" if rest.hooks is not None else "rest_hooks:0",
                    f"rest_dots:{dots}")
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
        status = ("partial" if determined else "unknown") if reasons else "ok"
        abstain = reasons[0] if reasons else None
        sum_matches, sum_reason = _measure_sum(beats, status, time_signatures, box.index)
        result.append(MeasureRhythm(
            measure=box.index, beats=beats, status=status, abstain=abstain,
            sumMatches=sum_matches, sumReason=sum_reason,
        ))
    return result
