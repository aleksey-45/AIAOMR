"""纠错采纳层（L3，计划 T6/I2）：机器事实表构造 + 机器不变量采纳/拒绝。

`build_correction_facts` 只放机器证据（不含第一次读出的音符，盲读独立性）：JSON 可序列化、
确定性、纯函数。采纳规则（tick 和、TAB 块数/同弦、tie/mute 证据）在 `integrate_apply.py`；
本文件同时 re-export 它的旧名，保持既有 import 与 `docs/detectors.md` 的
`score/integrate.py::apply_corrections` 锚点不破。

code-health: facade-reexports —— 本文件仍是 `docs/detectors.md` 与既有 import 的路径锚点，
re-export `integrate_apply.py` 的名字（含私有名），允许跨模块私有别名。
"""

from __future__ import annotations

from collections.abc import Mapping, Sequence
from typing import Any

from ..kernel.contracts import MeasureRead, Skeleton
from . import integrate_apply as _apply
from .verify.invariants import effective_ts, expected_ticks


def _alarm_dict(alarm: Any) -> dict:
    if isinstance(alarm, Mapping):
        return {"rule": alarm.get("rule"), "measure": alarm.get("measure"),
                "claimed": alarm.get("claimed"), "expected": alarm.get("expected")}
    return {"rule": getattr(alarm, "rule", None), "measure": getattr(alarm, "measure", None),
            "claimed": getattr(alarm, "claimed", None),
            "expected": getattr(alarm, "expected", None)}


def _beat_facts(rhythm: Any) -> list[dict]:
    if rhythm is None:
        return []
    facts = []
    for position, beat in enumerate(getattr(rhythm, "beats", ()) or ()):
        facts.append({
            "beat": position + 1,
            "x": round(float(beat.x), 2),
            "duration": beat.duration,
            "dots": int(beat.dots),
            "rest": bool(beat.rest),
            "tie": bool(getattr(beat, "tie", False)),
        })
    return facts


def _label_facts(label: Any) -> dict:
    if label is None:
        return {"label": None, "mute": False, "score": 0.0, "margin": 0.0, "abstain": True}
    value = getattr(label, "value", None)
    return {
        "label": None if value is None else str(value),
        "mute": bool(getattr(label, "mute", False)),
        "score": round(float(getattr(label, "score", 0.0) or 0.0), 4),
        "margin": round(float(getattr(label, "margin", 0.0) or 0.0), 4),
        "abstain": value is None,
    }


def _block_facts(tab: Any, measure: int) -> list[dict]:
    if tab is None:
        return []
    blocks = (getattr(tab, "blocks_by_measure", None) or {}).get(measure) or []
    machine = (getattr(tab, "machine_labels_by_measure", None) or {}).get(measure)
    labels = machine if machine is not None else (
        (getattr(tab, "labels_by_measure", None) or {}).get(measure) or []
    )
    facts = []
    for index, block in enumerate(blocks):
        label = labels[index] if index < len(labels) else None
        item = {"block": index + 1, "string": int(block.get("string", 0)),
                "tied": bool(block.get("tied"))}
        item.update(_label_facts(label))
        facts.append(item)
    return facts


def build_correction_facts(
    reads: Sequence[MeasureRead],
    skeleton: Skeleton,
    geometry: Mapping[int, Any] | None,
    tab: Any,
    alarms: Sequence[Any],
    measures: Sequence[int],
) -> dict:
    """机器事实表（JSON 可序列化、确定性、无第一次读数）。"""
    by_index = {read.index: read for read in reads}
    alarms_by_measure: dict[int, list[dict]] = {}
    for alarm in alarms:
        entry = _alarm_dict(alarm)
        measure = entry.get("measure")
        if measure is None:
            continue
        alarms_by_measure.setdefault(int(measure), []).append(
            {"rule": entry["rule"], "claimed": entry["claimed"], "expected": entry["expected"]}
        )
    geometry = geometry or {}
    entries = []
    for measure in sorted({int(value) for value in measures}):
        read = by_index.get(measure)
        if read is None:
            continue
        signature = effective_ts(skeleton.timeSignatures, measure)
        entries.append({
            "measure": measure,
            "expectedTicks": expected_ticks(signature) if signature is not None else None,
            "unreadable": bool(read.unreadable),
            "beats": _beat_facts(geometry.get(measure)),
            "tabBlocks": _block_facts(tab, measure),
            "alarms": alarms_by_measure.get(measure, []),
        })
    return {
        "global": {
            "stringCount": int(skeleton.stringCount),
            "tuning": [int(value) for value in skeleton.tuning],
            "fretCount": int(skeleton.fretCount),
            "clefTranspose": int(skeleton.clefTranspose),
            "timeSignatures": [
                {"measure": ts.measure, "beats": ts.beats, "beatType": ts.beatType}
                for ts in skeleton.timeSignatures
            ],
        },
        "measures": entries,
    }


IntegrationReport = _apply.IntegrationReport
apply_corrections = _apply.apply_corrections
_reject = _apply._reject
_adjacent_tie_source = _apply._adjacent_tie_source
_note_block_pairs = _apply._note_block_pairs
_mute_block_evidence = _apply._mute_block_evidence
_apply_rhythm = _apply._apply_rhythm
_apply_tabs = _apply._apply_tabs
_apply_mute = _apply._apply_mute
_apply_tie = _apply._apply_tie
_post_invariants = _apply._post_invariants
_apply_group = _apply._apply_group
