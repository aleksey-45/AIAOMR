"""P3a/P3b-lite 小节节奏候选选择（纯函数，不写 IR）。

口径（spec-structural-scoring §2.1/§3/§6，plan P3a + P3b-lite）：
- 每个候选读数先转成 `ParsedBeat`（时值/附点/休止/音数/连音后半）做语义硬约束校验；
  锚定类硬约束（head↔TAB 攻击数、缺 head、tie 连续性）见 `structural_score`；
- 候选有显式排序：`rank_key = (硬约束全过, 锚定状态, -结构分, -外观分, 候选 id)`；
  有序列表取前 `MAX_CANDIDATES` 个裁决，不遍历无序集合；
- 选择：硬约束过滤 → 单候选接受；双候选时同拍序签名=共识接受，否则结构分/锚定裁决，
  分差低于 `STRUCT_MARGIN` 的同源候选 abstain（不猜）；跨源（几何/模型）平局用
  P3a 的"几何主判"tie-break；
- 无解 abstain（`no_valid_candidate`），不合成、不补拍；TAB 约束按"攻击 onset 数"接
  （非 tied 块按 x 聚类后在 `read_merge` 侧算），`tab_blocks=0/None` 视为无信息不校验。
"""

from __future__ import annotations

from dataclasses import dataclass

from ...kernel.contracts import MeasureRead
from ..verify.invariants import ticks_of_duration
from .structural_score import (
    STRUCT_MARGIN,
    TIE_BROKEN,
    UNANCHORED_HEAD,
    Candidate,
    anchor_rank,
    onset_spacing_component,
    rank_candidates,
    signature_of,
    structure_score,
    tie_violations,
    unanchored_heads,
)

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
#: 语义硬约束违反码闭集；abstain 的 evidence 只带这些码（外加 `<source>:missing`）。
VIOLATIONS = frozenset({
    SUM_MISMATCH, DURATION_UNKNOWN, EMPTY_BEAT, REST_WITH_NOTES, TAB_ONSET_MISMATCH,
    TIE_BROKEN, UNANCHORED_HEAD,
})

#: 弃权原因码闭集（`RhythmParse.reason` 只在这里取）。
NO_VALID_CANDIDATE = "no_valid_candidate"
AMBIGUOUS = "ambiguous_candidates"
REASONS = frozenset({NO_VALID_CANDIDATE, AMBIGUOUS})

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
    """一个小节的解析结论；accepted 时 `beats` 非空，abstained 时 `beats=None`。

    `structural_score`/`margin`/`candidates` 是 P3b-lite 的排序证据（单候选时 margin=None）。
    """

    measure: int
    decision: str
    reason: str | None
    beats: tuple[ParsedBeat, ...] | None
    evidence: tuple[str, ...]
    structural_score: float | None = None
    margin: float | None = None
    candidates: int = 0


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
    """P3a 规则选择（无结构证据时的兼容路径）：几何通过 → 几何；否则模型；否则 abstain。"""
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


def _ranked_candidate(
    source: str,
    read: MeasureRead | None,
    expected_ticks: int | None,
    tab_blocks: int | None,
    context,
) -> Candidate | None:
    """候选读数 → 带排序依据的 `Candidate`；空读数返回 None（记 missing 由调用方处理）。"""
    if read is None or not read.beats:
        return None
    beats = beats_of(read)
    failures = list(validate_candidate(beats, expected_ticks, tab_blocks=tab_blocks))
    previous = None if context is None else context.previous
    following = None if context is None else context.following
    previous_known = True if context is None else bool(context.previous_known)
    following_known = True if context is None else bool(context.following_known)
    if tie_violations(read, previous=previous, following=following,
                      previous_known=previous_known, following_known=following_known):
        failures.append(TIE_BROKEN)
    if unanchored_heads(read):
        failures.append(UNANCHORED_HEAD)
    unique = tuple(dict.fromkeys(failures))
    hard_ok = not unique
    anchor = anchor_rank(tab_blocks, failed=not hard_ok)
    tokens = None if context is None else context.tokens
    appearance = 0.0 if context is None else float(context.appearance_score)
    spacing = None
    spacing_evidence: tuple[str, ...] = ()
    if hard_ok and context is not None:
        spacing, spacing_evidence = onset_spacing_component(
            read, context.beat_xs, context.tab_onsets_x, context.deg)
    score, score_evidence = (structure_score(
        read, tokens=tokens, onset_spacing=spacing) if hard_ok else (None, ()))
    if spacing is None:
        spacing_evidence = ()
    evidence = tuple(f"{source}:{code}" for code in unique) or (f"{source}:valid",)
    return Candidate(
        source=source,
        candidate_id=f"{source}:0",
        read=read,
        hard_ok=hard_ok,
        failures=unique,
        anchor=anchor,
        structural_score=score,
        appearance_score=appearance,
        evidence=evidence + score_evidence + spacing_evidence,
    )


