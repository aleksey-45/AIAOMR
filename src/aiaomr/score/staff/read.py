"""符头 → 小节归属 → 发声音高（规格 §2.11 SP-02..SP-08）。

分工（SP-06）：几何候选在 `score/locate/staff/heads.py`，临时记号的字形定位与分类在
`score/locate/staff/accidentals.py`，音高换算在 `score/staff/pitch.py`。本文件只做三件
"组织"的事：

1. 把符头按 x 归进 `MeasureBox`（半开区间）；
2. 把临时记号 mark 配给最近的符头，按 sharp/flat/natural 改写该音的书写音高（SP-05），
   并让小节的记号对其后同音名同八度的音继续生效（换小节清空）；
3. 把生效调号套到没有临时记号的音上，把 abstain 原因写进 `evidence`。判不准就 abstain，
   不补拍、不猜（SP-08）。
"""

from __future__ import annotations

from collections.abc import Sequence
from dataclasses import dataclass

import numpy as np

from ...kernel.contracts import System
from ...kernel.ir import KeySignature
from ..locate.staff.accidentals import (
    KIND_FLAT,
    KIND_NATURAL,
    KIND_SHARP,
    KIND_UNKNOWN,
    AccidentalMark,
    find_accidentals_for_heads,
)
from ..locate.staff.heads import NoteHead, find_noteheads
from ..locate.staff.rests import exclusion_boxes, find_rests
from ..verify.onset_anchor import TabOnset, recover_missing_heads
from .pitch import (
    key_alterations,
    letter_octave_of_step,
    sounding_of_step,
    step_of,
    written_of_step,
)

# 临时记号 mark 与符头的配对容差：y 差 ≤0.45 格（SP-05 的窗口口径；同一 mark 只配一个符头）。
_ACCIDENTAL_MATCH_DY_DEG = 0.45
# mark 必须落在符头左侧这一带里（窗口 0.2–1.3 格外加 0.2 格的取整余量）。
_ACCIDENTAL_MATCH_LEFT_NEAR_DEG = 0.05
_ACCIDENTAL_MATCH_LEFT_FAR_DEG = 1.55

# 判定成功的证据标记；其余取值都是 abstain 原因（SP-08 要求 abstain 必须带原因）。
_EVIDENCE_OK = "grid_ok"
_EVIDENCE_OFF_GRID = "off_grid"
_EVIDENCE_NO_KEY = "no_key"
_EVIDENCE_UNKNOWN_KEY = "unknown_key"
_EVIDENCE_ACCIDENTAL = "accidental_unrecognized"
# 临时记号被识别出来时写进 evidence，方便审核工具统计（自带记号 / 同小节延续两种）。
_ACCIDENTAL_EVIDENCE = {
    KIND_SHARP: "accidental_sharp",
    KIND_FLAT: "accidental_flat",
    KIND_NATURAL: "accidental_natural",
}
# 临时记号带来的书写音高变化（半音）。
_ACCIDENTAL_SEMITONES = {KIND_SHARP: 1, KIND_FLAT: -1, KIND_NATURAL: 0}


@dataclass(frozen=True)
class StaffNote:
    """一个符头的读数：位置、步数、发声音高与证据。"""

    measure: int
    x: float
    y: float
    step: int | None
    pitch: int | None
    filled: bool | None
    evidence: str


@dataclass(frozen=True)
class MeasurePitchSet:
    """一个小节的几何读音：`pitches` 升序，只含判出来的发声音高。"""

    measure: int
    notes: tuple[StaffNote, ...]
    pitches: tuple[int, ...]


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


def _effective_key(key_signatures: list[KeySignature], measure: int) -> str | None:
    """调号事件列表里该小节生效的值：最后一条 `measure <= 本小节` 的事件（SP-04）。"""
    effective: str | None = None
    for event in key_signatures:
        if event.measure <= measure:
            effective = event.key
    return effective


def _assign_marks_to_heads(
    heads: list[NoteHead], marks: list[AccidentalMark], deg: float
) -> dict[int, AccidentalMark]:
    """把临时记号 mark 配给最近的符头：y 差 ≤0.45 格、mark 在符头左侧窗口带内。

    同一个 mark 只能配一个符头；符头按 x 升序处理，匹配不上就丢掉（不猜）。
    返回 `{heads 下标: mark}`。
    """
    ordered = sorted(range(len(heads)), key=lambda index: heads[index].x)
    used: set[int] = set()
    matched: dict[int, AccidentalMark] = {}
    for index in ordered:
        head = heads[index]
        best_position: int | None = None
        best_dy: float | None = None
        left_edge = head.x - head.width / 2.0
        for position, mark in enumerate(marks):
            if position in used:
                continue
            dy = abs(mark.y - head.y)
            if dy > _ACCIDENTAL_MATCH_DY_DEG * deg:
                continue
            if not (
                left_edge - _ACCIDENTAL_MATCH_LEFT_FAR_DEG * deg
                <= mark.x
                <= left_edge - _ACCIDENTAL_MATCH_LEFT_NEAR_DEG * deg
            ):
                continue
            if best_dy is None or dy < best_dy:
                best_dy = dy
                best_position = position
        if best_position is not None:
            used.add(best_position)
            matched[index] = marks[best_position]
    return matched


