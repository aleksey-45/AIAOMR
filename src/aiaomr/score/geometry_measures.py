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
from .locate.tab.digits import crop_layout, scan_blocks_in_crop
from .locate.tab.glyphs import MUTE_LABEL, BlockValue
from .locate.tab.slides import detect_slides
from .staff.rhythm_types import (
    ABSTAIN_PREFIX,
    BLOCK_ABSTAIN,
    NO_RHYTHM,
    ONSET_BEAT_MISMATCH,
    RHYTHM_PREFIX,
    RHYTHM_UNKNOWN,
    SUM_MISMATCH,
    MeasureRhythm,
    quality_of,
)
from .tab.facts import crop_x_to_page_in_task
from .verify.onset_anchor import onsets_of_blocks

#: TAB onset 中心与五线谱音符拍中心的配对容差（格）。R-20 的命中半径同量级。
BLOCK_BEAT_DX_DEG = 0.9
#: 同 onset 的 TAB 块 x 聚类间距（格）。与 R-20 `_ONSET_CLUSTER_DX_DEG` 同口径。
ONSET_CLUSTER_DX_DEG = 0.35
#: 滑弦斜线挂到哪个 onset 的 x 容差（格）：斜线就在数字旁，块中心离 onset 中心很近。
SLIDE_ATTACH_DX_DEG = 0.60

#: 斜线 side/direction → 规格 §3.4 的滑弦枚举（RD-15）。
SLIDE_TECHNIQUES = {
    ("left", "up"): "slide_in_from_below",
    ("left", "down"): "slide_in_from_above",
    ("right", "down"): "slide_out_down",
    ("right", "up"): "slide_out_up",
}


@dataclass
class GeometryReads:
    """几何读数的结果：逐小节读数 + 可疑小节清单（原因）。"""

    reads: list[MeasureRead] = field(default_factory=list)
    suspicious: dict[int, list[str]] = field(default_factory=dict)
    warnings: dict[int, list[str]] = field(default_factory=dict)

    def has_suspicious(self, index: int) -> bool:
        """该小节是否可疑（口径同旧 `.get()` 真值判断：空原因列表不算）。"""
        return bool(self.suspicious.get(int(index)))

    def task_suspicious(self, task: MeasureTask) -> bool:
        """该任务覆盖的小节里是否有可疑。"""
        return any(self.has_suspicious(box.index) for box in task.measures)

    @property
    def suspicious_count(self) -> int:
        return len(self.suspicious)

    def suspicious_indices(self) -> set[int]:
        return set(self.suspicious)


def dedupe_beat_notes(reads: list[MeasureRead]) -> tuple[list[MeasureRead], int]:
    """同一拍内同一弦只能一个音（GP5 写不进去）；后来的重复音丢弃并计数，由调用方记录。"""
    dropped = 0
    fixed: list[MeasureRead] = []
    for read in reads:
        beats = []
        for beat in read.beats:
            seen: set[int] = set()
            notes = []
            for note in beat.notes:
                if note.string in seen:
                    dropped += 1
                    continue
                seen.add(note.string)
                notes.append(note)
            beats.append(beat.model_copy(update={"notes": notes}))
        fixed.append(read.model_copy(update={"beats": beats}))
    return fixed, dropped


def quarantine_unreadable(
    reads: list[MeasureRead], failed: set[int]
) -> list[MeasureRead]:
    """模型复核失败、几何又缺音符的小节：如实记成 unreadable（装配时写成休止小节）。"""
    fixed: list[MeasureRead] = []
    for read in reads:
        gap = any(not beat.rest and not beat.notes for beat in read.beats)
        if read.index in failed and gap:
            fixed.append(MeasureRead(index=read.index, printed=read.printed, beats=[],
                                     unreadable=True, multiRest=read.multiRest))
        else:
            fixed.append(read)
    return fixed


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


