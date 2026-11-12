"""结构符号候选（spec-structural-scoring §1.1）：只描述"可能是什么 + 分数"，不做决策。

候选是检测器输出到符号图之间的只读一层：`score` 是排序分不是概率，检测器没给分时
写 `None` 并在 evidence 里记 `score_unavailable`（不伪造）；`bbox` 统一
`[x0, y0, x1, y1]`，认不出位置时为 `None`。候选 id 由 adapter 按检测器顺序给
（`kind:序号`），图与关系边都靠它引用。
"""

from __future__ import annotations

from dataclasses import dataclass, field
from typing import ClassVar

#: 节点类别闭集（spec §1.1）：`tie_arc` 是弧线字形候选，`chord` 是虚拟 onset 节点。
NODE_KINDS = frozenset({
    "head", "stem", "beam_segment", "beam_group", "flag", "rest", "dot",
    "accidental", "tie_arc", "tab_block", "chord",
})
#: 节点排序/截断优先级（同类内按 measure、x、id 兜底）。
KIND_ORDER = (
    "head", "stem", "beam_segment", "beam_group", "tab_block", "chord",
    "flag", "rest", "dot", "tie_arc", "accidental",
)
#: 关系边类型闭集（spec §1.3）。
EDGE_TYPES = (
    "head-stem", "stem-beam", "beam-group", "flag-stem", "tab-note",
    "rest-tab", "dot-attach", "tie", "chord-member",
)
#: 图层的边状态（spec §1.2）；决策态 `accepted/abstained/conflict` 是另一层。
EDGE_STATUSES = ("support", "negative", "neutral")
#: 决策层取值（P1 只留字段，系统级约简在 P2/P3）。
DECISIONS = ("accepted", "abstained", "conflict")
#: 梁组分类闭集（spec-structural-scoring §5.1.2「P2 组级层数投票口径」）。
BEAM_GROUP_CLASSES = ("uniform", "legal_mixture", "conflict")

#: tie 两端重建的几何门（与 ties.py 的 `_TIE_DY_DEG`/gap 窗口同值；那边是私有名，
#: 结构层不跨模块 import 私有名，这里登记同值常量，来源 = R-21 已标定窗口）。
TIE_RECONSTRUCT_DY_DEG = 0.30
TIE_RECONSTRUCT_GAP_DEG = (0.80, 26.00)

BBox = tuple[float, float, float, float]


def make_id(kind: str, index: int) -> str:
    """候选 id：`kind:序号`（确定性排序与跨模块引用都依赖这个格式）。"""
    return f"{kind}:{index}"


def _check_bbox(bbox: BBox) -> None:
    if len(bbox) != 4:
        raise ValueError(f"bbox 必须是 4 个数 [x0, y0, x1, y1]，收到 {bbox!r}")


@dataclass(frozen=True)
class Candidate:
    """所有候选的公共字段：id、小节归属、bbox、排序分、margin、证据。"""

    id: str
    measure: int | None
    bbox: BBox | None
    score: float | None
    margin: float | None
    evidence: tuple[str, ...] = ()
    kind: ClassVar[str] = "node"

    def __post_init__(self) -> None:
        if self.bbox is not None:
            _check_bbox(self.bbox)
        if self.score is not None and not 0.0 <= float(self.score) <= 1.0:
            raise ValueError(f"候选 score 必须在 0..1，收到 {self.score!r}")
        object.__setattr__(self, "evidence", tuple(self.evidence))


@dataclass(frozen=True)
class HeadCandidate(Candidate):
    """符头候选：检测器的实心/空心判定与 NCC 分（无 margin）。"""

    filled: bool | None = None
    kind: ClassVar[str] = "head"


@dataclass(frozen=True)
class StemCandidate(Candidate):
    """符干候选：检测器没有分数；`head_ids` 是已配到的符头（可多根，和弦共享干）。"""

    x: float = 0.0
    thickness: float = 0.0
    direction: str | None = None
    head_ids: tuple[str, ...] = ()
    kind: ClassVar[str] = "stem"


@dataclass(frozen=True)
class BeamSegmentCandidate(Candidate):
    """一条横梁段候选：`layer` 是旧检测器逐梁层号；P2 起组级层数在
    `beam_groups.group_beam_layers` 里投票，这里只作 rank 输入。"""

    layer: int = 0
    stem_ids: tuple[str, ...] = ()
    kind: ClassVar[str] = "beam_segment"


@dataclass(frozen=True)
class BeamGroupCandidate(Candidate):
    """梁组候选（组级节点，不是字形）：共享符干的梁段连通块与组级层数投票。

    `layers` 是组级覆盖补偿后每根符干的层数；`classification` 见
    `BEAM_GROUP_CLASSES`，conflict 组每干层数在 `group_beam_layers` 的返回值里是 None。
    """

    segment_ids: tuple[str, ...] = ()
    stem_ids: tuple[str, ...] = ()
    layers: tuple[int, ...] = ()
    classification: str = "uniform"
    kind: ClassVar[str] = "beam_group"

    def __post_init__(self) -> None:
        super().__post_init__()
        if self.classification not in BEAM_GROUP_CLASSES:
            raise ValueError(
                f"未知梁组分类：{self.classification!r}（闭集见 BEAM_GROUP_CLASSES）")


