"""P3b-lite 语义/结构评分与候选排序（纯函数；外观分只做 tie-break）。

排序口径（Lead 2026-11-12，用户"削弱特征评比、增强语义结构"+"符头/TAB 锚定优先"）：
`rank_key = (硬约束是否全过, head/TAB 锚定状态, -结构一致性分, -外观分, 确定性候选 id)`
- 锚定（第一优先）：head↔TAB 攻击数/缺 head/tie 连续性；锚定失败的候选直接弃权；
- 结构一致性（不依赖字体/外观）：TAB 数字↔弦品、beam 层数 token、重复 riff 只读统计；
- 外观/检测分只做 tie-break（`appearance_score`），不会排到结构分前面。
候选列表排序后截断到 `MAX_CANDIDATES`；决策只看有序列表前 K 个。
"""

from __future__ import annotations

from collections.abc import Sequence
from dataclasses import dataclass

from ...kernel.contracts import MeasureRead

TIE_BROKEN = "tie_broken"
UNANCHORED_HEAD = "unanchored_head"
#: 本模块新增的锚定类硬约束（闭集；与 `rhythm_parse.VIOLATIONS` 一起消费）。
ANCHOR_VIOLATIONS = frozenset({TIE_BROKEN, UNANCHORED_HEAD})

ONSET_SPACING_MISMATCH = "onset_spacing_mismatch"
#: 结构类证据码（只降结构分/记 evidence，不进硬约束；锚定类才有 veto 权）。
STRUCTURE_CODES = frozenset({ONSET_SPACING_MISMATCH})

#: 结构一致性权重（≤6 个常量，集中在这里便于 small-GT few-shot 校准）。
#: 初值依据：TAB 数字↔弦品是机器同一来源的强锚定，权重最高；beam/flag token 只在
#: 透传 evidence 时可用（缺失即中性，不惩罚）；riff 只做只读统计证据（权重 0）；
#: onset 间距（P3b-plumb）是软证据，权重低于强锚定分量。
W_DIGIT_FRET = 1.0
W_BEAM_LAYERS = 1.0
W_ONSET_SPACING = 0.5
W_RIFF = 0.0
#: onset 间距：相邻 attack 的 (px/tick) 比值偏离中位数超过该比例才算一次不一致。
ONSET_SPACING_RATIO_TOL = 0.5
#: top1−top2 结构分差阈值：低于它（含同分）→ 不猜，弃权。
STRUCT_MARGIN = 0.10
#: 有序候选列表的截断长度（K 小且常量集中；超限记 evidence）。
MAX_CANDIDATES = 4

#: 时值 → 梁层数/符尾钩数（非休止拍）。
HOOKS = {"whole": 0, "half": 0, "quarter": 0, "eighth": 1, "16th": 2, "32nd": 3}

ANCHOR_VERIFIED = 0
ANCHOR_UNVERIFIED = 1
ANCHOR_FAILED = 2


@dataclass(frozen=True)
class ParsedNote:
    """一个音的锚定事实（弦/品/TAB 数字/连音），供语义硬约束与结构分使用。"""

    string: int
    fret: int
    digit: str | None
    tie_from_previous: bool
    tie: bool
    dead: bool


def notes_of(read: MeasureRead | None) -> tuple[tuple[ParsedNote, ...], ...]:
    """`MeasureRead` → 逐拍 `ParsedNote` 元组（`None`/空读数 → 空元组）。"""
    if read is None:
        return ()
    return tuple(
        tuple(
            ParsedNote(
                string=int(note.string),
                fret=int(note.fret),
                digit=None if note.digit is None else str(note.digit.value),
                tie_from_previous=bool(note.tieFromPrevious),
                tie=bool(note.tie),
                dead=("dead_note" in note.techniques
                      or (note.digit is not None
                          and str(note.digit.value).upper() == "X")),
            )
            for note in beat.notes
        )
        for beat in read.beats
    )


def _same_note(left: ParsedNote, right: ParsedNote) -> bool:
    return left.string == right.string and left.fret == right.fret