def slides_of_measure(
    image, task: MeasureTask, system
) -> dict[int, list[tuple[int, float, str, str]]]:
    """裁片图 → `{小节: [(弦号, 页面 x, side, direction)]}`（R-11 斜线检测，纯几何）。"""
    if not getattr(system, "tabLines", None):
        return {}
    height, width = image.shape
    layout = crop_layout(
        system, task.crop.box, image_width=width,
        has_strip=bool(task.hints.get("hasStrip")),
        strip_px=float(task.hints.get("stripPx", 0) or 0),
    )
    blocks = scan_blocks_in_crop(image, layout, len(system.tabLines))
    marks = detect_slides(
        image, blocks, tab_fracs=list(layout.tab_fracs),
        top_frac=layout.top_frac, bottom_frac=layout.bottom_frac,
        strip_frac=layout.strip_frac,
    )
    # 括号连音块 `(3)` 的括号本身是斜弧，会被 Hough 当滑线：括号块上的"斜线"一律不算滑音。
    marks = [mark for mark in marks if not blocks[mark.block_index].tied]
    if not marks:
        return {}
    page_x_of = {
        pos: crop_x_to_page_in_task((block.left + block.right) / 2.0, task, width)
        for pos, block in enumerate(blocks)
    }
    found: dict[int, list[tuple[int, float, str, str]]] = {}
    for mark in marks:
        block = blocks[mark.block_index]
        page_x = page_x_of[mark.block_index]
        for box in task.measures:
            if box.x0 <= page_x < box.x1:
                found.setdefault(int(box.index), []).append(
                    (int(block.string), float(page_x), mark.side, mark.direction))
                break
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
    onset, strings: dict[int, tuple[BlockValue | None, int, bool]], tuning: list[int],
    slides: tuple = (), deg: float = 36.0,
) -> list[Note]:
    """一个 onset 的弦 → 音符；品数认不出时 `fret=None` 留给可疑处理。"""
    attach = SLIDE_ATTACH_DX_DEG * deg
    notes: list[Note] = []
    for string, tied in zip(onset.strings, onset.tied):
        label, glyphs, _block_tied = strings.get(int(string), (None, 1, tied))
        muted = bool(label is not None and label.mute)
        value = None if label is None else label.value
        pitch = None
        if value is not None and 1 <= int(string) <= len(tuning):
            pitch = tuning[int(string) - 1] + int(value)
        techniques: list[str] = ["dead_note"] if muted else []
        for slide_string, slide_x, side, direction in slides:
            if int(slide_string) != int(string) or abs(float(slide_x) - float(onset.x)) > attach:
                continue
            technique = SLIDE_TECHNIQUES.get((side, direction))
            if technique is not None and technique not in techniques:
                techniques.append(technique)
        notes.append(Note(
            string=int(string),
            fret=int(value) if value is not None else 0,
            pitch=None if muted else pitch,
            pitchClaim=None,
            tieFromPrevious=bool(tied),
            digit=None if muted or value is None else Digit(
                value=str(value), glyphs=glyphs, bound=True),
            techniques=techniques,
        ))
    return notes


def _rhythm_suspicion_reasons(rhythm: MeasureRhythm | None) -> list[str]:
    """节奏侧可疑原因：全部从质量对象派生，不在这里手写字段组合。"""
    if rhythm is None:
        return [NO_RHYTHM]
    quality = quality_of(rhythm)
    reasons: list[str] = []
    if not quality.symbols_ok:
        reasons.append(RHYTHM_PREFIX + quality.symbols)
    if quality.abstain is not None:
        reasons.append(ABSTAIN_PREFIX + quality.abstain)
    if quality.sum_mismatched:
        reasons.append(SUM_MISMATCH)
    return reasons


def _suspicion_reasons(
    rhythm: MeasureRhythm | None, blocks: list[dict], labels: list[BlockValue | None],
    unmatched: int,
) -> list[str]:
    reasons = _rhythm_suspicion_reasons(rhythm)
    if any(label is None for label in labels):
        reasons.append(BLOCK_ABSTAIN)
    if unmatched:
        reasons.append(ONSET_BEAT_MISMATCH)
    return reasons


