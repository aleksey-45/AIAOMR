"""符号互相举证打分（P4 evidence-graph pilot）：候选之间 support/penalty，确定性迭代。

不是墨迹排他归属，而是让各检测器候选**互相举证**：没有符头的符干降分、需要符干的符头
没有符干降分、梁需要 ≥2 根符干支撑、休止落在 TAB 攻击槽上降分、没有源的 tie 降分……
分数只用于排序/发现漏检候选；TAB 攻击位置等独立锚是硬 gate/veto，不参与软分。
纯函数、只读：输入是现有检测器输出（duck typing）与 TAB onset 列表，不调用检测器、不写文件。
"""

from __future__ import annotations

from collections.abc import Sequence
from dataclasses import dataclass, field

# 权重常量（≤6 个，集中在此；无学习参数）。改动这些值需要重新跑 pilot 统计。
SUPPORT_WEIGHT = 0.6            # 每条 support 边给邻居的加成（按邻居平均分缩放）
PENALTY_ORPHAN_STEM = 2.0       # 符干没有任何符头
PENALTY_STEMLESS_HEAD = 1.5     # 实心符头（四分/八分/十六分）没有符干
PENALTY_UNSUPPORTED_BEAM = 1.5  # 梁接的符干 < 2
PENALTY_REST_CONFLICT = 1.2     # 休止与 TAB 攻击槽冲突
PENALTY_TIE_ORPHAN = 1.0        # tie 后半找不到同音高前驱

MAX_ROUNDS = 3
SCORE_MIN = 0.0
SCORE_MAX = 1.0  # credibility 上界：support 只用来抵消扣分，健康符号饱和在 1.0
CONVERGE_EPS = 1e-9
LOW_CREDIBILITY = 0.75

#: 附着/锚定容差（格）：符干—符头、TAB digit—符头、休止—攻击槽、tie 前后驱。
ATTACH_DX_DEG = 0.9
TAB_MATCH_DX_DEG = 0.9
REST_CONFLICT_DX_DEG = 0.5
TIE_DY_DEG = 0.3

#: 符干长度边（按系统 deg 归一，实测雨爱/SWM 有头干中位数 3.6、p05≈3.05；无头干中位数≈2.0）：
#: ≥`STEM_LENGTH_SAFE_DEG` 且有头 → support；<`STEM_LENGTH_MIN_DEG` 无头 → 强 penalty；
#: <`STEM_LENGTH_MIN_DEG` 有头 → 弱 penalty（线擦除断段可能，不硬拒）。
STEM_LENGTH_SAFE_DEG = 3.0
STEM_LENGTH_MIN_DEG = 2.5
#: 厚度下限（deg）：低于它更像线擦除/碎片；只作为长度 support 的第二条件（实测正常干 0.07–0.27）。
STEM_THICKNESS_MIN_DEG = 0.05


@dataclass(frozen=True)
class Node:
    """一个候选节点（与检测器输出同坐标系，像素）：`local_score` 是初始软分。"""

    node_id: str
    kind: str
    index: int
    x: float
    y: float
    x0: float
    y0: float
    x1: float
    y1: float
    local_score: float = 1.0


@dataclass(frozen=True)
class Edge:
    """一条举证边：source → target；`kind` 只取 support/penalty，`reason` 写进证据。"""

    source: str
    target: str
    kind: str
    reason: str
    weight: float


@dataclass(frozen=True)
class Penalty:
    """一个节点上的扣分理由（最终结果里按节点聚合）。"""

    node_id: str
    reason: str
    weight: float


@dataclass(frozen=True)
class MissingCandidate:
    """硬锚与软分共同给出的漏检候选：TAB 有 digit 无 head / head 无 digit。

    `x`/`tab_x` 已按系统 Δx 偏置换算到符头坐标（`x_offset` 由调用方用 R-20 `calibrate_offset`
    校准），避免横向偏置把正常音符误记成漏检候选。
    """

    kind: str
    x: float
    y: float
    tab_x: float | None
    reason: str


