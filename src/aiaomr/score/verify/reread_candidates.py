"""非 TAB 报警的盲读复读候选与采纳判据（AD-01 的 A1/A4b 子集）。

纯函数：只吃报警、当前读数与 TAB 事实，不碰文件、不发请求。A9 要 contact sheet、
A2/A3/A5 是全局或音高问题，都不在这里；候选按小节去重，同一小节的多条报警共用一次复读。
采纳只认"复读读数满足该报警的不变量"且音符数与原读一致；否则保留原读并给出拒绝原因。
"""

from __future__ import annotations

from ...kernel.contracts import MeasureRead
from .invariants import ticks_of

#: 走盲读复读的非 TAB 报警规则。
REREAD_RULES = ("A1", "A4b")


def _note_count(read: MeasureRead) -> int:
    return sum(len(beat.notes) for beat in read.beats)


def _ticks(read: MeasureRead) -> int:
    return sum(ticks_of(beat) for beat in read.beats)


def _unbound_heads(read: MeasureRead) -> int:
    """A4b 口径的未绑定音头：没数字又不是连音后半。"""
    return sum(
        1
        for beat in read.beats
        for note in beat.notes
        if note.digit is None and not note.tieFromPrevious
    )


def candidate_alarms(alarms, reads: list[MeasureRead], tab=None) -> list[dict]:
    """A1/A4b 报警 → 按小节归并的候选，带 TAB 块数（没有 TAB 事实时为 None）。"""
    known = {read.index for read in reads}
    grouped: dict[int, list[dict]] = {}
    for alarm in alarms:
        rule = getattr(alarm, "rule", None)
        if rule not in REREAD_RULES:
            continue
        measure = int(alarm.measure)
        if measure not in known:
            continue
        entries = grouped.setdefault(measure, [])
        if all(entry["rule"] != rule for entry in entries):
            entries.append({
                "rule": rule,
                "measure": measure,
                "claimed": alarm.claimed,
                "expected": alarm.expected,
            })
    blocks = getattr(tab, "blocks_by_measure", None) or {}
    return [
        {
            "measure": measure,
            "rules": [entry["rule"] for entry in entries],
            "alarms": entries,
            "expectedBlockCount": None if tab is None else len(blocks.get(measure) or []),
        }
        for measure, entries in sorted(grouped.items())
    ]


def judge_candidate(original: MeasureRead, candidate: MeasureRead | None, entry: dict) -> dict:
    """复读读数能否替换原读；返回 `{adopted, reason, after}`，不改任何入参。"""
    if candidate is None or candidate.unreadable or not candidate.beats:
        return {"adopted": False, "reason": "unreadable", "after": None}
    if _note_count(candidate) != _note_count(original):
        return {"adopted": False, "reason": "note_count_mismatch",
                "after": _note_count(candidate)}
    for alarm in entry["alarms"]:
        if alarm["rule"] == "A1" and _ticks(candidate) != int(alarm["expected"]):
            return {"adopted": False, "reason": "a1_sum_mismatch",
                    "after": _ticks(candidate)}
        if alarm["rule"] == "A4b" and _unbound_heads(candidate):
            return {"adopted": False, "reason": "a4b_unbound_head",
                    "after": _unbound_heads(candidate)}
    return {
        "adopted": True,
        "reason": None,
        "after": {"ticks": _ticks(candidate), "unboundHeads": _unbound_heads(candidate)},
    }