def build_reads(
    rhythms: dict[int, MeasureRhythm],
    blocks_by_measure: dict[int, list[dict]],
    labels_by_measure: dict[int, list[BlockValue | None]],
    tasks: list[MeasureTask],
    tuning: list[int],
    slides: dict[int, list[tuple[int, float, str, str]]] | None = None,
) -> GeometryReads:
    """几何证据 → 逐小节 `MeasureRead`；判不准的小节进 `suspicious`。

    `slides`：`{小节: [(弦号, 页面 x, side, direction)]}`（R-11 斜线检测结果），
    按 onset 挂到音符的 techniques（§3.4 滑弦枚举）。
    """
    slides = slides or {}
    result = GeometryReads()
    evidence_of: dict[int, Evidence] = {}
    for task in tasks:
        for box in task.measures:
            evidence_of[int(box.index)] = Evidence(
                system=int(task.system), crop=list(task.crop.box), call=task.callId)

    silent_slots: list[tuple[int, int]] = []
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
            if any(beat.duration is None and not beat.rest for beat in beats):
                # 时值认不出的拍不能进 IR（Beat.duration 是枚举）：整小节如实记 unreadable。
                result.suspicious.setdefault(index, []).append(RHYTHM_UNKNOWN)
                result.reads.append(MeasureRead(index=index, beats=[], unreadable=True))
                continue

            paired = _pair_onsets_to_beats(onsets, sounding, float(task.crop.deg))
            ordered_beats = sorted(sounding, key=lambda beat: float(beat.x))
            position_of = {id(beat): pos for pos, beat in enumerate(ordered_beats)}
            matched = paired["matched"]
            silent = paired["silent"]
            built: list[Beat] = []
            for beat in beats:
                if beat.rest:
                    built.append(Beat(duration=beat.duration, dots=beat.dots, rest=True,
                                      notes=[], prov="derived", evidence=evidence))
                    continue
                position = position_of[id(beat)]
                onset = matched.get(position)
                if onset is None and position in silent:
                    silent_slots.append((index, len(built)))
                note_list = (
                    _build_notes(onset, strings, tuning,
                                 tuple(slides.get(index, ())), float(task.crop.deg))
                    if onset is not None else []
                )
                if onset is not None and beat.tie:
                    for note in note_list:
                        note.tieFromPrevious = True
                built.append(Beat(duration=beat.duration, dots=beat.dots, rest=False,
                                  notes=note_list, prov="derived", evidence=evidence))

            reasons = _suspicion_reasons(rhythm, blocks, labels, paired["unmatched"])
            if reasons:
                result.suspicious[index] = reasons
            result.reads.append(MeasureRead(index=index, beats=built))
    result.reads.sort(key=lambda read: read.index)
    _resolve_silent_ties(result, silent_slots)
    _link_ties(result.reads)
    return result


def _resolve_silent_ties(
    result: GeometryReads, slots: list[tuple[int, int]]
) -> None:
    """TAB 没印数字的连音后半：复制上一拍的音（同弦同品）并标 tieFromPrevious。"""
    wanted = set(slots)
    previous_notes: list[Note] = []
    for read in result.reads:
        for beat_position, beat in enumerate(read.beats):
            if (read.index, beat_position) in wanted:
                if not previous_notes:
                    result.suspicious.setdefault(read.index, []).append("tie_without_source")
                    continue
                # 连音后半不重新弹响，不继承滑弦等"起音"技巧（避免重复写 effect）。
                beat.notes = [
                    note.model_copy(update={
                        "tieFromPrevious": True, "tie": False, "digit": None,
                        "techniques": [],
                    })
                    for note in previous_notes
                ]
                continue
            if beat.notes:
                previous_notes = list(beat.notes)


def _pair_onsets_to_beats(onsets, sounding, deg: float) -> dict:
    """按 x 顺序对齐 onset ↔ 发声拍；连音后半在 TAB 上可能没有数字，允许跳过。

    先用每个非连音拍的最近 onset 估系统偏置（中位数），再顺序配对：非连音拍缺
    onset、或 onset 有剩，都记未配，不猜音符。返回
    `{"matched": {拍序号: onset}, "silent": {拍序号}, "unmatched": n}`。
    """
    ordered_onsets = sorted(onsets, key=lambda onset: float(onset.x))
    ordered_beats = sorted(sounding, key=lambda beat: float(beat.x))
    paired: dict = {"matched": {}, "silent": set(), "unmatched": 0}
    tolerance = BLOCK_BEAT_DX_DEG * deg
    deltas: list[float] = []
    for beat in ordered_beats:
        if beat.tie or not ordered_onsets:
            continue
        nearest = min(ordered_onsets, key=lambda onset: abs(float(onset.x) - float(beat.x)))
        deltas.append(float(nearest.x) - float(beat.x))
    offset = float(np.median(deltas)) if deltas else 0.0
    onset_position = 0
    unmatched = 0
    for position, beat in enumerate(ordered_beats):
        if onset_position < len(ordered_onsets):
            delta = float(ordered_onsets[onset_position].x) - float(beat.x) - offset
            if abs(delta) <= tolerance:
                paired["matched"][position] = ordered_onsets[onset_position]
                onset_position += 1
                continue
        if beat.tie:
            paired["silent"].add(position)
        else:
            unmatched += 1
    unmatched += len(ordered_onsets) - onset_position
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