@dataclass
class EvidenceGraph:
    """静态图：节点（确定序）+ support/penalty 边；构建后不再修改。"""

    nodes: tuple[Node, ...] = ()
    edges: tuple[Edge, ...] = ()
    penalties: tuple[Penalty, ...] = ()
    missing: tuple[MissingCandidate, ...] = ()
    anchor: dict = field(default_factory=dict)

    def by_id(self) -> dict[str, Node]:
        return {node.node_id: node for node in self.nodes}


@dataclass
class EvidenceResult:
    """打分结果：每节点 credibility、扣分理由、漏检候选与迭代收敛信息。"""

    scores: dict[str, float] = field(default_factory=dict)
    penalties: tuple[Penalty, ...] = ()
    missing: tuple[MissingCandidate, ...] = ()
    rounds: int = 0
    converged: bool = False
    support_edges: int = 0
    penalty_weight: dict[str, float] = field(default_factory=dict)

    def low_credibility(self, threshold: float = LOW_CREDIBILITY) -> tuple[str, ...]:
        """低于阈值的节点（按 id 排序，确定性）。"""
        return tuple(sorted(node_id for node_id, score in self.scores.items()
                            if score < threshold))

    def stats(self) -> dict:
        """汇总：分数分布、扣分理由计数、漏检候选计数。"""
        reasons: dict[str, int] = {}
        for penalty in self.penalties:
            reasons[penalty.reason] = reasons.get(penalty.reason, 0) + 1
        missing: dict[str, int] = {}
        for item in self.missing:
            missing[item.kind] = missing.get(item.kind, 0) + 1
        values = list(self.scores.values())
        return {
            "nodes": len(self.scores),
            "supportEdges": self.support_edges,
            "rounds": self.rounds,
            "converged": self.converged,
            "penalties": len(self.penalties),
            "penaltyReasons": reasons,
            "missing": missing,
            "lowCredibility": len(self.low_credibility()),
            "meanScore": round(sum(values) / len(values), 4) if values else 0.0,
        }


def _head_box(head) -> tuple[float, float, float, float]:
    """符头（中心坐标 + 宽高）→ bbox。"""
    half_w, half_h = float(head.width) / 2.0, float(head.height) / 2.0
    return (float(head.x) - half_w, float(head.y) - half_h,
            float(head.x) + half_w, float(head.y) + half_h)


def _nodes_of(symbols, dots: Sequence, deg: float) -> list[Node]:
    """检测器候选 → 节点（确定序：head→stem→beam→flag→rest→dot）。"""
    nodes: list[Node] = []
    for index, head in enumerate(getattr(symbols, "heads", ()) or ()):
        x0, y0, x1, y1 = _head_box(head)
        nodes.append(Node(f"head:{index}", "head", index, float(head.x), float(head.y),
                          x0, y0, x1, y1, 1.0))
    for index, stem in enumerate(getattr(symbols, "stems", ()) or ()):
        half = float(stem.thickness) / 2.0
        nodes.append(Node(f"stem:{index}", "stem", index, float(stem.x),
                          (float(stem.top) + float(stem.bottom)) / 2.0,
                          float(stem.x) - half, float(stem.top),
                          float(stem.x) + half, float(stem.bottom), 1.0))
    for index, beam in enumerate(getattr(symbols, "beams", ()) or ()):
        nodes.append(Node(f"beam:{index}", "beam", index,
                          (float(beam.x0) + float(beam.x1)) / 2.0,
                          (float(beam.top) + float(beam.bottom)) / 2.0,
                          float(beam.x0), float(beam.top), float(beam.x1),
                          float(beam.bottom), 1.0))
    for index, flag in enumerate(getattr(symbols, "flags", ()) or ()):
        if getattr(flag, "hooks", None) == 0:
            continue
        box = getattr(flag, "ink_bbox", None) or getattr(flag, "bbox", None) or (0, 0, 0, 0)
        x0, y0, x1, y1 = (float(value) for value in box)
        nodes.append(Node(f"flag:{index}", "flag", index, (x0 + x1) / 2.0, (y0 + y1) / 2.0,
                          x0, y0, x1, y1, 1.0))
    for index, rest in enumerate(getattr(symbols, "rests", ()) or ()):
        nodes.append(Node(f"rest:{index}", "rest", index,
                          float(rest.x) + float(rest.width) / 2.0,
                          float(rest.y) + float(rest.height) / 2.0,
                          float(rest.x), float(rest.y),
                          float(rest.x) + float(rest.width),
                          float(rest.y) + float(rest.height), 1.0))
    for index, dot in enumerate(dots or ()):
        x0, y0, x1, y1 = (float(value) for value in dot.bbox)
        nodes.append(Node(f"dot:{index}", "dot", index, (x0 + x1) / 2.0, (y0 + y1) / 2.0,
                          x0, y0, x1, y1, 1.0))
    return nodes