def read_system(
    arr: np.ndarray,
    system: System,
    key_signatures: list[KeySignature],
    clef_transpose: int,
    deg: float | None = None,
    onsets: Sequence[TabOnset] | None = None,
) -> list[MeasurePitchSet]:
    """把五线谱带上的符头读成逐小节的发声音高候选（SP-01..SP-05）。

    `arr` 是灰度图（与 `System` 同一坐标系）；`deg` 不传时由 `staffLines` 反算。
    每个 `MeasureBox` 都交一条 `MeasurePitchSet`（空小节也交），方便逐盒对账。
    休止候选先于符头生成（rest-first）：bar/rect 类高置信休止框从符头搜索里屏蔽，保证
    音高层与节奏层（`rhythm.py::_read_symbols`）的符头一致。

    `onsets` 是 TAB onset x 锚点（R-20，可选）：非空时先用 `recover_missing_heads` 对
    对账缺口做窄 x 窗口二次扫描，把补回的符头并进 `heads` 再走逐音流程；默认 `None`
    时不进入该路径，行为与不传时逐字节一致（现有测试签名兼容）。
    """
    if deg is None:
        inferred = _infer_deg(system)
        if inferred is None:
            return [MeasurePitchSet(measure=box.index, notes=(), pitches=()) for box in system.measures]
        deg = inferred

    rests = find_rests(arr, system, deg)
    exclude_boxes = exclusion_boxes(rests)
    heads = find_noteheads(arr, system, deg, exclude=exclude_boxes)
    if onsets:
        heads = recover_missing_heads(
            arr, system, deg, onsets, heads, exclude=exclude_boxes
        ).heads
    marks = find_accidentals_for_heads(arr, system, deg, heads)
    marks_by_head = _assign_marks_to_heads(heads, marks, deg)
    staff_lines = [float(line) for line in system.staffLines]

    notes_by_measure: dict[int, list[StaffNote]] = {box.index: [] for box in system.measures}
    # 同小节延续：{(小节, 音名, 八度): (kind, ±半音)}；换小节自然查不到旧键，等价于清空。
    carry: dict[tuple[int, str, int], tuple[str, int]] = {}
    for index, head in enumerate(heads):
        measure = _measure_of(head.x, system)
        if measure is None:
            continue
        step = step_of(head.y, staff_lines)
        key = _effective_key(key_signatures, measure)
        mark = marks_by_head.get(index)
        kind = mark.kind if mark is not None else None

        if kind == KIND_UNKNOWN:
            # 有临时记号字形但形状认不准：SP-05 要求 abstain，不按调号硬算。
            evidence = _EVIDENCE_ACCIDENTAL
            pitch = None
        elif key is None:
            evidence = _EVIDENCE_NO_KEY
            pitch = None
        else:
            alterations = key_alterations(key)
            if alterations is None:
                evidence = _EVIDENCE_UNKNOWN_KEY
                pitch = None
            elif step is None:
                evidence = _EVIDENCE_OFF_GRID
                pitch = None
            else:
                letter, octave = letter_octave_of_step(step)
                pending = carry.get((measure, letter, octave))
                if kind in _ACCIDENTAL_SEMITONES:
                    semitones = _ACCIDENTAL_SEMITONES[kind]
                    evidence = _ACCIDENTAL_EVIDENCE[kind]
                    carry[(measure, letter, octave)] = (kind, semitones)
                    pitch = written_of_step(step, {}) + semitones + int(clef_transpose)
                elif pending is not None:
                    # 同小节前面出现过临时记号：同音名同八度继续生效。
                    carried_kind, semitones = pending
                    evidence = _ACCIDENTAL_EVIDENCE[carried_kind] + "_carried"
                    pitch = written_of_step(step, {}) + semitones + int(clef_transpose)
                else:
                    evidence = _EVIDENCE_OK
                    pitch = sounding_of_step(step, alterations, clef_transpose)

        notes_by_measure[measure].append(
            StaffNote(
                measure=measure,
                x=float(head.x),
                y=float(head.y),
                step=step,
                pitch=pitch,
                filled=head.filled,
                evidence=evidence,
            )
        )

    result: list[MeasurePitchSet] = []
    for box in system.measures:
        notes = tuple(sorted(notes_by_measure[box.index], key=lambda note: note.x))
        pitches = tuple(sorted(note.pitch for note in notes if note.pitch is not None))
        result.append(MeasurePitchSet(measure=box.index, notes=notes, pitches=pitches))
    return result
