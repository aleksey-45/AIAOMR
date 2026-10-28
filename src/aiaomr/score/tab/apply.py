"""装配前用机器读的 TAB 值覆盖模型 fret/digit/pitch（R-14、§5.2 TAB 机器读）。

规则：块值优先，abstain 保留模型值（不猜）；闷音 `X` → `dead_note`（只有品数占位
`fret=0`、无音高）；块数比音数少时连音后半继承前一个音；机器改值后 `tieFromPrevious`
必须接同弦同品的上一个音，否则断开 tie（不写非法延音）。
"""

from __future__ import annotations

from ...kernel.contracts import Beat, MeasureRead
from ...kernel.ir import Digit, Note
from ...measure.align import pair_blocks_to_notes
from ..locate.tab.glyphs import BlockValue, MUTE_LABEL
from .facts import TabFacts


def _simple_matches(
    notes: list[Note], blocks: list[dict], labels: list[BlockValue | None]
) -> dict[int, tuple[int, int | None, bool]]:
    """块数 = 音数且都没有连音标记：逐位置直接配（abstain 块跳过）。"""
    matches: dict[int, tuple[int, int | None, bool]] = {}
    for index, label in enumerate(labels[: len(notes)]):
        if label is None:
            continue
        if label.mute:
            matches[index] = (index, None, True)
        elif label.value is not None:
            matches[index] = (index, int(label.value), False)
    return matches


def _matched_values(
    notes: list[Note], blocks: list[dict], labels: list[BlockValue | None]
) -> dict[int, tuple[int, int | None, bool]]:
    """音下标 → `(块下标, 品数|None, 是否闷音)`；按块/音数是否一致选简单或单调对齐。"""
    simple = (
        len(blocks) == len(notes)
        and not any(block["tied"] for block in blocks)
        and not any(note.tieFromPrevious for note in notes)
    )
    if simple:
        return _simple_matches(notes, blocks, labels)
    block_dicts = [{"string": int(block["string"]), "tied": bool(block["tied"])}
                   for block in blocks]
    matches: dict[int, tuple[int, int | None, bool]] = {}
    for block_pos, note_pos in pair_blocks_to_notes(notes, block_dicts):
        label = labels[block_pos] if block_pos < len(labels) else None
        if label is None:
            continue
        if label.mute:
            matches[note_pos] = (block_pos, None, True)
        elif label.value is not None:
            matches[note_pos] = (block_pos, int(label.value), False)
    return matches


def _dead_note(note: Note, block: dict) -> Note:
    """闷音只写品数占位（0）、没有音高；techniques 记 §3.4 的 dead_note。"""
    techniques = list(dict.fromkeys([*note.techniques, "dead_note"]))
    return note.model_copy(update={
        "fret": 0,
        "pitch": None,
        "pitchClaim": None,
        "digit": Digit(value=MUTE_LABEL, glyphs=int(block["glyphs"]), bound=True),
        "techniques": techniques,
    })


def _valued_note(note: Note, value: int, block: dict, tuning: list[int] | None) -> Note:
    """数字块 → 用机器值写 fret/digit/pitch（有调弦时音高由调弦 + 品数算）。"""
    pitch = note.pitch
    if tuning and 1 <= note.string <= len(tuning):
        pitch = tuning[note.string - 1] + int(value)
    return note.model_copy(update={
        "fret": int(value),
        "pitch": pitch,
        "digit": Digit(value=str(value), glyphs=int(block["glyphs"]), bound=True),
    })


def _tied_after_previous(note: Note, previous: Note | None) -> Note:
    """连音后半没有新数字块时继承前一个音（弦号/品数/音高），digit 留空。"""
    if not (note.tieFromPrevious and previous is not None):
        return note
    return note.model_copy(update={
        "string": previous.string,
        "fret": previous.fret,
        "pitch": previous.pitch,
        "digit": None,
        "tieFromPrevious": True,
    })


def _with_broken_tie(note: Note, previous: Note | None) -> Note:
    """连音必须接同弦同品的上一个音；机器改值后不同高就断开 tie。"""
    if note.tieFromPrevious and (
        previous is None
        or (previous.string, previous.fret) != (note.string, note.fret)
    ):
        return note.model_copy(update={"tieFromPrevious": False})
    return note


def _rewrite_note(
    note: Note,
    match: tuple[int, int | None, bool] | None,
    blocks: list[dict],
    previous: Note | None,
    tuning: list[int] | None,
) -> Note:
    """按机器匹配改写一个音，并做 tie 一致性收尾。"""
    if match is None:
        new_note = _tied_after_previous(note, previous)
    else:
        block_pos, value, dead = match
        block = blocks[block_pos]
        new_note = _dead_note(note, block) if dead else _valued_note(note, int(value), block, tuning)
    return _with_broken_tie(new_note, previous)


def _rewrite_read(
    read: MeasureRead,
    blocks: list[dict],
    matches: dict[int, tuple[int, int | None, bool]],
    tuning: list[int] | None,
) -> MeasureRead:
    """逐拍逐音改写一个 `MeasureRead`。"""
    cursor = 0
    previous: Note | None = None
    beats: list[Beat] = []
    for beat in read.beats:
        new_notes: list[Note] = []
        for note in beat.notes:
            match = matches.get(cursor)
            cursor += 1
            new_note = _rewrite_note(note, match, blocks, previous, tuning)
            new_notes.append(new_note)
            previous = new_note
        beats.append(beat.model_copy(update={"notes": new_notes}))
    return read.model_copy(update={"beats": beats})


def apply_machine_values(
    reads: list[MeasureRead],
    tab: TabFacts,
    tuning: list[int] | None = None,
) -> list[MeasureRead]:
    """装配前：用机器读的 TAB 值覆盖模型 fret/digit/pitch，返回改写后的读数列表。"""
    out: list[MeasureRead] = []
    for read in reads:
        if read.unreadable or not read.beats:
            out.append(read)
            continue
        blocks = tab.blocks_by_measure.get(read.index) or []
        labels = tab.machine_labels_by_measure.get(read.index) or []
        notes = [note for beat in read.beats for note in beat.notes]
        if not blocks or not labels or not notes:
            out.append(read)
            continue
        matches = _matched_values(notes, blocks, labels)
        if not matches:
            out.append(read)
            continue
        out.append(_rewrite_read(read, blocks, matches, tuning))
    return out