def tie_violations(
    read: MeasureRead | None,
    *,
    previous: MeasureRead | None = None,
    following: MeasureRead | None = None,
    previous_known: bool = True,
    following_known: bool = True,
) -> int:
    """tie 连续性：同小节内必须接上/接得下去；跨小节只在邻居可验证时校验。

    - `tieFromPrevious` 在第 1 拍：前一邻居可验证时校验，不可验证（读数缺失）不猜；
      确实没有更早小节（`previous_known=False`）才算断源；
    - `tieFromPrevious` 在第 k>1 拍：本小节更早的发声拍必须有同弦同品源音；
    - `tie=True`：本小节后面的发声拍必须有同弦同品的 `tieFromPrevious` 目标；
      小节末尾的 tie 只在后一邻居可验证时校验，确实没有后续小节才算断尾。
    """
    if read is None or not read.beats:
        return 0
    notes = notes_of(read)
    broken = 0
    for index, beat in enumerate(notes):
        for note in beat:
            if note.tie_from_previous:
                source = None
                for back in range(index - 1, -1, -1):
                    if notes[back]:
                        source = notes[back]
                        break
                if source is None and index == 0:
                    if previous is not None and previous.beats:
                        source = next(
                            (beat_notes for beat_notes in reversed(notes_of(previous))
                             if beat_notes), None)
                    elif previous_known:
                        source = None
                if source is None:
                    if index > 0 or not previous_known:
                        broken += 1
                    continue
                if not any(_same_note(other, note) for other in source):
                    broken += 1
            if note.tie:
                target = None
                for ahead in range(index + 1, len(notes)):
                    if notes[ahead]:
                        target = notes[ahead]
                        break
                if target is None:
                    if following is not None and following.beats:
                        target = next(
                            (beat_notes for beat_notes in notes_of(following) if beat_notes),
                            None)
                    elif following_known:
                        target = None
                if target is None:
                    if index < len(notes) - 1 or not following_known:
                        broken += 1
                    continue
                if not any(other.tie_from_previous and _same_note(other, note)
                           for other in target):
                    broken += 1
    return broken


def unanchored_heads(read: MeasureRead | None) -> int:
    """没有 TAB 数字锚定的发声音数（tie 后半/闷音 X 合法，不算缺锚）。"""
    if read is None:
        return 0
    count = 0
    for beat in notes_of(read):
        for note in beat:
            if note.tie_from_previous or note.dead:
                continue
            if note.digit is None:
                count += 1
    return count


def anchor_rank(tab_blocks: int | None, failed: bool = False) -> int:
    """锚定优先级：TAB 攻击数可验证 = 0；TAB 无信息 = 1；锚定失败 = 2。"""
    if failed:
        return ANCHOR_FAILED
    if tab_blocks:
        return ANCHOR_VERIFIED
    return ANCHOR_UNVERIFIED


def _token_map(tokens: Sequence[str] | None) -> dict[str, str]:
    found: dict[str, str] = {}
    for token in tokens or ():
        key, _sep, value = str(token).partition(":")
        found[key] = value
    return found


def digit_fret_component(notes) -> tuple[float | None, tuple[str, ...]]:
    """TAB 数字 ↔ 弦/品一致率；没有可判音符时中性（None = 不参与加权）。"""
    checked = 0
    matched = 0
    for beat in notes:
        for note in beat:
            if note.tie_from_previous or note.digit is None:
                continue
            checked += 1
            if note.dead or note.digit == str(note.fret):
                matched += 1
    if not checked:
        return None, ("digitFret:no_notes",)
    return matched / checked, (f"digitFret:{matched}/{checked}",)