def _stem_heads(symbols) -> dict[int, tuple[int, ...]]:
    """符干下标 → 覆盖的符头下标。"""
    return {index: tuple(int(value) for value in getattr(stem, "head_indices", ()))
            for index, stem in enumerate(getattr(symbols, "stems", ()) or ())}


def _anchored(tab_x: Sequence[float], x: float, deg: float) -> bool:
    """该 x 附近是否有 TAB 攻击 onset（独立锚：只有"应该发声"的位置才罚缺支撑符号）。"""
    return any(abs(float(value) - float(x)) <= ATTACH_DX_DEG * deg for value in tab_x)


def _attach_edges(symbols, nodes: list[Node], edges: list[Edge],
                  penalties: list[Penalty], tab_x: Sequence[float], deg: float) -> None:
    """head↔stem、stem↔beam/flag、stem 长度一致性边与扣分（缺支撑只在 TAB 锚定处罚）。"""
    stem_heads = _stem_heads(symbols)
    heads = list(getattr(symbols, "heads", ()) or ())
    stems = list(getattr(symbols, "stems", ()) or ())
    for stem_index, indices in stem_heads.items():
        stem = stems[stem_index]
        length = (float(stem.bottom) - float(stem.top)) / deg
        thickness = float(stem.thickness) / deg
        if indices:
            for head_index in indices:
                edges.append(Edge(f"stem:{stem_index}", f"head:{head_index}", "support",
                                  "stem_attached_head", SUPPORT_WEIGHT))
                edges.append(Edge(f"head:{head_index}", f"stem:{stem_index}", "support",
                                  "head_attached_stem", SUPPORT_WEIGHT))
            if length >= STEM_LENGTH_SAFE_DEG and thickness >= STEM_THICKNESS_MIN_DEG:
                edges.append(Edge(f"stem:{stem_index}", f"stem:{stem_index}", "support",
                                  "stem_length_consistent", SUPPORT_WEIGHT))
            elif length < STEM_LENGTH_MIN_DEG:
                penalties.append(Penalty(f"stem:{stem_index}", "stem_short_with_head",
                                         PENALTY_STEMLESS_HEAD * 0.35))
        elif _anchored(tab_x, stem.x, deg):
            if length < STEM_LENGTH_MIN_DEG:
                penalties.append(Penalty(f"stem:{stem_index}", "stem_short_without_head",
                                         PENALTY_ORPHAN_STEM * 1.5))
            else:
                penalties.append(Penalty(f"stem:{stem_index}", "stem_without_head",
                                         PENALTY_ORPHAN_STEM))
    heads_with_stem = {index for indices in stem_heads.values() for index in indices}
    for head_index, head in enumerate(heads):
        if head_index in heads_with_stem:
            continue
        if getattr(head, "filled", None) is False:
            # 空心可能是 whole（合法无干）也可能是漏检干；pilot 保守不罚，记证据缺口。
            continue
        if _anchored(tab_x, head.x, deg):
            penalties.append(Penalty(f"head:{head_index}", "head_without_stem",
                                     PENALTY_STEMLESS_HEAD))
    stem_count = len(stems)
    for beam_index, beam in enumerate(getattr(symbols, "beams", ()) or ()):
        supports = [int(value) for value in getattr(beam, "stems", ())]
        supports = [value for value in supports if 0 <= value < stem_count]
        if len(supports) >= 2:
            for stem_index in supports:
                edges.append(Edge(f"stem:{stem_index}", f"beam:{beam_index}", "support",
                                  "beam_supported_by_stem", SUPPORT_WEIGHT))
        elif _anchored(tab_x, (float(beam.x0) + float(beam.x1)) / 2.0, deg):
            penalties.append(Penalty(f"beam:{beam_index}", "beam_under_supported",
                                     PENALTY_UNSUPPORTED_BEAM))
    for flag_index, flag in enumerate(getattr(symbols, "flags", ()) or ()):
        if getattr(flag, "hooks", None) in (0, None):
            continue
        stem = getattr(flag, "stem", None)
        if stem is None or not (0 <= int(stem) < stem_count):
            penalties.append(Penalty(f"flag:{flag_index}", "flag_without_stem",
                                     PENALTY_ORPHAN_STEM))
        else:
            edges.append(Edge(f"stem:{int(stem)}", f"flag:{flag_index}", "support",
                              "stem_carries_flag", SUPPORT_WEIGHT))


