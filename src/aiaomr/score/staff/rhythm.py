"""音符级节奏组装：小节归属 + 符号证据 + 时值（规格 §2.11 SP-09..SP-11）。

本文件只做"组织"：候选生成在 `locate/staff/`（符头/符干/横梁/符尾/附点），时值换算在
`duration.py`。这里把每个符头配到一根符干上，数入射横梁与符尾钩数、附点，再交给
`note_duration` 判时值；判不准就 abstain 并带原因（SP-11），不补、不猜。
"""

from __future__ import annotations

from collections.abc import Sequence
from dataclasses import dataclass
from typing import Literal

import numpy as np

from ...kernel.contracts import System
from ...kernel.ir import TimeSignature
from ..locate.staff.beams import Beam, find_beams, incident_counts
from ..locate.staff.dots import DotMark, find_dots
from ..locate.staff.flags import (  # noqa: PLC2701 - 复用同一套旗窗口/钩数判据
    FlagMark,
    _window_bounds as _flag_window_bounds,
    count_flag_hooks as _count_flag_hooks,
    find_flags,
)
from ..locate.staff.heads import NoteHead, find_noteheads
from ..locate.staff.rests import RestMark, exclusion_boxes, find_rests, settle_rests
from ..locate.staff.stems import Stem, find_stems
from ..verify.invariants import effective_ts, expected_ticks, ticks_of_duration
from ..verify.onset_anchor import TabOnset, recover_missing_heads
from .duration import note_duration

# abstain 原因（SP-11；字符串是公开契约，测试与报告都按字面量对）。
HEAD_FILL_UNKNOWN = "head_fill_unknown"
STEM_MISSING = "stem_missing"
FLAG_UNKNOWN = "flag_unknown"
BEAM_FLAG_CONFLICT = "beam_flag_conflict"
LEVELS_GT_3 = "levels_gt_3"
REST_UNKNOWN = "rest_unknown"
MULTI_REST = "multi_rest"
NO_SYMBOLS = "no_symbols"

# 拍和判定原因（SP-11；只记录、不判错、不补）。
SUM_COMPLETE = "complete"
SUM_UNDERFILLED = "underfilled"
SUM_OVERFILLED = "overfilled"
SUM_MULTI_REST = "multi_rest"
SUM_NO_SYMBOLS = "no_symbols"
SUM_NO_TIME_SIGNATURE = "no_time_signature"
SUM_SYMBOLS_UNKNOWN = "symbols_unknown"

# 休止字形类别 → 时值名（R-19；bar 在拍序列里不产拍，单独处理）。
_REST_DURATIONS = {"rect_sits": "half", "rect_hangs": "whole", "squiggle": "quarter"}
_HOOK_DURATIONS = {1: "eighth", 2: "16th", 3: "32nd"}


@dataclass(frozen=True)
class RhythmNote:
    """一个符头的节奏读数：时值名（`None` = 判不出）、附点数、横梁层数、符尾钩数、证据。"""

    x: float
    duration: str | None
    dots: int
    beams: int
    flags: int
    evidence: tuple[str, ...]


@dataclass(frozen=True)
class MeasureNoteSet:
    """一个小节的音符级节奏：按 x 升序的 `RhythmNote` + 第一个 abstain 原因。"""

    measure: int
    notes: tuple[RhythmNote, ...]
    abstain: str | None


@dataclass(frozen=True)
class RhythmBeat:
    """一个小节里的一拍（音符或休止）：x 位置、时值、附点、是否休止、证据。"""

    x: float
    duration: str | None
    dots: int
    rest: bool
    evidence: tuple[str, ...]


@dataclass(frozen=True)
class MeasureRhythm:
    """一个小节的逐拍节奏 + 符号判定/拍和判定（两件事分开，SP-11）。"""

    measure: int
    beats: tuple[RhythmBeat, ...]
    status: Literal["ok", "partial", "unknown"]   # 只表示符号判定，不表示小节是否完整
    abstain: str | None                            # 符号判定的 abstain 原因
    sumMatches: bool | None                        # 判出的拍和 == 生效拍号；None = 无法判
    sumReason: str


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


