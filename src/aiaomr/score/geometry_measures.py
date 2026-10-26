"""几何逐小节读数（R-22）：只用图像几何产出 `MeasureRead`，模型不参与主链。

输入是几何层已有的三样证据：逐拍节奏（`read_system_rhythm`）、TAB 块（几何扫描出的
弦号 + 字形分类后的品数）、裁片/小节框。输出 IR 读数（逐拍时值 + 音符弦品），
并列出"可疑小节"：几何判不准/对不上的小节交给模型复核（模型只做可疑检查，不写主链）。

红线：几何判不出就记可疑（`abstain`），不猜时值/音符；模型复核只补可疑小节。
"""

from __future__ import annotations

from dataclasses import dataclass, field

import numpy as np

from ..kernel.contracts import Beat, MeasureRead, MeasureTask
from ..kernel.ir import Digit, Evidence, Note
from .locate.tab.glyphs import MUTE_LABEL, BlockValue
from .staff.rhythm_types import MeasureRhythm
from .verify.onset_anchor import onsets_of_blocks

#: TAB onset 中心与五线谱音符拍中心的配对容差（格）。R-20 的命中半径同量级。
BLOCK_BEAT_DX_DEG = 0.9
#: 同 onset 的 TAB 块 x 聚类间距（格）。与 R-20 `_ONSET_CLUSTER_DX_DEG` 同口径。
ONSET_CLUSTER_DX_DEG = 0.35

_TICKS = {"whole": 32, "half": 16, "quarter": 8, "eighth": 4, "16th": 2, "32nd": 1}


@dataclass
class GeometryReads:
    """几何读数的结果：逐小节读数 + 可疑小节清单（原因）。"""

    reads: list[MeasureRead] = field(default_factory=list)
    suspicious: dict[int, list[str]] = field(default_factory=dict)
    warnings: dict[int, list[str]] = field(default_factory=dict)


def merge_suspicious(
    geometry: GeometryReads, model_reads: dict[int, MeasureRead]
) -> list[MeasureRead]:
    """可疑小节用模型复核结果，其余用几何读数；按小节号排序。"""
    merged = [model_reads.get(read.index, read) for read in geometry.reads]
    merged.sort(key=lambda read: read.index)
    return merged


def _labels_by_string(
    blocks: list[dict], labels: list[BlockValue | None]
) -> dict[int, tuple[BlockValue | None, int, bool]]:
    """同一弦只能有一个块：`{弦号: (块值, 字形数, 是否括号连音)}`；重复弦号留给校验。"""
    found: dict[int, tuple[BlockValue | None, int, bool]] = {}
    for block, label in zip(blocks, labels):
        string = int(block["string"])
        found[string] = (label, int(block.get("glyphs", 1)), bool(block.get("tied", False)))
    return found


def unstable_measures(
    labels_a: dict[int, list[BlockValue | None]],
    labels_b: dict[int, list[BlockValue | None]],
) -> dict[int, list[str]]:
    """两遍机器分类（无种子 vs 自举种子）不一致的小节：只记 warning，不回写读数。"""
    warnings: dict[int, list[str]] = {}
    for index, labels in labels_a.items():
        other = labels_b.get(index, [])
        changed = 0
        for first, second in zip(labels, other):
            value_a = None if first is None else (first.mute, first.value)
            value_b = None if second is None else (second.mute, second.value)
            if value_a != value_b:
                changed += 1
        if changed:
            warnings[index] = ["glyph_unstable"]
    return warnings


def _build_notes(
    onset, strings: dict[int, tuple[BlockValue | None, int, bool]], tuning: list[int]
) -> list[Note]:
    """一个 onset 的弦 → 音符；品数认不出时 `fret=None` 留给可疑处理。"""
    notes: list[Note] = []
    for string, tied in zip(onset.strings, onset.tied):
        label, glyphs, _block_tied = strings.get(int(string), (None, 1, tied))
        muted = bool(label is not None and label.mute)
        value = None if label is None else label.value
        pitch = None
        if value is not None and 1 <= int(string) <= len(tuning):
            pitch = tuning[int(string) - 1] + int(value)
        notes.append(Note(
            string=int(string),
            fret=int(value) if value is not None else 0,
            pitch=None if muted else pitch,
            pitchClaim=None,
            tieFromPrevious=bool(tied),
            digit=None if muted or value is None else Digit(
                value=str(value), glyphs=glyphs, bound=True),
            techniques=["dead_note"] if muted else [],
        ))
    return notes