def _rest_edges(symbols, tab_x: Sequence[float], deg: float,
                penalties: list[Penalty]) -> None:
    """rest↔时间槽：休止落在 TAB 攻击槽上 → 扣分（rest 与发音不应同槽）。"""
    for index, rest in enumerate(getattr(symbols, "rests", ()) or ()):
        centre = float(rest.x) + float(rest.width) / 2.0
        if any(abs(centre - value) <= REST_CONFLICT_DX_DEG * deg for value in tab_x):
            penalties.append(Penalty(f"rest:{index}", "rest_on_attack_slot",
                                     PENALTY_REST_CONFLICT))


def _dot_edges(symbols, dots: Sequence, edges: list[Edge], penalties: list[Penalty]) -> None:
    """dot↔head/rest 锚定：锚点下标越界 → 扣分，否则 support。"""
    anchors = {"head": len(getattr(symbols, "heads", ()) or ()),
               "rest": len(getattr(symbols, "rests", ()) or ())}
    for index, dot in enumerate(dots or ()):
        anchor = str(getattr(dot, "anchor", ""))
        anchor_index = int(getattr(dot, "anchor_index", -1))
        if anchor not in anchors or not (0 <= anchor_index < anchors[anchor]):
            penalties.append(Penalty(f"dot:{index}", "dot_without_anchor", 1.0))
            continue
        edges.append(Edge(f"{anchor}:{anchor_index}", f"dot:{index}", "support",
                          "dot_on_anchor", SUPPORT_WEIGHT))


def _tie_edges(symbols, tied_heads: Sequence[int], deg: float,
               edges: list[Edge], penalties: list[Penalty]) -> None:
    """tie↔同音高前驱：tie 后半找不到左侧同 y 符头 → 扣分。"""
    heads = list(getattr(symbols, "heads", ()) or ())
    for head_index in tied_heads:
        if not (0 <= int(head_index) < len(heads)):
            continue
        head = heads[int(head_index)]
        source: int | None = None
        for candidate_index in range(int(head_index) - 1, -1, -1):
            previous = heads[candidate_index]
            if abs(float(head.y) - float(previous.y)) <= TIE_DY_DEG * deg:
                source = candidate_index
                break
        if source is None:
            penalties.append(Penalty(f"head:{int(head_index)}", "tie_without_source",
                                     PENALTY_TIE_ORPHAN))
        else:
            edges.append(Edge(f"head:{source}", f"head:{int(head_index)}", "support",
                              "tie_source", SUPPORT_WEIGHT))


