"""A1 节奏第二意见：模型时值和错的小节用几何五线谱节奏兜底（规格 R-21）。

只兜底、不改音符：只有几何读数 `status="ok"`、`sumMatches=True`、无 `abstain`，且
"模型音符拍数 == 几何非休止拍数"时才采纳。音符按顺序挂到几何骨架的非休止拍上；
拍列表/附点/休止结构来自几何证据，拍标记 `prov="derived"`。任一条不满足就原样保留，
并写进 `skipped` 供追溯（报警不阻断）。
"""

from __future__ import annotations

import numpy as np

from ..kernel.contracts import MeasureRead, Skeleton
from ..kernel.ir import Beat
from .staff.rhythm import read_system_rhythm
from .staff.rhythm_types import MeasureRhythm
from .verify.invariants import check_bar_duration, effective_ts, expected_ticks, ticks_of


def a1_suspect_measures(reads: list[MeasureRead], skeleton: Skeleton) -> list[int]:
    """A1 会报的小节号（复用验算层口径，不另写时值和逻辑）。"""
    return sorted({alarm.measure for alarm in check_bar_duration(reads, skeleton)})


def geometry_by_measure(
    pageset, images: list, time_signatures, measures
) -> dict[int, MeasureRhythm]:
    """只对含目标小节的系统跑几何节奏读数；与目标无关的系统不算 CV。"""
    wanted = set(measures)
    found: dict[int, MeasureRhythm] = {}
    if not wanted or pageset is None or not images:
        return found
    for page, image in zip(pageset.pages, images):
        systems = [
            system for system in page.systems
            if any(box.index in wanted for box in system.measures)
        ]
        if not systems:
            continue
        arr = np.asarray(image.convert("L"), dtype=np.float32)
        for system in systems:
            for measure in read_system_rhythm(arr, system, time_signatures):
                if measure.measure in wanted:
                    found[measure.measure] = measure
    return found


def _note_beats(beats: list[Beat]) -> list[Beat]:
    return [beat for beat in beats if beat.notes]


def _rebuild(read: MeasureRead, geometry: MeasureRhythm) -> list[Beat] | None:
    """把模型的音符按顺序挂到几何骨架的拍上；音符拍数对不上返回 None。"""
    model_notes = _note_beats(read.beats)
    geometry_notes = [beat for beat in geometry.beats if not beat.rest]
    if len(model_notes) != len(geometry_notes):
        return None
    if any(beat.duration is None for beat in geometry.beats):
        return None
    evidence = read.beats[0].evidence if read.beats else None
    if evidence is None:
        return None
    rebuilt: list[Beat] = []
    note_index = 0
    for geo_beat in geometry.beats:
        if geo_beat.rest:
            rebuilt.append(Beat(
                duration=geo_beat.duration, dots=geo_beat.dots, rest=True,
                notes=[], prov="derived", evidence=evidence,
            ))
        else:
            model_beat = model_notes[note_index]
            note_index += 1
            rebuilt.append(Beat(
                duration=geo_beat.duration, dots=geo_beat.dots, rest=False,
                notes=list(model_beat.notes), prov="derived",
                evidence=model_beat.evidence,
            ))
    return rebuilt


def merge_reads(
    reads: list[MeasureRead],
    skeleton: Skeleton,
    geometry: dict[int, MeasureRhythm],
    suspects: list[int] | None = None,
) -> tuple[list[MeasureRead], dict]:
    """对 A1 失败的小节采纳几何节奏；返回 (新 reads, 追溯信息)。"""
    suspect_set = set(a1_suspect_measures(reads, skeleton) if suspects is None else suspects)
    info: dict = {"suspects": sorted(suspect_set), "adopted": [], "skipped": []}
    if not suspect_set:
        return reads, info
    merged: list[MeasureRead] = []
    for read in reads:
        if read.index not in suspect_set:
            merged.append(read)
            continue
        geo = geometry.get(read.index)
        if (geo is None or geo.status != "ok" or geo.sumMatches is not True
                or geo.abstain is not None):
            info["skipped"].append({"measure": read.index, "reason": "geometry_not_confident"})
            merged.append(read)
            continue
        rebuilt = _rebuild(read, geo)
        if rebuilt is None:
            info["skipped"].append({"measure": read.index, "reason": "note_count_mismatch"})
            merged.append(read)
            continue
        signature = effective_ts(skeleton.timeSignatures, read.index)
        if signature is None:
            info["skipped"].append({"measure": read.index, "reason": "no_time_signature"})
            merged.append(read)
            continue
        before = sum(ticks_of(beat) for beat in read.beats)
        after = sum(ticks_of(beat) for beat in rebuilt)
        expected = expected_ticks(signature)
        if after != expected:
            info["skipped"].append({"measure": read.index, "reason": "sum_mismatch"})
            merged.append(read)
            continue
        rest_pattern = [beat.rest for beat in read.beats]
        mode = "copy" if (len(rebuilt) == len(rest_pattern)
                          and [beat.rest for beat in rebuilt] == rest_pattern) else "rebuild"
        info["adopted"].append({
            "measure": read.index, "claimed": before, "expected": expected,
            "after": after, "mode": mode,
        })
        merged.append(read.model_copy(update={"beats": rebuilt}))
    return merged, info
