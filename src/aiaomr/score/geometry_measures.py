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
from .staff.rhythm_types import MeasureRhythm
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

_TICKS = {"whole": 32, "half": 16, "quarter": 8, "eighth": 4, "16th": 2, "32nd": 1}


@dataclass
class GeometryReads:
    """几何读数的结果：逐小节读数 + 可疑小节清单（原因）。"""

    reads: list[MeasureRead] = field(default_factory=list)
    suspicious: dict[int, list[str]] = field(default_factory=dict)
    warnings: dict[int, list[str]] = field(default_factory=dict)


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
                    _build_notes(onset, strings, tuning,
                                 tuple(slides.get(index, ())), float(task.crop.deg))
                    if onset is not None else []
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
