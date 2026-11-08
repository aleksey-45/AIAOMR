"""纠错采纳层（L3，计划 T6）：机器事实表构造 + 机器不变量采纳/拒绝。

职责：
- `build_correction_facts`：把机器证据（逐拍几何节奏、TAB 数字块候选、报警 claim/expected、
  全局约束）整理成给 L2 的文本事实表。**不含第一次读出的音符**（盲读独立性）。
- `apply_corrections`：受限 correction 的采纳规则。改完的读数必须通过机器不变量
  （tick 和、TAB 块数/同弦、tie 配对）才替换原读；否则整组拒绝、原读保留并给出原因
  （报警由调用方重算，本模块纯函数、不改入参、不发事件）。
"""

from __future__ import annotations

from collections.abc import Mapping, Sequence
from dataclasses import dataclass
from typing import Any

from ..kernel.contracts import MeasureRead, Skeleton
from ..kernel.ir import Note
from ..measure.align import pair_blocks_to_notes
from ..measure.correction import Correction
from .verify.invariants import effective_ts, expected_ticks, ticks_of


@dataclass(frozen=True)
class IntegrationReport:
    """采纳结果：被采纳的小节、实际写回的字段、被拒绝的字段与原因。"""

    adopted: tuple[int, ...] = ()
    applied: tuple[dict[str, Any], ...] = ()
    rejected: tuple[dict[str, Any], ...] = ()

    def as_dict(self) -> dict:
        """事件/JSON 用的形状。"""
        return {
            "adopted": list(self.adopted),
            "applied": [dict(item) for item in self.applied],
            "rejected": [dict(item) for item in self.rejected],
        }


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


def _reject(item: Correction, reason: str) -> dict:
    return {"measure": item.measure, "beat": item.beat, "field": item.field,
            "value": item.value, "reason": reason}


def _expected_ticks(skeleton: Skeleton, measure: int) -> int | None:
    signature = effective_ts(skeleton.timeSignatures, measure)
    return None if signature is None else expected_ticks(signature)


def _adjacent_tie_source(
    measure_read: MeasureRead, working_before: Sequence[MeasureRead],
    beat_position: int, note: Note,
) -> bool:
    """紧邻前一拍（同小节上一拍，或上一小节最后一拍）是否有同弦同品的源音。"""
    previous_beat = None
    if beat_position > 0:
        previous_beat = measure_read.beats[beat_position - 1]
    elif working_before:
        previous = working_before[-1]
        if previous.beats:
            previous_beat = previous.beats[-1]
    if previous_beat is None:
        return False
    return any(candidate.string == note.string and candidate.fret == note.fret
               for candidate in previous_beat.notes)


def _note_block_pairs(
    original: MeasureRead, tab_blocks: Mapping[int, list[dict]] | None,
) -> dict[tuple[int, int], dict]:
    """该小节每个 note（beat, note 位置）→ 配对的 TAB 块；没块/未配对的不在表里。"""
    blocks = (tab_blocks or {}).get(original.index) or []
    if not blocks:
        return {}
    flat: list[Note] = []
    flat_to_key: dict[int, tuple[int, int]] = {}
    for beat_index, beat in enumerate(original.beats):
        for note_position, note in enumerate(beat.notes):
            flat_to_key[len(flat)] = (beat_index, note_position)
            flat.append(note)
    pairs = pair_blocks_to_notes(
        flat,
        [{"string": int(block.get("string", 0)), "tied": bool(block.get("tied"))}
         for block in blocks],
    )
    paired: dict[tuple[int, int], dict] = {}
    for block_position, note_position in pairs:
        key = flat_to_key.get(note_position)
        if key is not None:
            paired[key] = blocks[block_position]
    return paired


def _a4b_solution_evidence(note: Note, was_tied: bool) -> bool:
    """A4b 的合法解：该音位置本来就没有数字块、也不是连音后半（无数字音头）。"""
    return note.digit is None and not was_tied


