"""TAB 可疑/失败小节的盲读复读（R-14 / AD-01 的 TAB 子集）。

- 候选：A8b 块数/音数对不上的小节、机器模板 abstain 的块所在小节、模型 unreadable 的小节；
- 复读：用同一个小节裁片、同一套提示，**不携带上一次读数**（盲读）；
- 采纳：复读的 note 数等于机器块数（连音后半允许音数≥块数）才采纳，否则保留原读，
  由调用方决定是否报警。
"""

from __future__ import annotations

from ...kernel.contracts import MeasureRead
from ...measure.align import pair_blocks_to_notes
from .read import TabFacts


def candidate_measures(reads: list[MeasureRead], tab: TabFacts, alarms=None) -> list[int]:
    """需要盲读复读的小节：unreadable + 模板可疑块 + A8b 报警小节。

    注意：只取 **A8b 报警**（不是所有 count 事实）——块/音数差 1 的连音/技巧小节
    不该每首触发几十次复读。
    """
    candidates: set[int] = set()
    for read in reads:
        if read.unreadable:
            candidates.add(read.index)
    for suspect in tab.suspects:
        candidates.add(int(suspect["measure"]))
    for alarm in alarms or []:
        if getattr(alarm, "rule", None) == "A8b":
            candidates.add(int(alarm.measure))
    return sorted(index for index in candidates if index > 0)


def _note_count(read: MeasureRead) -> int:
    return sum(len(beat.notes) for beat in read.beats)


def should_adopt(original: MeasureRead, candidate: MeasureRead | None, tab: TabFacts) -> bool:
    """复读结果是否比原读可信：非空、非 unreadable，且音数与机器块数对得上。"""
    if candidate is None or candidate.unreadable or not candidate.beats:
        return False
    if _note_count(candidate) == 0:
        return False
    if original.unreadable:
        return True
    blocks = tab.blocks_by_measure.get(original.index) or []
    if not blocks:
        return False
    notes = [note for beat in candidate.beats for note in beat.notes]
    block_dicts = [{"string": int(block["string"]), "tied": bool(block["tied"])} for block in blocks]
    if len(notes) == len(blocks):
        return True
    # 允许连音后半没有块：只有"没块又没连音"的音会让块/音数对不上。
    pairs = pair_blocks_to_notes(notes, block_dicts)
    paired_notes = {note_pos for _block_pos, note_pos in pairs}
    for note_pos, note in enumerate(notes):
        if note_pos in paired_notes:
            continue
        if not note.tieFromPrevious:
            return False
    return len({block_pos for block_pos, _note_pos in pairs}) == len(blocks)


def merge_reread(
    reads: list[MeasureRead],
    candidates: dict[int, MeasureRead],
    tab: TabFacts,
) -> tuple[list[MeasureRead], list[int], list[int]]:
    """把复读结果并回 reads；返回 (新 reads, 采纳的小节, 未采纳的小节)。"""
    adopted: list[int] = []
    rejected: list[int] = []
    merged: list[MeasureRead] = []
    for read in reads:
        candidate = candidates.get(read.index)
        if candidate is None:
            merged.append(read)
            continue
        if should_adopt(read, candidate, tab):
            merged.append(candidate)
            adopted.append(read.index)
        else:
            merged.append(read)
            rejected.append(read.index)
    return merged, sorted(adopted), sorted(rejected)