def _suspicion_reasons(
    rhythm: MeasureRhythm | None, blocks: list[dict], labels: list[BlockValue | None],
    beat_count: int, onset_count: int,
) -> list[str]:
    reasons: list[str] = []
    if rhythm is None:
        reasons.append("no_rhythm")
    else:
        if rhythm.status != "ok":
            reasons.append(f"rhythm_{rhythm.status}")
        if rhythm.abstain is not None:
            reasons.append(f"abstain_{rhythm.abstain}")
        if rhythm.sumMatches is False:
            reasons.append("sum_mismatch")
    if any(label is None for label in labels):
        reasons.append("block_abstain")
    if onset_count != beat_count:
        reasons.append("onset_beat_mismatch")
    return reasons


def build_reads(
    rhythms: dict[int, MeasureRhythm],
    blocks_by_measure: dict[int, list[dict]],
    labels_by_measure: dict[int, list[BlockValue | None]],
    tasks: list[MeasureTask],
    tuning: list[int],
) -> GeometryReads:
    """几何证据 → 逐小节 `MeasureRead`；判不准的小节进 `suspicious`。"""
    result = GeometryReads()
    evidence_of: dict[int, Evidence] = {}
    for task in tasks:
        for box in task.measures:
            evidence_of[int(box.index)] = Evidence(
                system=int(task.system), crop=list(task.crop.box), call=task.callId)

    for task in tasks:
        for box in task.measures:
            index = int(box.index)
            rhythm = rhythms.get(index)
            beats = rhythm.beats if rhythm is not None else ()
            blocks = blocks_by_measure.get(index, [])
            labels = labels_by_measure.get(index, [])
            onsets = onsets_of_blocks({index: blocks}, float(task.crop.deg)) if blocks else []
            strings = _labels_by_string(blocks, labels)
            onset_count = len(onsets)
            sounding = [beat for beat in beats if not beat.rest]
            evidence = evidence_of[index]

            paired = _pair_onsets_to_beats(onsets, sounding, float(task.crop.deg))
            built: list[Beat] = []
            sounding_pos = 0
            for beat in beats:
                if beat.rest:
                    built.append(Beat(duration=beat.duration, dots=beat.dots, rest=True,
                                      notes=[], prov="derived", evidence=evidence))
                    continue
                onset = paired.get(sounding_pos)
                sounding_pos += 1
                note_list = (
                    _build_notes(onset, strings, tuning) if onset is not None else []
                )
                built.append(Beat(duration=beat.duration, dots=beat.dots, rest=False,
                                  notes=note_list, prov="derived", evidence=evidence))

            reasons = _suspicion_reasons(
                rhythm, blocks, labels, len(sounding), onset_count)
            if paired.get("unmatched", 0):
                reasons.append("onset_unmatched")
            if reasons:
                result.suspicious[index] = reasons
            result.reads.append(MeasureRead(index=index, beats=built))
    result.reads.sort(key=lambda read: read.index)
    _link_ties(result.reads)
    return result


def _pair_onsets_to_beats(onsets, sounding, deg: float) -> dict:
    """按 x 顺序对齐 onset↔发声拍（刻印上 TAB 数字与符头有系统偏置，用中位差校验）。

    数量不一致 → 全部记未配；数量一致时按序号配对，个别拍偏离中位偏置超过
    `BLOCK_BEAT_DX_DEG` 记未配（不猜时值/音符）。
    """
    paired: dict = {}
    if len(onsets) != len(sounding):
        paired["unmatched"] = abs(len(onsets) - len(sounding)) or 1
        return paired
    ordered_onsets = sorted(onsets, key=lambda onset: float(onset.x))
    ordered_beats = sorted(sounding, key=lambda beat: float(beat.x))
    deltas = [float(onset.x) - float(beat.x)
              for onset, beat in zip(ordered_onsets, ordered_beats)]
    offset = float(np.median(deltas)) if deltas else 0.0
    tolerance = BLOCK_BEAT_DX_DEG * deg
    unmatched = 0
    for pos, (onset, beat, delta) in enumerate(zip(ordered_onsets, ordered_beats, deltas)):
        if abs(delta - offset) > tolerance:
            unmatched += 1
            continue
        paired[pos] = onset
    paired["unmatched"] = unmatched
    return paired


def _link_ties(reads: list[MeasureRead]) -> None:
    """跨小节 tie：找同弦同品的上一个音，把它的 `tie` 置 True；找不到就断开。"""
    previous: dict[int, Note] = {}
    for read in reads:
        for beat in read.beats:
            for note in beat.notes:
                if note.tieFromPrevious:
                    prior = previous.get(note.string)
                    if prior is not None and (prior.fret, prior.pitch) == (note.fret, note.pitch):
                        prior.tie = True
                    else:
                        note.tieFromPrevious = False
                previous[note.string] = note
