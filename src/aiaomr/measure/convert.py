"""一次模型返回 → 逐小节 `MeasureRead`（规格 §2.4）：弦号换算与结构校验都在这里。

读谱层只负责"把像素变成结构化事实并校验形状"，不判断对错、不补写任何 beat（RD-10）。
弦号换算只在这里发生一次（RD-06b）：模型按 TAB 排版给 1 = 最高音弦，IR 约定 1 =
最低音弦，所以 `ir_string = stringCount - model_string + 1` 是必经的编号换算。
"""

from __future__ import annotations

from ..kernel.contracts import MeasureRead, MeasureTask
from ..kernel.ir import Beat, Digit, Evidence, Note
from .align import geometry_strings
from .schema import ModelResponse, SchemaError


def _assign_geometry(
    measure, blocks: list, string_count: int
) -> list[int | None] | None:
    """模型音 → IR 弦号（几何块优先、缺块时用模型 string）；对不上且无回退返回 None。"""
    all_notes = [note for beat in measure.beats for note in beat.notes]
    geom_strings = geometry_strings(all_notes, blocks, string_count)
    if all_notes and any(value is None for value in geom_strings):
        # 有几何块但对不上，或者根本没有几何块、模型又没给 string：不猜弦号，
        # 只把这一个小节标 unreadable，不拖垮同一张裁片里其它能读的小节。
        has_fallback = not blocks and all(note.string is not None for note in all_notes)
        if not has_fallback:
            return None
    return geom_strings


def _note_of(
    note, assigned: int | None, string_count: int, tuning: list
) -> Note:
    """模型音 → IR 音：定弦号、按调弦+品数算权威音高（F-01），模型的 pitch 只留对账用。"""
    if assigned is not None:
        ir_string = assigned
    elif note.string is not None:
        ir_string = string_count - note.string + 1
    else:
        raise SchemaError("既没有几何弦号，模型也没有给 string")
    if not 1 <= ir_string <= string_count:
        raise SchemaError(f"弦号越界：几何/模型给 {ir_string}，弦数 {string_count}")
    if len(tuning) == string_count:
        pitch = tuning[ir_string - 1] + note.fret
    elif note.pitch is not None:
        pitch = note.pitch
    else:
        raise SchemaError("既没有调弦可算音高，模型也没有给 pitch")
    digit = (
        Digit(value=note.digit, glyphs=len(note.digit), bound=True)
        if note.digit
        else None
    )
    return Note(
        string=ir_string,
        fret=note.fret,
        tie=note.tie,
        tieFromPrevious=note.tieFromPrevious,
        digit=digit,
        techniques=[],
        pitch=pitch,
        pitchClaim=note.pitch,
    )


def _beats_of(
    measure,
    geom_strings: list[int | None],
    string_count: int,
    tuning: list,
    evidence: Evidence,
) -> list[Beat]:
    """一个小节的模型 beat → IR `Beat` 列表。"""
    note_cursor = 0
    beats: list[Beat] = []
    for beat in measure.beats:
        notes: list[Note] = []
        for note in beat.notes:
            assigned = geom_strings[note_cursor]
            note_cursor += 1
            notes.append(_note_of(note, assigned, string_count, tuning))
        beats.append(
            Beat(
                duration=beat.duration,
                dots=beat.dots,
                rest=beat.rest,
                notes=notes,
                prov="read",
                evidence=evidence,
            )
        )
    return beats


def _convert_measure(
    measure,
    blocks: list,
    string_count: int,
    tuning: list,
    evidence: Evidence,
) -> MeasureRead | None:
    """一个小节 → `MeasureRead`；弦号对不上且无回退（应标 unreadable）时返回 None。"""
    geom_strings = _assign_geometry(measure, blocks, string_count)
    if geom_strings is None:
        return None
    return MeasureRead(
        index=measure.index,
        beats=_beats_of(measure, geom_strings, string_count, tuning, evidence),
        unreadable=False,
        printed=measure.printed,
        multiRest=measure.multiRest,
    )


def convert_measures(
    parsed: ModelResponse,
    task: MeasureTask,
    hints: dict,
    multirest: dict[int, int] | None = None,
) -> list[MeasureRead]:
    """模型返回 → 逐小节事实；先校验小节号，再逐小节换算弦号与音高。"""
    expected = [box.index for box in task.measures]
    got = [measure.index for measure in parsed.measures]
    if got != expected:
        raise SchemaError(f"小节号不匹配：请求 {expected}，返回 {got}")

    string_count = int(hints.get("stringCount", 4))
    tuning = hints.get("tuning") or []
    geometry = hints.get("digits") or {}
    evidence = Evidence(
        system=task.system,
        crop=[float(value) for value in task.crop.box],
        call=task.callId,
    )

    reads: list[MeasureRead] = []
    for measure in parsed.measures:
        if measure.unreadable:
            reads.append(
                MeasureRead(
                    index=measure.index,
                    beats=[],
                    unreadable=True,
                    printed=measure.printed,
                    multiRest=measure.multiRest,
                )
            )
            continue
        blocks = geometry.get(measure.index) or geometry.get(str(measure.index)) or []
        converted = _convert_measure(measure, blocks, string_count, tuning, evidence)
        reads.append(
            converted
            if converted is not None
            else MeasureRead(index=measure.index, beats=[], unreadable=True)
        )

    # 多小节休止的计数由 measure.multirest 单独读出，覆盖模型在裁片里给的默认值；
    # 系统裁片本身仍是 RD-11 的 2 格外拓。
    if multirest:
        reads = [
            read.model_copy(update={"multiRest": multirest[read.index]})
            if read.index in multirest
            else read
            for read in reads
        ]
    return reads