def _rank_evidence(ordered, margin: float | None, note: str | None) -> tuple[str, ...]:
    evidence = tuple(
        f"candidate:{item.source}:rank{rank}:"
        f"score{'none' if item.structural_score is None else item.structural_score}"
        for rank, item in enumerate(ordered))
    details = tuple(
        f"detail:{item.source}:{token}" for item in ordered for token in item.evidence)
    evidence = evidence + details
    if margin is not None:
        evidence = evidence + (f"margin:{margin:.4f}",)
    if note:
        evidence = evidence + (note,)
    return evidence


def _ranked_decision(
    measure: int, ordered, valid, margin: float | None, truncation: tuple[str, ...],
    note: str | None = None, missing: tuple[str, ...] = (),
) -> RhythmParse:
    """有序候选 → 决策；`valid` 是已按 rank_key 排好的硬约束通过候选。"""
    evidence = _rank_evidence(ordered, margin, note) + truncation + missing
    if not valid:
        failures = tuple(item for candidate in ordered for item in candidate.evidence)
        return RhythmParse(
            measure=measure, decision=ABSTAINED, reason=NO_VALID_CANDIDATE, beats=None,
            evidence=failures + evidence, candidates=len(ordered),
            structural_score=ordered[0].structural_score if ordered else None)
    top = valid[0]
    decision = ACCEPTED_GEOMETRY if top.source == GEOMETRY else ACCEPTED_MODEL
    return RhythmParse(
        measure=measure, decision=decision, reason=None, beats=beats_of(top.read),
        evidence=evidence, structural_score=top.structural_score,
        margin=margin, candidates=len(ordered))


def select_candidates(measure: int, candidates: list[Candidate]) -> RhythmParse:
    """对**有序候选集合**做裁决（P3b-lite 的排序/margin 落点；供多候选路径复用）。

    - 排序：`rank_key`（硬约束 → 锚定 → 结构分 → 外观分 → 确定性 id），截断 top-K；
    - 0 个过硬约束 → `no_valid_candidate`；1 个 → 接受；
    - ≥2 个：同签名=共识接受 top1；锚定更优者胜；结构分差 ≥ `STRUCT_MARGIN` 者胜；
      同源近平局 → `ambiguous_candidates` abstain（不猜）；跨源平局按几何主判 tie-break。
    """
    ordered, truncation = rank_candidates(candidates)
    valid = [candidate for candidate in ordered if candidate.hard_ok]
    if not valid:
        return _ranked_decision(measure, ordered, valid, None, truncation)
    if len(valid) == 1:
        return _ranked_decision(measure, ordered, valid, None, truncation)
    top1, top2 = valid[0], valid[1]
    comparable = (top1.structural_score is not None
                  and top2.structural_score is not None)
    margin = (round(top1.structural_score - top2.structural_score, 4)
              if comparable else None)
    if (top1.read is not None and top2.read is not None
            and signature_of(top1.read) == signature_of(top2.read)):
        return _ranked_decision(measure, ordered, valid, margin, truncation,
                                note="consensus")
    if top1.anchor < top2.anchor:
        return _ranked_decision(measure, ordered, valid, margin, truncation,
                                note="anchor")
    if margin is not None and margin >= STRUCT_MARGIN:
        return _ranked_decision(measure, ordered, valid, margin, truncation,
                                note="structure")
    if top1.source == top2.source:
        evidence = _rank_evidence(ordered, margin, "ambiguous") + truncation
        return RhythmParse(
            measure=measure, decision=ABSTAINED, reason=AMBIGUOUS, beats=None,
            evidence=evidence, structural_score=top1.structural_score,
            margin=margin, candidates=len(ordered))
    machine = next((candidate for candidate in valid if candidate.source == GEOMETRY), None)
    pick = machine or top1
    return _ranked_decision(measure, [pick] + [c for c in ordered if c is not pick],
                            [pick], margin, truncation, note="geometry_prior")


def select_parse_ranked(
    measure: int,
    geometry: MeasureRead | None,
    model: MeasureRead | None,
    expected_ticks: int | None,
    *,
    tab_blocks: int | None,
    geometry_context=None,
    model_context=None,
) -> RhythmParse:
    """P3b-lite 两源入口：几何/模型各一候选 → 建 `Candidate` → `select_candidates`。"""
    ranked: list[Candidate] = []
    for source, read, context in ((GEOMETRY, geometry, geometry_context),
                                  (MODEL, model, model_context)):
        candidate = _ranked_candidate(source, read, expected_ticks, tab_blocks, context)
        if candidate is not None:
            ranked.append(candidate)
    return select_candidates(measure, ranked)