def beam_layers_component(beats, tokens) -> tuple[float | None, tuple[str, ...]]:
    """evidence token 的梁层数/符尾钩数 ↔ 时值一致率；token 缺失时中性。"""
    if not tokens:
        return None, ("beamLayers:no_tokens",)
    checked = 0
    matched = 0
    for index, beat in enumerate(beats):
        if beat.rest or beat.duration is None:
            continue
        token = _token_map(tokens[index] if index < len(tokens) else None)
        expected = HOOKS.get(beat.duration)
        if expected is None:
            continue
        layers = token.get("beam_layers")
        hooks = token.get("flag_hooks")
        if layers is None and hooks is None:
            continue
        checked += 1
        actual = int(layers) if layers and int(layers) else int(hooks or 0)
        if actual == expected:
            matched += 1
    if not checked:
        return None, ("beamLayers:no_tokens",)
    return matched / checked, (f"beamLayers:{matched}/{checked}",)


def onset_spacing_component(
    read: MeasureRead | None,
    beat_xs: Sequence[float] | None,
    tab_onsets_x: Sequence[float] | None,
    deg: float | None,
) -> tuple[float | None, tuple[str, ...]]:
    """时值划分的 onset 间距自洽：相邻 attack 的 (px/tick) 比值应稳定（软证据）。

    口径：beat_xs 与候选逐拍一一对应；取 attack 拍（有音且非 tie 后半）与 TAB 攻击
    onset x（调用方已按非 tied 块聚类、顺序升序）；相邻 attack 的 `dx/dt` 偏离中位数的
    比例 ≤ `ONSET_SPACING_RATIO_TOL` 的 gap 占比即分量分。证据不足/数目对不上返回 None。
    """
    if read is None or not beat_xs or not tab_onsets_x or not deg:
        return None, ("onsetSpacing:no_evidence",)
    beats = list(read.beats)
    if len(beat_xs) != len(beats):
        return None, ("onsetSpacing:no_evidence",)
    cumulative: list[int] = []
    total = 0
    for beat in beats:
        cumulative.append(total)
        if beat.duration is not None:
            total += int(round(_ticks(beat.duration) * _dot_factor(beat.dots)))
    attacks = [
        index for index, beat in enumerate(beats)
        if (not beat.rest and beat.notes
            and not any(note.tieFromPrevious for note in beat.notes))
    ]
    if len(attacks) != len(tab_onsets_x) or len(attacks) < 3:
        return None, ("onsetSpacing:no_evidence",)
    ratios: list[float] = []
    for left, right in zip(attacks, attacks[1:]):
        delta_ticks = cumulative[right] - cumulative[left]
        if delta_ticks <= 0:
            return None, ("onsetSpacing:no_evidence",)
        ratios.append((float(beat_xs[right]) - float(beat_xs[left])) / delta_ticks)
    median = sorted(ratios)[len(ratios) // 2]
    if median <= 0:
        return None, ("onsetSpacing:no_evidence",)
    consistent = sum(
        1 for ratio in ratios
        if abs(ratio - median) / median <= ONSET_SPACING_RATIO_TOL)
    score = consistent / len(ratios)
    evidence = (f"onsetSpacing:{consistent}/{len(ratios)}",)
    if score < 1.0:
        evidence = evidence + (ONSET_SPACING_MISMATCH,)
    return score, evidence


def _ticks(duration: str) -> int:
    from ..verify.invariants import ticks_of_duration

    return int(ticks_of_duration(duration, 0))


def _dot_factor(dots: int) -> float:
    return {0: 1.0, 1: 1.5, 2: 1.75}.get(int(dots), 1.0)


def structure_score(
    read: MeasureRead | None, *, tokens=None, onset_spacing: float | None = None,
) -> tuple[float | None, tuple[str, ...]]:
    """结构一致性分（0..1，加权平均）；无可用证据时返回 None（不可比，不奖不罚）。"""
    from .rhythm_parse import beats_of

    components: list[tuple[float, float, tuple[str, ...]]] = []
    skipped: list[str] = []
    value, evidence = digit_fret_component(notes_of(read))
    if value is not None:
        components.append((W_DIGIT_FRET, value, evidence))
    else:
        skipped.extend(evidence)
    value, evidence = beam_layers_component(beats_of(read), tokens)
    if value is not None:
        components.append((W_BEAM_LAYERS, value, evidence))
    else:
        skipped.extend(evidence)
    if onset_spacing is not None:
        components.append((W_ONSET_SPACING, onset_spacing, ("onsetSpacing",)))
    total_weight = sum(weight for weight, _value, _ev in components)
    if not total_weight:
        return None, tuple(skipped) or ("structural:no_evidence",)
    score = sum(weight * value for weight, value, _ev in components) / total_weight
    flat = tuple(item for _weight, _value, evidence in components for item in evidence)
    return round(score, 4), flat + tuple(skipped)


def riff_deviation(
    read: MeasureRead | None, peers: Sequence[tuple[tuple, int]] | None,
) -> tuple[int, tuple[str, ...]]:
    """跨小节重复 riff 的只读统计：同 TAB 攻击数的邻近小节时值序列不一致数。

    `peers`：`(拍签名, TAB 攻击数)` 序列；只统计、不进结构分（`W_RIFF=0`）。
    """
    from .rhythm_parse import beats_of

    if read is None or not peers:
        return 0, ()
    parsed = beats_of(read)
    signature = tuple((beat.duration, beat.dots, beat.rest, beat.tie_from_previous)
                      for beat in parsed)
    attacks = sum(1 for beat in parsed if beat.attacks)
    different = sum(
        1 for peer_signature, peer_attacks in peers
        if peer_attacks == attacks and peer_signature != signature
    )
    if not different:
        return 0, ()
    return different, (f"riff:{different}/{len(peers)}",)


@dataclass(frozen=True)
class ReadContext:
    """候选的上下文证据：邻居小节（tie 跨小节）、逐拍 evidence token、外观/检测分。

    `previous_known`/`following_known`：该小节在曲中确实有前一/后一小节时 True；
    票里缺这条读数（无法验证）传 False，tie 校验不猜。
    `beat_xs`/`tab_onsets_x`/`deg`：P3b-plumb 旁路证据（逐拍页面 x、TAB 攻击 onset x、
    格距），只用于结构分，不写 kernel/IR。
    """

    previous: MeasureRead | None = None
    following: MeasureRead | None = None
    previous_known: bool = True
    following_known: bool = True
    tokens: tuple[tuple[str, ...], ...] | None = None
    beat_xs: tuple[float, ...] | None = None
    tab_onsets_x: tuple[float, ...] | None = None
    deg: float | None = None
    appearance_score: float = 0.0


@dataclass(frozen=True)
class Candidate:
    """一个候选读数及其排序依据；`rank_key` 用固定元组保证确定性顺序。"""

    source: str
    candidate_id: str
    read: MeasureRead | None
    hard_ok: bool
    failures: tuple[str, ...]
    anchor: int
    structural_score: float | None
    appearance_score: float = 0.0
    evidence: tuple[str, ...] = ()

    @property
    def rank_key(self) -> tuple:
        ordered_score = -self.structural_score if self.structural_score is not None else 0.0
        return (
            0 if self.hard_ok else 1,
            self.anchor,
            ordered_score,
            -self.appearance_score,
            self.candidate_id,
        )


def rank_candidates(
    candidates: Sequence[Candidate],
) -> tuple[tuple[Candidate, ...], tuple[str, ...]]:
    """按 `rank_key` 排序并截断到 `MAX_CANDIDATES`；返回 (有序候选, 截断 evidence)。"""
    ordered = tuple(sorted(candidates, key=lambda item: item.rank_key))
    if len(ordered) <= MAX_CANDIDATES:
        return ordered, ()
    return ordered[:MAX_CANDIDATES], (f"truncated:{len(ordered)}>{MAX_CANDIDATES}",)


def signature_of(read: MeasureRead | None) -> tuple:
    """拍序语义签名（duration/dots/rest/tie），用来判两个候选是否等价。"""
    from .rhythm_parse import beats_of

    return tuple(
        (beat.duration, beat.dots, beat.rest, beat.tie_from_previous)
        for beat in beats_of(read)
    )
