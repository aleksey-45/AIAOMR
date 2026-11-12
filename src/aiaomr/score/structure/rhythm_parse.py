"""P3a 小节节奏候选选择（纯函数，不写 IR）：硬约束校验 + 几何优先 + 模型兜底。

口径（spec-structural-scoring §2.1/§3/§6，plan P3a）：
- 每个候选读数先转成 `ParsedBeat`（时值/附点/休止/音数/连音后半），只做硬约束校验；
- 几何是机器主判：几何通过校验就接受几何，即使模型也自洽或两者结构不同；
- 模型只在几何不通过/缺失时作兜底，且必须自己通过同一套校验；
- 两者都不通过 → abstain（`no_valid_candidate`），不合成、不补拍；
- TAB 约束按"攻击 onset 数"接（非 tied 块按 x 聚类后在 `read_merge` 侧算），
  `tab_blocks=0/None` 视为无信息不校验。
"""

from __future__ import annotations

from dataclasses import dataclass

from ...kernel.contracts import MeasureRead
from ..verify.invariants import ticks_of_duration

ACCEPTED_GEOMETRY = "accepted_geometry"
ACCEPTED_MODEL = "accepted_model"
ABSTAINED = "abstained"
#: 决策闭集（`read.parse` 事件与 `judgements.readParse` 按字面量消费）。
DECISIONS = frozenset({ACCEPTED_GEOMETRY, ACCEPTED_MODEL, ABSTAINED})

SUM_MISMATCH = "sum_mismatch"
DURATION_UNKNOWN = "duration_unknown"
EMPTY_BEAT = "empty_beat"
REST_WITH_NOTES = "rest_with_notes"
TAB_ONSET_MISMATCH = "tab_onset_mismatch"
#: 硬约束违反码闭集；abstain 的 evidence 只带这些码（外加 `<source>:missing`）。
VIOLATIONS = frozenset({
    SUM_MISMATCH, DURATION_UNKNOWN, EMPTY_BEAT, REST_WITH_NOTES, TAB_ONSET_MISMATCH,
})

#: 无解弃权的原因码（闭集；`RhythmParse.reason` 只在这里取）。
NO_VALID_CANDIDATE = "no_valid_candidate"

GEOMETRY = "geometry"
MODEL = "model"
#: 候选来源闭集。
SOURCES = (GEOMETRY, MODEL)


@dataclass(frozen=True)
class ParsedBeat:
    """一拍的结构事实：只留硬约束需要的字段（不携带弦品/坐标）。"""

    duration: str | None
    dots: int = 0
    rest: bool = False
    notes: int = 0
    tie_from_previous: bool = False

    @property
    def attacks(self) -> bool:
        """这一拍是否重新发声：有音符、且没有任何音是连音后半。"""
        return self.notes > 0 and not self.tie_from_previous


@dataclass(frozen=True)
class ParseCandidate:
    """一个小节的一种候选读法；`source` 只取 `SOURCES`。"""

    source: str
    beats: tuple[ParsedBeat, ...]


@dataclass(frozen=True)
class RhythmParse:
    """一个小节的解析结论；accepted 时 `beats` 非空，abstained 时 `beats=None`。"""

    measure: int
    decision: str
    reason: str | None
    beats: tuple[ParsedBeat, ...] | None
    evidence: tuple[str, ...]


def beats_of(read: MeasureRead | None) -> tuple[ParsedBeat, ...]:
    """`MeasureRead` → `ParsedBeat` 元组；`None` 或空读数返回空元组（= 无候选）。"""
    if read is None:
        return ()
    return tuple(
        ParsedBeat(
            duration=beat.duration,
            dots=int(beat.dots),
            rest=bool(beat.rest),
            notes=len(beat.notes),
            tie_from_previous=any(note.tieFromPrevious for note in beat.notes),
        )
        for beat in read.beats
    )


def ticks_of(beats: tuple[ParsedBeat, ...]) -> int:
    """拍和（1/32 拍 = 1 tick）；duration 未知的拍按 0 计，由 `duration_unknown` 单独报。"""
    return sum(
        ticks_of_duration(beat.duration, beat.dots)
        for beat in beats
        if beat.duration is not None
    )


def validate_candidate(
    beats: tuple[ParsedBeat, ...],
    expected_ticks: int | None,
    *,
    tab_blocks: int | None,
) -> tuple[str, ...]:
    """硬约束校验：返回违反码元组（按出现顺序去重），空元组 = 通过。

    `expected_ticks=None`（拍号缺失）时跳过拍和校验；`tab_blocks` 为 0/None 视为
    TAB 无信息，不校验攻击拍数。
    """
    violations: list[str] = []
    unknown_duration = False
    for beat in beats:
        if beat.duration is None:
            unknown_duration = True
            violations.append(DURATION_UNKNOWN)
        if beat.rest and beat.notes:
            violations.append(REST_WITH_NOTES)
        if not beat.rest and not beat.notes:
            violations.append(EMPTY_BEAT)
    if (
        beats
        and not unknown_duration
        and expected_ticks is not None
        and ticks_of(beats) != expected_ticks
    ):
        violations.append(SUM_MISMATCH)
    if tab_blocks:
        attacks = sum(1 for beat in beats if beat.attacks)
        if attacks != tab_blocks:
            violations.append(TAB_ONSET_MISMATCH)
    return tuple(dict.fromkeys(violations))


def _evidence(source: str, violations: tuple[str, ...]) -> tuple[str, ...]:
    if not violations:
        return (f"{source}:valid",)
    return tuple(f"{source}:{code}" for code in violations)


def _check(
    source: str, read: MeasureRead | None, expected_ticks: int | None,
    tab_blocks: int | None,
) -> tuple[ParseCandidate | None, tuple[str, ...]]:
    """候选读数 → (候选, evidence)；空读数/None 记 `<source>:missing`，不当成空小节。"""
    beats = beats_of(read)
    if not beats:
        return None, (f"{source}:missing",)
    candidate = ParseCandidate(source=source, beats=beats)
    violations = validate_candidate(beats, expected_ticks, tab_blocks=tab_blocks)
    return (candidate if not violations else None), _evidence(source, violations)


def select_parse(
    measure: int,
    geometry: MeasureRead | None,
    model: MeasureRead | None,
    expected_ticks: int | None,
    *,
    tab_blocks: int | None,
) -> RhythmParse:
    """几何优先：几何通过 → 几何；几何不通过/缺失而模型通过 → 模型；否则 abstain。"""
    geometry_candidate, geometry_evidence = _check(
        GEOMETRY, geometry, expected_ticks, tab_blocks)
    model_candidate, model_evidence = _check(MODEL, model, expected_ticks, tab_blocks)
    evidence = geometry_evidence + model_evidence
    if geometry_candidate is not None:
        return RhythmParse(
            measure=measure, decision=ACCEPTED_GEOMETRY, reason=None,
            beats=geometry_candidate.beats, evidence=evidence)
    if model_candidate is not None:
        return RhythmParse(
            measure=measure, decision=ACCEPTED_MODEL, reason=None,
            beats=model_candidate.beats, evidence=evidence)
    return RhythmParse(
        measure=measure, decision=ABSTAINED, reason=NO_VALID_CANDIDATE,
        beats=None, evidence=evidence)
