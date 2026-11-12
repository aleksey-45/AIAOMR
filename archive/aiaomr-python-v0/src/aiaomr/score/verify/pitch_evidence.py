"""五线谱几何音高 → A2 的独立对账证据（SP-07 接线；只读证据，不写 IR、不进报警）。

只对 A2 报警所在的系统跑几何音高，按小节把"五线谱读出的发声音高集合"与
"TAB 反推的发声音高集合"对齐比较；结果写 `judgements.staffPitch`，供人工审核与
后续终裁使用。判不准的音不参与比较（`MeasurePitchSet.pitches` 只含判出来的）。
"""

from __future__ import annotations

from collections import Counter

from ..locate.page import detection_gray
from ..staff.read import read_system
from .invariants import Alarm

#: 只接 A2（音高对账）的几何证据；其他报警的复读/终裁走各自的链路。
EVIDENCE_RULE = "A2"


def a2_measures(alarms: list[Alarm]) -> list[int]:
    """A2 报警涉及的小节号（去重、升序）。"""
    return sorted({int(alarm.measure) for alarm in alarms if alarm.rule == EVIDENCE_RULE})


def tab_pitches(read, tuning: list[int]) -> list[int]:
    """读数反推的发声音高（F-01 口径：IR 弦号 1 = 最低弦，音高 = 调弦 + 品数）。"""
    return sorted(
        int(tuning[note.string - 1]) + int(note.fret)
        for beat in read.beats
        for note in beat.notes
    )


def _compare(measure: int, staff: list[int], tab: list[int]) -> dict:
    return {"measure": measure, "staff": staff, "tab": tab}


def staff_pitch_evidence(reads, skeleton, pageset, images: list, alarms: list[Alarm]) -> dict:
    """对有 A2 报警的小节做五线谱音高对账；返回 `{checked, agree, disagree, details}`。

    `images` 与 `pageset.pages` 同序（定位阶段的原图）；没有 A2 报警时不跑任何 CV。
    """
    summary = {"checked": 0, "agree": 0, "disagree": 0, "details": []}
    wanted = set(a2_measures(alarms))
    if not wanted or pageset is None or not images:
        return summary
    read_by_measure = {read.index: read for read in reads}
    try:
        for page, image in zip(pageset.pages, images):
            systems = [
                system for system in page.systems
                if any(box.index in wanted for box in system.measures)
            ]
            if not systems:
                continue
            gray = detection_gray(image)
            for system in systems:
                sets = read_system(
                    gray, system, skeleton.keySignatures, skeleton.clefTranspose, deg=page.deg
                )
                for pitch_set in sets:
                    measure = int(pitch_set.measure)
                    if measure not in wanted or measure not in read_by_measure:
                        continue
                    staff = sorted(int(pitch) for pitch in pitch_set.pitches)
                    tab = tab_pitches(read_by_measure[measure], skeleton.tuning)
                    summary["checked"] += 1
                    if Counter(staff) == Counter(tab):
                        summary["agree"] += 1
                    else:
                        summary["disagree"] += 1
                        summary["details"].append(_compare(measure, staff, tab))
    except Exception as exc:  # noqa: BLE001 - 证据链只读，失败必须降级而不是阻断流水线
        summary["error"] = f"{type(exc).__name__}: {str(exc)[:200]}"
    return summary
