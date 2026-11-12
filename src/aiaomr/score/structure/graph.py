"""符号图（spec-structural-scoring §1.2）：每系统一张，节点 + 带证据的关系边。

图只承载"候选是什么 + 关系边有没有证据"，不做接受/时值决策（`decision` 恒 None）。
规模护栏按系统截断（超限记 `truncated_nodes/edges`），节点/边按类与 id 确定性排序，
保证同一输入产出逐字节稳定的 JSON。JSON 契约与 P0 关系指标 harness 的
node/edge schema 一致，`judgement_edges()` 再补 system/measure 供 judgements.json。
"""

from __future__ import annotations

from dataclasses import dataclass, field

from .candidates import (
    EDGE_STATUSES,
    EDGE_TYPES,
    KIND_ORDER,
    NODE_KINDS,
    BBox,
    Candidate,
    TabBlockCandidate,
)
from .relations import RelationEdge, build_edges, edge_sort_key

#: 每系统节点上限（性能护栏；实测两语料单系统最多约 100 节点，见 dump 统计）。
MAX_NODES_PER_SYSTEM = 800
#: 每系统关系边上限（同上，实测单系统最多约数百条）。
MAX_EDGES_PER_SYSTEM = 1600

_NODE_RANK = {kind: index for index, kind in enumerate(KIND_ORDER)}


@dataclass(frozen=True)
class SymbolNode:
    """图节点：候选的只读投影；`key` 带 measure/string/fret 供 key 模式匹配。"""

    id: str
    kind: str
    bbox: BBox | None
    score: float | None
    margin: float | None
    evidence: tuple[str, ...] = ()
    key: dict = field(default_factory=dict)

    def __post_init__(self) -> None:
        if self.kind not in NODE_KINDS:
            raise ValueError(f"未知节点 kind：{self.kind!r}（闭集见 NODE_KINDS）")
        if self.bbox is not None and len(self.bbox) != 4:
            raise ValueError(f"bbox 必须是 4 个数 [x0, y0, x1, y1]，收到 {self.bbox!r}")
        if self.score is not None and not 0.0 <= float(self.score) <= 1.0:
            raise ValueError(f"节点 score 必须在 0..1，收到 {self.score!r}")
        object.__setattr__(self, "evidence", tuple(self.evidence))

    def to_json(self) -> dict:
        """P0-metrics 的 node schema：{id, kind, bbox, key, score, margin, evidence}。"""
        return {
            "id": self.id,
            "kind": self.kind,
            "bbox": list(self.bbox) if self.bbox is not None else None,
            "key": dict(self.key),
            "score": self.score,
            "margin": self.margin,
            "evidence": list(self.evidence),
        }


@dataclass(frozen=True)
class SymbolGraph:
    """一个系统的符号图；`warnings` 记截断等 abstain 原因（不静默丢失）。"""

    system: int
    page: int
    deg: float
    nodes: tuple[SymbolNode, ...]
    edges: tuple[RelationEdge, ...]
    beam_group_classes: tuple[str, ...] = ()
    dropped_nodes: int = 0
    dropped_edges: int = 0
    warnings: tuple[str, ...] = ()
    unavailable: tuple[str, ...] = ()

    def to_metrics_json(self) -> dict:
        """图 → P0 关系指标 harness 的每系统输入（nodes/edges 数组）。"""
        return {
            "system": self.system,
            "page": self.page,
            "deg": self.deg,
            "nodes": [node.to_json() for node in self.nodes],
            "edges": [_edge_json(edge) for edge in self.edges],
        }

    def judgement_edges(self) -> list[dict]:
        """`judgements.relations[]` 的行：在多系统图里补 system/measure。"""
        measures = {node.id: node.key.get("measure") for node in self.nodes}
        rows: list[dict] = []
        for edge in self.edges:
            measure = measures.get(edge.source_id)
            if measure is None:
                measure = measures.get(edge.target_id)
            rows.append({
                **_edge_json(edge),
                "system": self.system,
                "measure": measure,
            })
        return rows

    def counts(self) -> dict:
        """事件/汇总用的计数：节点、边、按类型、按状态、abstain（neutral）、截断、
        梁组分类（P2 组级投票口径）。"""
        by_type: dict[str, int] = {}
        by_status = {status: 0 for status in EDGE_STATUSES}
        for edge in self.edges:
            by_type[edge.edge_type] = by_type.get(edge.edge_type, 0) + 1
            by_status[edge.status] += 1
        beam_groups = {
            "groups": len(self.beam_group_classes),
            "uniform": self.beam_group_classes.count("uniform"),
            "legalMixture": self.beam_group_classes.count("legal_mixture"),
            "conflict": self.beam_group_classes.count("conflict"),
        }
        return {
            "systems": 1,
            "nodes": len(self.nodes),
            "edges": len(self.edges),
            "byType": {key: by_type[key] for key in EDGE_TYPES if key in by_type},
            "byStatus": {key: value for key, value in by_status.items() if value},
            "abstain": by_status["neutral"],
            "truncated": self.dropped_nodes + self.dropped_edges,
            "beamGroups": beam_groups,
        }


