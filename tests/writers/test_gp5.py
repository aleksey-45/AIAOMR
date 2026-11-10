"""GP5 写出的测试（规格 §4.3、E-01..E-04；计划任务 11 的四个用例）。"""

from __future__ import annotations

from datetime import datetime, timezone
from pathlib import Path

import guitarpro as gp
import pytest

from aiaomr.kernel.errors import ErrorCode
from aiaomr.kernel.ir import (
    Beat,
    Evidence,
    IR,
    KeySignature,
    Measure,
    Meta,
    Note,
    Score,
    SkeletonProvenance,
    Source,
    Structure,
    TimeSignature,
)
from aiaomr.writers.base import WriterError
from aiaomr.writers.gp5.writer import GP5Writer

EVIDENCE = Evidence(system=1, crop=[0, 0, 10, 10], call="c1")


def note(string: int = 1, fret: int = 3) -> Note:
    return Note(string=string, fret=fret, tie=False, tieFromPrevious=False,
                techniques=[], pitch=28 + fret, pitchClaim=None)


def beat(duration: str = "quarter", notes: list[Note] | None = None,
         dots: int = 0, rest: bool = False) -> Beat:
    return Beat(duration=duration, dots=dots, rest=rest, notes=notes or [],
                prov="read", evidence=EVIDENCE)


def measure(index: int, beats: list[Beat] | None = None, rest: bool = False) -> Measure:
    return Measure(index=index, printed=None, rest=rest, multiRest=1, beats=beats or [])


def make_ir(measures: list[Measure], title: str = "测试曲", *,
            signatures: list[TimeSignature] | None = None,
            key_signatures: list | None = None) -> IR:
    return IR(
        meta=Meta(provider="stub", model="stub", promptVersion="p0", schemaVersion="3.0",
                  generatedAt=datetime.now(timezone.utc)),
        source=Source(**{"class": 3}, kind="image", files=[], inputSha256=""),
        score=Score(
            title=title, artist="测试作者", tabber="", tuning=[28, 33, 38, 43], stringCount=4,
            timeSignatures=(
                [TimeSignature(measure=1, beats=4, beatType=4)]
                if signatures is None else signatures
            ),
            keySignatures=key_signatures or [], tempos=[], clefTranspose=-12, fretCount=24,
        ),
        skeletonProvenance=SkeletonProvenance(
            timeSignatures="read", tuning="read", keySignatures="defaulted",
            tempos="defaulted", title="filename", artist="empty",
        ),
        measures=measures, structure=Structure(), judgements=[], build=None,
    )


def four_quarters(notes: list[Note] | None = None) -> list[Beat]:
    notes = notes or [note()]
    return [beat(notes=[notes[0]])] + [beat(notes=[note()]) for _ in range(3)]


def test_roundtrip_is_ok_and_notes_survive(tmp_path: Path) -> None:
    ir = make_ir([measure(1, beats=four_quarters()), measure(2, rest=True)])
    writer = GP5Writer()
    path = tmp_path / "out.gp5"

    report = writer.write(ir, str(path))

    assert report.roundtrip == "OK"
    assert report.measures == 2
    assert path.exists() and path.stat().st_size > 0
    song = gp.parse(str(path), encoding="cp936")
    assert song.title == "测试曲"
    assert len(song.tracks[0].measures) == 2
    played = song.tracks[0].measures[0].voices[0].beats
    assert len(played) == 4
    assert len(played[0].notes) == 1


def test_string_mapping_happens_only_here(tmp_path: Path) -> None:
    """IR 第 1 弦 = 最低音弦；写进 gp5 后要变成第 4 弦 = 最高音弦。"""
    ir = make_ir([measure(1, beats=four_quarters([note(string=1, fret=7)]))])
    path = tmp_path / "mapping.gp5"

    GP5Writer().write(ir, str(path))

    song = gp.parse(str(path), encoding="cp936")
    parsed = song.tracks[0].measures[0].voices[0].beats[0].notes[0]
    assert parsed.string == 4
    assert parsed.value == 7


def test_unknown_duration_is_rejected(tmp_path: Path) -> None:
    """dots=2 暂不支持（§4.3）：校验失败，且不许留下半个文件。"""
    beats = [beat(dots=2)] + [beat() for _ in range(3)]
    ir = make_ir([measure(1, beats=beats)])
    path = tmp_path / "bad.gp5"

    with pytest.raises(WriterError) as excinfo:
        GP5Writer().write(ir, str(path))

    assert excinfo.value.code is ErrorCode.E_BUILD_VALIDATE
    assert not path.exists()


def test_non_cp936_title_is_refused(tmp_path: Path) -> None:
    ir = make_ir([measure(1, beats=four_quarters())], title="吉他🎸")
    path = tmp_path / "cjk.gp5"

    with pytest.raises(WriterError) as excinfo:
        GP5Writer().write(ir, str(path))

    assert excinfo.value.code is ErrorCode.E_BUILD_VALIDATE
    assert not path.exists()


def test_bar_duration_mismatch_still_writes(tmp_path: Path) -> None:
    """小节时值合计对不上拍号是 A1 报警，不是写出阻断（报警不阻断，F-04）。"""
    ir = make_ir([measure(1, beats=[beat(notes=[note()]) for _ in range(3)])])
    path = tmp_path / "short.gp5"

    report = GP5Writer().write(ir, str(path))

    assert report.roundtrip == "OK"
    assert path.exists()
    assert gp.parse(str(path), encoding="cp936").tracks[0].measures[0].voices[0].beats