def _apply_group(
    original: MeasureRead,
    items: Sequence[Correction],
    skeleton: Skeleton,
    tab_blocks: Mapping[int, list[dict]] | None,
    working_before: Sequence[MeasureRead],
) -> tuple[MeasureRead | None, str | None]:
    """把一组修正应用到一个小节的副本上；返回 (新读数, 拒绝原因)。

    tie 的证据与相邻源一律对**原始读**计算：本组自己的字段修改不能给 tie 提供证据。
    """
    copy = original.model_copy(deep=True)
    original_notes = [[note.model_copy(deep=True) for note in beat.notes]
                      for beat in original.beats]
    paired_blocks = _note_block_pairs(original, tab_blocks)
    touched: set[str] = set()
    rest_touched: set[int] = set()
    original_rest = [beat.rest for beat in original.beats]
    for item in items:
        if not 1 <= int(item.beat) <= len(copy.beats):
            return None, "invalid_beat"
        beat_index = int(item.beat) - 1
        beat = copy.beats[beat_index]
        if item.field in ("duration", "dots", "rest"):
            if item.field == "duration":
                beat.duration = item.value
            elif item.field == "dots":
                beat.dots = int(item.value)
            else:
                value = bool(item.value)
                if value and beat.notes:
                    return None, "rest_with_notes"
                if not value and not beat.notes:
                    return None, "rest_without_notes"
                beat.rest = value
                rest_touched.add(beat_index)
            touched.add("rhythm")
        elif item.field in ("string", "fret"):
            if len(beat.notes) != 1:
                return None, "chord_ambiguous" if beat.notes else "invalid_target"
            note = beat.notes[0]
            if item.field == "string":
                value = int(item.value)
                if not 1 <= value <= int(skeleton.stringCount):
                    return None, "string_out_of_range"
                note.string = value
            else:
                value = int(item.value)
                if not 0 <= value <= int(skeleton.fretCount):
                    return None, "fret_out_of_range"
                note.fret = value
            touched.add("tabs")
        else:
            for note_position, note in enumerate(beat.notes):
                if note_position >= len(original_notes[beat_index]):
                    return None, "invalid_target"
                original_note = original_notes[beat_index][note_position]
                was_tied = bool(original_note.tieFromPrevious)
                if not bool(item.value):
                    if was_tied:
                        return None, "tie_clear_unsupported"  # 只允许 no-op 清除
                    continue
                block = paired_blocks.get((beat_index, note_position))
                tied_evidence = bool(
                    block is not None and block.get("tied")
                    and int(block.get("string", 0)) == original_note.string
                )
                if not tied_evidence and not _a4b_solution_evidence(original_note, was_tied):
                    return None, "tie_no_evidence"
                if not _adjacent_tie_source(original, working_before, beat_index, original_note):
                    return None, "tie_no_adjacent_source"
                note.tieFromPrevious = True
            touched.add("tie")
    for index, beat in enumerate(copy.beats):
        if beat.rest and beat.notes:
            return None, "rest_with_notes"
        if not beat.rest and not beat.notes and index in rest_touched:
            return None, "rest_without_notes"
    expected = _expected_ticks(skeleton, original.index)
    if "rhythm" in touched and expected is not None:
        if sum(ticks_of(beat) for beat in copy.beats) != expected:
            return None, "tick_sum_mismatch"
    if "tabs" in touched:
        blocks = (tab_blocks or {}).get(original.index) or []
        if not blocks:
            return None, "no_tab_evidence"
        notes = [note for beat in copy.beats for note in beat.notes]
        block_dicts = [{"string": int(block.get("string", 0)),
                        "tied": bool(block.get("tied"))} for block in blocks]
        pairs = pair_blocks_to_notes(notes, block_dicts)
        if len(pairs) != len(notes) or len({block for block, _note in pairs}) != len(blocks):
            return None, "pair_mismatch"
        for block_position, note_position in pairs:
            if notes[note_position].string != int(blocks[block_position].get("string", 0)):
                return None, "pair_mismatch"
    return copy, None


def apply_corrections(
    reads: Sequence[MeasureRead],
    corrections: Sequence[Correction],
    *,
    skeleton: Skeleton,
    tab_blocks: Mapping[int, list[dict]] | None = None,
) -> tuple[list[MeasureRead], IntegrationReport]:
    """受限修正 → 机器不变量校验 → 采纳或整组拒绝（不改入参）。"""
    working = [read.model_copy(deep=True) for read in reads]
    # tie 的跨小节相邻源必须对"本批开始前的原始读"：同批先采纳的修正不能给后面的 tie 当证据。
    original_working = [read.model_copy(deep=True) for read in working]
    positions = {read.index: position for position, read in enumerate(working)}
    groups: dict[int, list[Correction]] = {}
    rejected: list[dict] = []
    for item in corrections:
        if int(item.measure) not in positions:
            rejected.append(_reject(item, "unknown_measure"))
            continue
        groups.setdefault(int(item.measure), []).append(item)
    adopted: list[int] = []
    applied: list[dict] = []
    for measure in sorted(groups):
        items = groups[measure]
        position = positions[measure]
        new_read, reason = _apply_group(
            working[position], items, skeleton, tab_blocks, original_working[:position])
        if new_read is None:
            rejected.extend(_reject(item, reason or "rejected") for item in items)
            continue
        working[position] = new_read
        adopted.append(measure)
        applied.extend({"measure": measure, "beat": item.beat, "field": item.field,
                        "value": item.value, "reason": item.reason} for item in items)
    return working, IntegrationReport(
        adopted=tuple(adopted), applied=tuple(applied), rejected=tuple(rejected))
