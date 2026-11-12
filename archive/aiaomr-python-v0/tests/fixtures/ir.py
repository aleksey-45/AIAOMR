"""IR/契约对象的最小合法工厂：`note`/`beat`/`read_of`/`skeleton`。

原先散在各测试文件里的 `_note`/`_beat`/`_read`/`skeleton` 复制件上提到这里；默认值取
出现最多的那组，差异靠关键字参数表达（例如 `digit=None` 表示谱面没印数字）。
"""

from __future__ import annotations

from collections.abc import Sequence

from aiaomr.kernel.contracts import MeasureRead, Skeleton
from aiaomr.kernel.ir import (
    Beat,
    Digit,
    Evidence,
    KeySignature,
    Note,
    SkeletonProvenance,
    Tempo,
    TimeSignature,
)

#: 通用证据：合成读数的坐标/调用号不参与断言时复用。
EVIDENCE = Evidence(system=1, crop=[0, 0, 10, 10], call="c1")


def note(
    string: int = 2,
    fret: int = 3,
    *,
    digit: str | Digit | None = "3",
    glyphs: int = 1,
    bound: bool = True,
    tie: bool = False,
    tie_from_previous: bool = False,
    techniques: Sequence[str] = (),
    pitch: int | None = 36,
    pitch_claim: int | None = None,
    **overrides,
) -> Note:
    """造一个音；`digit=None` 表示谱面没印数字（abstain 路径）。

    `**overrides` 按 `Note` 字段名直传（如 `tieFromPrevious=`/`digit=Digit(...)`），
    给"要求逐字段精确"的测试留口子；与上面具名参数同名时以后者为准。
    """
    if digit is None or isinstance(digit, Digit):
        digit_model = digit
    else:
        digit_model = Digit(value=digit, glyphs=glyphs, bound=bound)
    data = {
        "string": string,
        "fret": fret,
        "tie": tie,
        "tieFromPrevious": tie_from_previous,
        "digit": digit_model,
        "techniques": list(techniques),
        "pitch": pitch,
        "pitchClaim": pitch_claim,
    }
    data.update(overrides)
    return Note(**data)


def beat(
    duration: str = "quarter",
    *,
    dots: int = 0,
    rest: bool = False,
    notes: Sequence[Note] | None = None,
    prov: str = "read",
    evidence: Evidence = EVIDENCE,
) -> Beat:
    """造一拍；默认一个音，差异用 `notes=`/`rest=` 表达。"""
    return Beat(
        duration=duration,
        dots=dots,
        rest=rest,
        notes=list(notes or []),
        prov=prov,
        evidence=evidence,
    )


def read_of(measure: int, *beats: Beat, **fields) -> MeasureRead:
    """造一次小节读数；`index` 之外的字段（`unreadable`/`printed`/`multiRest`）直传。"""
    return MeasureRead(index=measure, beats=list(beats), **fields)


def durations_read(
    measure: int,
    durations: Sequence[str],
    *,
    digit: bool = True,
    note_factory=note,
) -> MeasureRead:
    """每拍一个音的读数：按 `durations` 逐拍造 `Beat`（复读/阈值类测试最常用）。"""
    return read_of(
        measure,
        *[
            beat(duration, notes=[note_factory(digit="3" if digit else None)])
            for duration in durations
        ],
    )


def skeleton(
    *signatures: TimeSignature,
    tuning: Sequence[int] = (43, 38, 33, 28),
    string_count: int = 4,
    title: str = "T",
    artist: str = "A",
    key_signatures: Sequence[KeySignature] = (),
    tempos: Sequence[Tempo] = (),
    time_provenance: str = "defaulted",
    tuning_provenance: str = "derived",
    key_provenance: str = "defaulted",
    tempo_provenance: str = "defaulted",
    title_provenance: str = "filename",
    artist_provenance: str = "empty",
    multi_rest: Sequence = (),
    clef_transpose: int = -12,
) -> Skeleton:
    """造一个骨架；`signatures` 直接当拍号表，来源字段默认"全默认"。"""
    return Skeleton(
        timeSignatures=list(signatures),
        keySignatures=list(key_signatures),
        tempos=list(tempos),
        tuning=list(tuning),
        stringCount=string_count,
        title=title,
        artist=artist,
        provenance=SkeletonProvenance(
            timeSignatures=time_provenance,
            tuning=tuning_provenance,
            keySignatures=key_provenance,
            tempos=tempo_provenance,
            title=title_provenance,
            artist=artist_provenance,
        ),
        multiRest=list(multi_rest),
        clefTranspose=clef_transpose,
    )