def _anchor_missing(symbols, tab_onsets: Sequence, deg: float, x_offset: float = 0.0) -> tuple:
    """硬锚对账：TAB 有 digit 无 head → missing_head；head 无 digit → missing_digit。

    `x_offset` 是系统级 Δx 偏置（`head.x - onset.x` 的中位数）；连音后半在 TAB 上不印数字，
    `tied_heads` 里的头不记 missing_digit。
    """
    heads = list(getattr(symbols, "heads", ()) or ())
    tied = {int(value) for value in (getattr(symbols, "tied_heads", ()) or ())}
    tab_x = [float(getattr(onset, "x", onset)) + x_offset for onset in tab_onsets]
    missing: list[MissingCandidate] = []
    for onset in tab_onsets:
        x = float(getattr(onset, "x", onset)) + x_offset
        if not any(abs(float(head.x) - x) <= TAB_MATCH_DX_DEG * deg for head in heads):
            missing.append(MissingCandidate("missing_head", x, 0.0, x,
                                            "tab_digit_without_head"))
    for index, head in enumerate(heads):
        if index in tied:
            continue
        if not any(abs(float(head.x) - x) <= TAB_MATCH_DX_DEG * deg for x in tab_x):
            missing.append(MissingCandidate("missing_digit", float(head.x), float(head.y),
                                            None, "head_without_tab_digit"))
    return tuple(missing)


def build_graph(symbols, dots: Sequence = (), ties: Sequence[int] = (),
                tab_onsets: Sequence = (), deg: float = 20.0,
                x_offset: float = 0.0) -> EvidenceGraph:
    """检测器候选 + TAB onset → 静态证据图（节点/边/初始扣分/漏检候选/锚计数）。"""
    nodes = _nodes_of(symbols, dots, deg)
    edges: list[Edge] = []
    penalties: list[Penalty] = []
    ties = tuple(ties) or tuple(getattr(symbols, "tied_heads", ()) or ())
    tab_x = [float(getattr(origin, "x", origin)) + x_offset for origin in tab_onsets]
    _attach_edges(symbols, nodes, edges, penalties, tab_x, deg)
    _rest_edges(symbols, tab_x, deg, penalties)
    _dot_edges(symbols, dots, edges, penalties)
    _tie_edges(symbols, ties, deg, edges, penalties)
    heads_count = len(getattr(symbols, "heads", ()) or ())
    anchor = {
        "tabOnsets": len(tab_onsets),
        "heads": heads_count,
        "tabMinusHeads": len(tab_onsets) - heads_count,
        "xOffset": round(float(x_offset), 2),
    }
    return EvidenceGraph(nodes=tuple(nodes), edges=tuple(edges),
                         penalties=tuple(penalties),
                         missing=_anchor_missing(symbols, tab_onsets, deg, x_offset),
                         anchor=anchor)


def evaluate(graph: EvidenceGraph, rounds: int = MAX_ROUNDS) -> EvidenceResult:
    """确定性定点迭代：support 边抵消扣分，penalty 一次性；最多 `rounds` 轮至不动点。"""
    by_id = graph.by_id()
    support_count: dict[str, int] = {}
    seen: set[tuple[str, str]] = set()
    for edge in graph.edges:
        if edge.kind != "support" or edge.target not in by_id or edge.source not in by_id:
            continue
        if (edge.source, edge.target) in seen:
            continue
        seen.add((edge.source, edge.target))
        support_count[edge.target] = support_count.get(edge.target, 0) + 1
    penalty_of: dict[str, float] = {}
    for penalty in graph.penalties:
        penalty_of[penalty.node_id] = penalty_of.get(penalty.node_id, 0.0) + penalty.weight
    order = sorted(by_id)
    scores = {node_id: _clamp(by_id[node_id].local_score) for node_id in order}
    converged = False
    used_rounds = 0
    for round_index in range(1, max(1, int(rounds)) + 1):
        used_rounds = round_index
        previous = dict(scores)
        for node_id in order:
            support = SUPPORT_WEIGHT * min(2, support_count.get(node_id, 0))
            scores[node_id] = _clamp(
                by_id[node_id].local_score + support - penalty_of.get(node_id, 0.0))
        if max(abs(scores[key] - previous[key]) for key in order) < CONVERGE_EPS:
            converged = True
            break
    return EvidenceResult(
        scores=scores, penalties=graph.penalties, missing=graph.missing,
        rounds=used_rounds, converged=converged,
        support_edges=len(graph.edges), penalty_weight=penalty_of)


def _clamp(value: float) -> float:
    """分数夹到 [SCORE_MIN, SCORE_MAX]，保证迭代有界。"""
    return float(min(SCORE_MAX, max(SCORE_MIN, value)))