@dataclass
class _Symbols:
    """一个系统里读到的几何候选（Task 6/8 共用，避免重复跑 CV）。"""

    heads: list[NoteHead]
    rests: list[RestMark]
    stems: list[Stem]
    beams: list[Beam]
    incidents: list[int]
    flags: list[FlagMark]
    flag_hooks: dict[int, int | None]


def _read_symbols(
    arr: np.ndarray,
    system: System,
    deg: float,
    onsets: Sequence[TabOnset] | None = None,
    supplementary: Sequence[TabOnset] = (),
) -> _Symbols:
    """休止先出（rest-first）：bar/rect 类休止框从符头搜索里屏蔽，最后用符干/横梁裁决。

    `onsets` / `supplementary` 与 `read_system` 同口径（R-20，可选）：非空时先用
    `recover_missing_heads` 把 TAB anchor 缺口补回的符头并进来，再走同一套符号链；
    默认 `None`/空时不进入该路径，行为与之前逐字节一致。音高层与节奏层用同一份
    onsets 就能保证两层的符头一致（补扫只补几何证据，不改时值语义）。
    """
    rests = find_rests(arr, system, deg)
    exclude = exclusion_boxes(rests)
    heads = find_noteheads(arr, system, deg, exclude=exclude)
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
    return _Symbols(
        heads=heads,
        rests=rests,
        stems=stems,
        beams=beams,
        incidents=incidents,
        flags=flags,
        flag_hooks=_shared_stem_flag_hooks(arr, stems, heads, flags, deg),
    )


def _shared_stem_flag_hooks(
    arr: np.ndarray,
    stems: Sequence[Stem],
    heads: Sequence[NoteHead],
    flags: Sequence[FlagMark],
    deg: float,
) -> dict[int, int | None]:
    """符尾钩数表；共享符干（多头和弦）的钩数在"窗口跨过其它头"时复核。

    `find_flags` 的旗窗口按**符干长度**朝符干一侧开（`_FLAG_FLAG_SIDE_RATIO`），单符头时
    恰好停在自带头之前；共享符干比单音符干长得多，窗口会压到和弦中间那几颗头，把头团
    误当符尾（S10 bars 73/74/77 实测）。这里对多头符干只把自由端到**最近自带头**那一段
    交给同一套 `count_flag_hooks` 重数：复核为 0 的钩数丢掉（四分），复核仍是钩的保留。
    单符干一律用 `find_flags` 原值，ND 真图门不动。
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
        bounds = _flag_window_bounds(probe, deg, arr.shape)
        if bounds is None:
            hooks[index] = None
            continue
        x_left, y_top, x_right, y_bottom = bounds
        window = arr[y_top:y_bottom, x_left:x_right]
        stem_x = int(round(probe.x)) - x_left
        clipped, _score = _count_flag_hooks(window, stem_x, probe.direction, deg)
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
    symbols: _Symbols,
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
    """把五线谱上的符头读成逐小节音符时值（SP-09/SP-10）。

    每个 `MeasureBox` 都交一条 `MeasureNoteSet`（空盒也交）；不判休止、不校验小节和。
    `onsets` / `supplementary` 是可选 TAB anchor（R-20）：非空时先把补扫符头并进来
    （与 `read_system` 同一套证据），再逐头配干/横梁/符尾；默认不启用、行为不变。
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
) -> list[MeasureRhythm]:
    """把五线谱读成逐小节逐拍节奏（SP-09..SP-11）。

    音符走 `note_duration`，休止走 `RestMark.kind`；`status` 只说符号判没判出，
    小节和单独用 `sumMatches`/`sumReason` 记录——判不准就 abstain，不补、不猜。
    `onsets`/`supplementary` 是可选 TAB anchor（R-20），与 `read_system_notes` 同义。
    """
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
    symbols = _read_symbols(arr, system, deg, onsets, supplementary)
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
                       rest=False, evidence=evidence),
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
