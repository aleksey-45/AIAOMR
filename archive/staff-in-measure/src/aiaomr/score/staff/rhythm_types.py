"""节奏读数的数据结构与原因字面量（规格 §2.11 SP-09..SP-11）。

abstain 原因与拍和原因是公开契约，测试与报告按字面量比较。
"""

from __future__ import annotations

from dataclasses import dataclass
from typing import Literal, cast

from ..locate.staff.beams import Beam
from ..locate.staff.flags import FlagMark
from ..locate.staff.heads import NoteHead
from ..locate.staff.rests import RestMark
from ..locate.staff.stems import Stem

# abstain 原因（SP-11；字符串是公开契约，测试与报告都按字面量对）。
HEAD_FILL_UNKNOWN = "head_fill_unknown"
STEM_MISSING = "stem_missing"
FLAG_UNKNOWN = "flag_unknown"
BEAM_FLAG_CONFLICT = "beam_flag_conflict"
BEAM_GROUP_CONFLICT = "beam_group_conflict"
LEVELS_GT_3 = "levels_gt_3"
REST_UNKNOWN = "rest_unknown"
MULTI_REST = "multi_rest"
NO_SYMBOLS = "no_symbols"

# 拍和判定原因（SP-11；只记录、不判错、不补）。
SUM_COMPLETE = "complete"
SUM_UNDERFILLED = "underfilled"
SUM_OVERFILLED = "overfilled"
SUM_MULTI_REST = "multi_rest"
SUM_NO_SYMBOLS = "no_symbols"
SUM_NO_TIME_SIGNATURE = "no_time_signature"
SUM_SYMBOLS_UNKNOWN = "symbols_unknown"

# 可疑原因（`GeometryReads.suspicious` 的公开字面量，测试与报告按字面量比较）。
NO_RHYTHM = "no_rhythm"
RHYTHM_PREFIX = "rhythm_"
ABSTAIN_PREFIX = "abstain_"
SUM_MISMATCH = "sum_mismatch"
BLOCK_ABSTAIN = "block_abstain"
ONSET_BEAT_MISMATCH = "onset_beat_mismatch"
RHYTHM_UNKNOWN = RHYTHM_PREFIX + "unknown"

SumState = Literal["complete", "underfilled", "overfilled", "multi_rest",
                   "no_symbols", "no_time_signature", "symbols_unknown"]

#: 规范组合下拍和状态 → 旧 `sumMatches` 布尔投影。
_SUM_MATCHES_OF: dict[str, bool | None] = {
    SUM_COMPLETE: True,
    SUM_UNDERFILLED: False,
    SUM_OVERFILLED: False,
    SUM_MULTI_REST: False,
    SUM_NO_SYMBOLS: False,
    SUM_NO_TIME_SIGNATURE: None,
    SUM_SYMBOLS_UNKNOWN: None,
}
#: `sumMatches is False` 对应的状态集合。
_SUM_MISMATCH_STATES = frozenset(
    {SUM_UNDERFILLED, SUM_OVERFILLED, SUM_MULTI_REST, SUM_NO_SYMBOLS})
#: 阻断"可信"的节奏侧原因；TAB 侧附注（块 abstain / onset 不齐）不阻断。
_BLOCKING_REASONS = frozenset({NO_RHYTHM, SUM_MISMATCH})
_BLOCKING_PREFIXES = (RHYTHM_PREFIX, ABSTAIN_PREFIX)


@dataclass(frozen=True)
class RhythmNote:
    """一个符头的节奏读数：时值名（`None` = 判不出）、附点数、横梁层数、符尾钩数、证据。"""

    x: float
    duration: str | None
    dots: int
    beams: int
    flags: int
    evidence: tuple[str, ...]


@dataclass(frozen=True)
class MeasureNoteSet:
    """一个小节的音符级节奏：按 x 升序的 `RhythmNote` + 第一个 abstain 原因。"""

    measure: int
    notes: tuple[RhythmNote, ...]
    abstain: str | None


@dataclass(frozen=True)
class RhythmBeat:
    """一个小节里的一拍（音符或休止）：x 位置、时值、附点、是否休止、证据。"""

    x: float
    duration: str | None
    dots: int
    rest: bool
    evidence: tuple[str, ...]
    #: 五线谱上这条音有连音线连自前一个同音高音符（TAB 上通常不印数字）。
    tie: bool = False


@dataclass(frozen=True)
class MeasureRhythm:
    """一个小节的逐拍节奏 + 符号判定/拍和判定（两件事分开，SP-11）。"""

    measure: int
    beats: tuple[RhythmBeat, ...]
    status: Literal["ok", "partial", "unknown"]   # 只表示符号判定，不表示小节是否完整
    abstain: str | None                            # 符号判定的 abstain 原因
    sumMatches: bool | None                        # 判出的拍和 == 生效拍号；None = 无法判
    sumReason: str


def _sum_state(measure: MeasureRhythm) -> SumState | None:
    """拍和状态：只认 `sumReason` 与 `sumMatches` 互相印证的规范组合，其余记 None。"""
    state = measure.sumReason
    if state not in _SUM_MATCHES_OF:
        return None
    if _SUM_MATCHES_OF[state] != measure.sumMatches:
        return None
    return cast("SumState", state)


def _is_blocking(reason: str) -> bool:
    return reason in _BLOCKING_REASONS or reason.startswith(_BLOCKING_PREFIXES)


@dataclass(frozen=True)
class MeasureQuality:
    """一个小节的质量编码：符号判定 + 拍和 + abstain + 附注可疑原因（`quality_of` 派生）。"""

    symbols: Literal["ok", "partial", "unknown"]
    sum: SumState | None
    abstain: str | None
    reasons: tuple[str, ...] = ()

    @property
    def symbols_ok(self) -> bool:
        """符号全部判出（旧 `status == "ok"`）。"""
        return self.symbols == "ok"

    @property
    def sum_complete(self) -> bool:
        """拍和完整（旧 `sumMatches is True`）。"""
        return self.sum == SUM_COMPLETE

    @property
    def sum_mismatched(self) -> bool:
        """拍和不符（旧 `sumMatches is False`）。"""
        return self.sum in _SUM_MISMATCH_STATES

    @property
    def is_confident(self) -> bool:
        """符号 ok、拍和完整、无 abstain、无阻断原因（第二意见采纳条件的唯一出处）。"""
        return (self.symbols_ok and self.sum_complete and self.abstain is None
                and not any(_is_blocking(reason) for reason in self.reasons))


def quality_of(measure: MeasureRhythm) -> MeasureQuality:
    """从 `MeasureRhythm` 现有字段派生质量对象；不新增字段、不改序列化。"""
    return MeasureQuality(
        symbols=measure.status,
        sum=_sum_state(measure),
        abstain=measure.abstain,
        reasons=(),
    )


@dataclass
class Symbols:
    """一个系统里读到的几何候选（音符层/节奏层共用，避免重复跑 CV）。"""

    heads: list[NoteHead]
    rests: list[RestMark]
    stems: list[Stem]
    beams: list[Beam]
    incidents: list[int]
    flags: list[FlagMark]
    flag_hooks: dict[int, int | None]
    #: 连音后半的符头下标（R-21 `find_ties`）。
    tied_heads: frozenset[int] = frozenset()
    #: 组级梁层裁决（class-5 接线，`group_beam_layers=True` 才有）：每干层数（含端点裁剪补偿），
    #: `None` 项 = 该干所在组 conflict/unknown；整体 `None` = 未启用（class-3 旧路径）。
    beam_group_layers: tuple[int | None, ...] | None = None