@dataclass(frozen=True)
class BeamLayerVerdict:
    """一组梁的组级层数裁决：每根符干层数 + 分类 + 证据（纯数据，不是 Candidate）。

    `beam_ids` 是输入 `beams` 序列的下标（`beam_segment:<i>` 格式）；`layers` 与
    `stem_indices` 一一对应，conflict 组的原始层数保留在 `layers`。
    """

    beam_ids: tuple[str, ...]
    stem_indices: tuple[int, ...]
    layers: tuple[int, ...]
    classification: str
    evidence: tuple[str, ...] = ()

    def __post_init__(self) -> None:
        if self.classification not in BEAM_GROUP_CLASSES:
            raise ValueError(
                f"未知梁组分类：{self.classification!r}（闭集见 BEAM_GROUP_CLASSES）")
        if len(self.layers) != len(self.stem_indices):
            raise ValueError("layers 与 stem_indices 必须等长")
        object.__setattr__(self, "beam_ids", tuple(self.beam_ids))
        object.__setattr__(self, "stem_indices", tuple(self.stem_indices))
        object.__setattr__(self, "layers", tuple(self.layers))
        object.__setattr__(self, "evidence", tuple(self.evidence))


@dataclass(frozen=True)
class FlagCandidate(Candidate):
    """符尾候选：钩数可能 abstain（None），分数是检测器的墨密度分（未校准，仅排序）。"""

    stem_id: str | None = None
    hooks: int | None = None
    kind: ClassVar[str] = "flag"


@dataclass(frozen=True)
class RestCandidate(Candidate):
    """休止候选：检测器只有字形类别与钩数，没有分数。"""

    rest_kind: str = "unknown"
    hooks: int | None = None
    dots: int = 0
    kind: ClassVar[str] = "rest"


@dataclass(frozen=True)
class DotCandidate(Candidate):
    """附点候选：锚点由检测器给出（head/rest + 下标），分数待几何公式计算。"""

    anchor_kind: str = "head"
    anchor_id: str = ""
    count: int = 0
    kind: ClassVar[str] = "dot"


@dataclass(frozen=True)
class TieCandidate(Candidate):
    """tie 弧线候选：`tie_arc` 节点。

    `find_ties` 只返回"后一个符头"的下标集合，所以 from 只能用相邻同高符头**重建**：
    几何候选唯一时给 id，否则 None（不可得的部分如实记录，不猜）。`score` 是弧线
    采样命中分（`find_ties_scored`），弧线自身 bbox 仍不可得。
    """

    from_head_id: str | None = None
    to_head_id: str | None = None
    kind: ClassVar[str] = "tie_arc"


@dataclass(frozen=True)
class TabBlockCandidate(Candidate):
    """TAB 数字块候选：弦号/品数/闷音/括号连音 + 字形 kNN 的 score/margin。"""

    string: int = 0
    fret: int | None = None
    mute: bool = False
    tied: bool = False
    kind: ClassVar[str] = "tab_block"


@dataclass(frozen=True)
class ChordCandidate(Candidate):
    """和弦 onset 虚拟节点：当前判据 = 共享同一符干的多个符头（无和弦样本，仅结构）。

    `beat` 不可得（P1 不做节奏决策），key 只带 measure；bbox 是成员符头并集。
    """

    head_ids: tuple[str, ...] = ()
    kind: ClassVar[str] = "chord"


@dataclass(frozen=True)
class RelationEdge:
    """关系边（spec §1.2）：图层只说证据支不支持；`decision` 是决策层，P1 恒 None。"""

    edge_type: str
    source_id: str
    target_id: str
    status: str
    score: float | None
    margin: float | None = None
    decision: str | None = None
    evidence: tuple[str, ...] = ()

    def __post_init__(self) -> None:
        if self.edge_type not in EDGE_TYPES:
            raise ValueError(f"未知 edge_type：{self.edge_type!r}（闭集见 EDGE_TYPES）")
        if self.status not in EDGE_STATUSES:
            raise ValueError(f"未知 status：{self.status!r}（只能 support/negative/neutral）")
        if self.decision is not None and self.decision not in DECISIONS:
            raise ValueError(f"未知 decision：{self.decision!r}")
        if self.score is not None and not 0.0 <= float(self.score) <= 1.0:
            raise ValueError(f"边 score 必须在 0..1，收到 {self.score!r}")
        object.__setattr__(self, "evidence", tuple(self.evidence))


@dataclass
class SystemCandidates:
    """一个系统的全部候选；`unavailable` 记录"检测器给不出"的数据项。"""

    heads: list[HeadCandidate] = field(default_factory=list)
    stems: list[StemCandidate] = field(default_factory=list)
    beam_segments: list[BeamSegmentCandidate] = field(default_factory=list)
    flags: list[FlagCandidate] = field(default_factory=list)
    rests: list[RestCandidate] = field(default_factory=list)
    dots: list[DotCandidate] = field(default_factory=list)
    ties: list[TieCandidate] = field(default_factory=list)
    tab_blocks: list[TabBlockCandidate] = field(default_factory=list)
    stats: dict[str, int] = field(default_factory=dict)
    unavailable: tuple[str, ...] = ()

    def iter_candidates(self):
        """按 KIND_ORDER 顺序产出候选（节点构建与测试取样共用）。"""
        for kind in KIND_ORDER:
            yield from self._by_kind(kind)

    def _by_kind(self, kind: str):
        return {
            "head": self.heads,
            "stem": self.stems,
            "beam_segment": self.beam_segments,
            "flag": self.flags,
            "rest": self.rests,
            "dot": self.dots,
            "tie_arc": self.ties,
            "tab_block": self.tab_blocks,
            "beam_group": [],
            "chord": [],
            "accidental": [],
        }[kind]