def _edge_json(edge: RelationEdge) -> dict:
    return {
        "edge_type": edge.edge_type,
        "source_id": edge.source_id,
        "target_id": edge.target_id,
        "status": edge.status,
        "decision": edge.decision,
        "score": edge.score,
        "margin": edge.margin,
        "evidence": list(edge.evidence),
    }


def _node_key(candidate: Candidate) -> dict:
    key: dict = {}
    if candidate.measure is not None:
        key["measure"] = candidate.measure
    if isinstance(candidate, TabBlockCandidate):
        key["string"] = candidate.string
        key["fret"] = candidate.fret
    return key


def _node_of(candidate: Candidate) -> SymbolNode:
    return SymbolNode(
        id=candidate.id, kind=candidate.kind, bbox=candidate.bbox,
        score=candidate.score, margin=candidate.margin,
        evidence=candidate.evidence, key=_node_key(candidate))


def _node_sort_key(node: SymbolNode) -> tuple:
    x0 = node.bbox[0] if node.bbox is not None else 0.0
    return (_NODE_RANK.get(node.kind, len(_NODE_RANK)),
            node.key.get("measure") or 0, x0, node.id)


def _kept_nodes(nodes: list[SymbolNode], limit: int) -> tuple[list[SymbolNode], int]:
    nodes.sort(key=_node_sort_key)
    dropped = max(0, len(nodes) - limit)
    return nodes[:limit], dropped


def _kept_edges(edges: list[RelationEdge], ids: set[str], limit: int) -> tuple[list[RelationEdge], int]:
    kept = [edge for edge in edges
            if edge.source_id in ids and edge.target_id in ids]
    kept.sort(key=edge_sort_key)
    dropped = max(0, len(kept) - limit)
    return kept[:limit], dropped


def build_system_graph(
    candidates,
    *,
    system: int,
    page: int,
    deg: float,
    max_nodes: int = MAX_NODES_PER_SYSTEM,
    max_edges: int = MAX_EDGES_PER_SYSTEM,
) -> SymbolGraph:
    """候选 → 每系统符号图：先截节点、再截边，超限记 warnings（不抛、不静默）。"""
    edges, groups, chords = build_edges(candidates, deg)
    nodes = [_node_of(candidate) for candidate in candidates.iter_candidates()]
    nodes += [_node_of(group) for group in groups]
    nodes += [_node_of(chord) for chord in chords]
    nodes, dropped_nodes = _kept_nodes(nodes, max_nodes)
    kept_ids = {node.id for node in nodes}
    kept, dropped_edges = _kept_edges(edges, kept_ids, max_edges)
    warnings: list[str] = []
    if dropped_nodes:
        warnings.append(f"truncated_nodes:{dropped_nodes}")
    if dropped_edges:
        warnings.append(f"truncated_edges:{dropped_edges}")
    return SymbolGraph(
        system=system, page=page, deg=deg,
        nodes=tuple(nodes), edges=tuple(kept),
        beam_group_classes=tuple(group.classification for group in groups),
        dropped_nodes=dropped_nodes, dropped_edges=dropped_edges,
        warnings=tuple(warnings), unavailable=tuple(getattr(candidates, "unavailable", ())),
    )


def graphs_counts(graphs: list[SymbolGraph]) -> dict:
    """多系统图 → 汇总计数（`read.relations` 事件与 dump 的 stats 共用）。"""
    by_type: dict[str, int] = {}
    by_status = {status: 0 for status in EDGE_STATUSES}
    nodes = edges = abstain = truncated = 0
    beam_groups = {"groups": 0, "uniform": 0, "legalMixture": 0, "conflict": 0}
    for graph in graphs:
        counts = graph.counts()
        nodes += counts["nodes"]
        edges += counts["edges"]
        abstain += counts["abstain"]
        truncated += counts["truncated"]
        for key, value in counts["byType"].items():
            by_type[key] = by_type.get(key, 0) + value
        for key, value in counts["byStatus"].items():
            by_status[key] += value
        for key, value in counts["beamGroups"].items():
            beam_groups[key] += value
    return {
        "systems": len(graphs),
        "nodes": nodes,
        "edges": edges,
        "byType": {key: by_type[key] for key in EDGE_TYPES if key in by_type},
        "byStatus": {key: value for key, value in by_status.items() if value},
        "abstain": abstain,
        "truncated": truncated,
        "beamGroups": beam_groups,
    }
