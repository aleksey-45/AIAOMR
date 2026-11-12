"""音符最终化：去重 → unreadable 隔离 → 全曲 tie 链接 → tie 双向校验（计划 T2）。

纯函数：不改输入、不发事件；去重与断 tie 的结果经 `FinalizeReport` 返回，由 cli 发事件。
所有覆盖（复读、节奏第二意见、机器值）都完成之后，全曲只调用一次。
"""

from __future__ import annotations

from collections.abc import Iterable, Sequence
from dataclasses import dataclass

from ..kernel.contracts import MeasureRead, Skeleton
from ..kernel.ir import Note


@dataclass(frozen=True)
class FinalizeReport:
    """最终化结果：丢弃的同拍同弦重复音数 + 被清掉的单边/错配 tie。"""

    duplicates: int = 0
    tieBroken: tuple[dict, ...] = ()

    def as_dict(self) -> dict:
        """事件/JSON 用的形状（tieBroken 每项：小节、弦号、品数、原因）。"""
        return {
            "duplicates": self.duplicates,
            "tieBroken": [dict(item) for item in self.tieBroken],
        }


def dedupe_beat_notes(reads: list[MeasureRead]) -> tuple[list[MeasureRead], int]:
    """同一拍内同一弦只能一个音（GP5 写不进去）；后来的重复音丢弃并计数。"""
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
    reads: list[MeasureRead], failed: Iterable[int]
) -> list[MeasureRead]:
    """模型复核失败、几何又缺音符的小节：如实记成 unreadable（装配时写成休止小节）。"""
    failed_set = {int(index) for index in failed}
    fixed: list[MeasureRead] = []
    for read in reads:
        gap = any(not beat.rest and not beat.notes for beat in read.beats)
        if read.index in failed_set and gap:
            fixed.append(MeasureRead(index=read.index, printed=read.printed, beats=[],
                                     unreadable=True, multiRest=read.multiRest))
        else:
            fixed.append(read)
    return fixed


def link_ties(reads: Sequence[MeasureRead]) -> None:
    """跨小节 tie：找同弦同品的上一个音，把它的 `tie` 置 True。

    只连能配上的；配不上的目标端标记先保留，等全曲最终化时统一断并记原因
    （读数阶段的值还没被机器对齐修正，这里断会丢信息）。
    """
    previous: dict[int, Note] = {}
    for read in reads:
        for beat in read.beats:
            for note in beat.notes:
                if note.tieFromPrevious:
                    prior = previous.get(note.string)
                    if prior is not None and _same_note(prior, note):
                        prior.tie = True
                previous[note.string] = note


def _same_note(left: Note, right: Note) -> bool:
    return (left.fret, left.pitch) == (right.fret, right.pitch)


def _broken_entry(index: int, note: Note, reason: str) -> dict:
    return {"measure": int(index), "string": int(note.string), "fret": int(note.fret),
            "reason": reason}


def _link_and_validate(reads: Sequence[MeasureRead]) -> tuple[dict, ...]:
    """全曲 tie 链接 + 双向校验：`tie` 与 `tieFromPrevious` 必须两端配对。"""
    broken: list[dict] = []
    previous: dict[int, Note] = {}
    for read in reads:
        for beat in read.beats:
            for note in beat.notes:
                if note.tieFromPrevious:
                    prior = previous.get(note.string)
                    if prior is None:
                        broken.append(_broken_entry(read.index, note, "no_source"))
                        note.tieFromPrevious = False
                    elif not _same_note(prior, note):
                        broken.append(_broken_entry(read.index, note, "mismatch"))
                        note.tieFromPrevious = False
                    else:
                        prior.tie = True
                previous[note.string] = note
    following: dict[int, Note] = {}
    for read in reversed(reads):
        for beat in reversed(read.beats):
            for note in reversed(beat.notes):
                if note.tie:
                    target = following.get(note.string)
                    if (target is None or not target.tieFromPrevious
                            or not _same_note(note, target)):
                        broken.append(_broken_entry(read.index, note, "no_destination"))
                        note.tie = False
                following[note.string] = note
    return tuple(broken)


def finalize_notes(
    reads: list[MeasureRead],
    skeleton: Skeleton | None = None,
    unreadable: Iterable[int] = (),
) -> tuple[list[MeasureRead], FinalizeReport]:
    """全曲音符最终化：dedupe → unreadable 隔离 → 全曲 tie 链接 → tie 双向校验。

    `unreadable` 是模型复核失败的小节号集合；`skeleton.multiRest` 里的显示小节整段透传。
    返回新的读数列表与报告，不改入参。
    """
    working = [read.model_copy(deep=True) for read in reads]
    working, duplicates = dedupe_beat_notes(working)
    working = quarantine_unreadable(working, unreadable)
    multi_rest = {int(section.measure) for section in getattr(skeleton, "multiRest", ()) or ()}
    broken = _link_and_validate([read for read in working if read.index not in multi_rest])
    return working, FinalizeReport(duplicates=duplicates, tieBroken=broken)