def test_missing_time_signature_defaults_to_4_4(tmp_path: Path) -> None:
    """没有生效拍号时按 4/4 写出并记 warning，不让整首失败。"""
    ir = make_ir([measure(1, beats=four_quarters())], signatures=[])
    path = tmp_path / "no_ts.gp5"

    report = GP5Writer().write(ir, str(path))

    assert report.roundtrip == "OK"
    assert report.warnings
    song = gp.parse(str(path), encoding="cp936")
    assert song.measureHeaders[0].timeSignature.numerator == 4


def test_time_signature_change_is_written(tmp_path: Path) -> None:
    signatures = [TimeSignature(measure=1, beats=4, beatType=4),
                  TimeSignature(measure=2, beats=2, beatType=4)]
    ir = make_ir(
        [measure(1, beats=four_quarters()),
         measure(2, beats=[beat(notes=[note()]), beat(notes=[note()])])],
        signatures=signatures,
    )
    path = tmp_path / "ts.gp5"

    GP5Writer().write(ir, str(path))

    song = gp.parse(str(path), encoding="cp936")
    headers = song.measureHeaders
    assert headers[1].timeSignature.numerator == 2


def test_tie_marks_only_the_continuation_note(tmp_path: Path) -> None:
    """GP5 里延音只在"接上一条"的那条记 tie；起点是普通音符（E-02、§4.3）。

    起点也记 tie 的话，PyGuitarPro 重读时按延音链取品数，往返核对会报不一致。
    """
    first = note(string=1, fret=3)
    first.tie = True
    second = Note(string=1, fret=3, tie=False, tieFromPrevious=True,
                  techniques=[], pitch=31, pitchClaim=None)
    ir = make_ir([measure(1, [beat("half", [first])]), measure(2, [beat("half", [second])])])
    path = tmp_path / "tie.gp5"

    report = GP5Writer().write(ir, str(path))

    assert report.roundtrip == "OK"
    song = gp.parse(str(path), encoding="cp936")
    beats = [b for m in song.tracks[0].measures for b in m.voices[0].beats]
    # GP5 文件里"普通音符"的类型字节是 0，PyGuitarPro 把它命名成 NoteType.rest，
    # 只是命名问题；延音是 2（NoteType.tie）。真实 GP5（打上花火.gp5）也是这样。
    assert beats[0].notes[0].type != gp.NoteType.tie
    assert beats[1].notes[0].type == gp.NoteType.tie
    assert beats[1].notes[0].value == 3


def test_dead_note_is_written_with_dead_type(tmp_path) -> None:
    """闷音 X（dead_note）写成 GP5 的 note type 3（§3.4），品数用 0 占位、没有音高。"""
    dead = Note(string=2, fret=0, techniques=["dead_note"], pitch=None)
    ir = make_ir([measure(1, [beat(notes=[dead])])])
    path = tmp_path / "dead.gp5"

    GP5Writer().write(ir, str(path))

    song = gp.parse(str(path), encoding="cp936")
    written = song.tracks[0].measures[0].voices[0].beats[0].notes[0]
    assert written.type == gp.NoteType.dead
    assert written.value == 0


def test_flat_key_signature_is_mapped(tmp_path) -> None:
    """骨架给 BbMajor；PyGuitarPro 只认 BMajorFlat，写出前要映射。"""
    ir = make_ir([measure(1, [beat(notes=[note()])])],
                 key_signatures=[KeySignature(measure=1, key="BbMajor")])
    path = tmp_path / "flat.gp5"

    GP5Writer().write(ir, str(path))

    song = gp.parse(str(path), encoding="cp936")
    assert song.measureHeaders[0].keySignature == gp.KeySignature.BMajorFlat


def test_unknown_key_signature_is_rejected(tmp_path) -> None:
    ir = make_ir([measure(1, [beat(notes=[note()])])],
                 key_signatures=[KeySignature(measure=1, key="HMajor")])

    with pytest.raises(WriterError) as excinfo:
        GP5Writer().write(ir, str(tmp_path / "bad.gp5"))

    assert excinfo.value.code is ErrorCode.E_BUILD_VALIDATE


def test_slide_techniques_are_written_as_note_effects(tmp_path: Path) -> None:
    """§3.4 滑弦枚举 → GP5 note effect（roundtrip 读回 effect.slides）。"""
    techniques = ["slide_in_from_below", "slide_in_from_above",
                  "slide_out_down", "slide_out_up"]
    beats = [beat(notes=[note().model_copy(update={"techniques": [tech]})])
             for tech in techniques]
    ir = make_ir([measure(1, beats=beats)])
    path = tmp_path / "slides.gp5"

    GP5Writer().write(ir, str(path))

    song = gp.parse(str(path), encoding="cp936")
    got = [n for v in song.tracks[0].measures[0].voices for b in v.beats for n in b.notes]
    assert [list(n.effect.slides) for n in got] == [
        [gp.SlideType.intoFromBelow],
        [gp.SlideType.intoFromAbove],
        [gp.SlideType.outDownwards],
        [gp.SlideType.outUpwards],
    ]


def test_duplicate_string_in_beat_is_rejected(tmp_path: Path) -> None:
    """同一拍同弦两个音 GP5 表达不了：写出前校验应报错，不产出坏文件。"""
    beats = [beat(notes=[note(string=1, fret=3), note(string=1, fret=5)])]
    ir = make_ir([measure(1, beats=beats)])
    with pytest.raises(WriterError) as excinfo:
        GP5Writer().write(ir, str(tmp_path / "bad.gp5"))
    assert excinfo.value.code is ErrorCode.E_BUILD_VALIDATE
