"""结构层（P1，spec-structural-scoring §1/§2）：候选 → 符号图/关系边。

只暴露候选、分数与关系证据，不改变旧决策（`score/staff/rhythm.py` 不许动）；class-5
才在 read 阶段接线，class-3 不构建、不写新字段、不发事件。
"""

from __future__ import annotations

from .candidates import (
    DECISIONS,
    EDGE_STATUSES,
    EDGE_TYPES,
    KIND_ORDER,
    NODE_KINDS,
    BeamGroupCandidate,
    BeamSegmentCandidate,
    Candidate,
    ChordCandidate,
    DotCandidate,
    FlagCandidate,
    HeadCandidate,
    RelationEdge,
    RestCandidate,
    StemCandidate,
    SystemCandidates,
    TabBlockCandidate,
    TieCandidate,
)
from .dump import DUMP_VERSION, structure_payload, write_structure_dump
from .graph import (
    MAX_EDGES_PER_SYSTEM,
    MAX_NODES_PER_SYSTEM,
    SymbolGraph,
    SymbolNode,
    build_system_graph,
    graphs_counts,
)
from .pages import VIDEO_SCALE_DEG_MAX, extract_page_graphs
from .relations import build_edges

__all__ = [
    "DECISIONS",
    "DUMP_VERSION",
    "EDGE_STATUSES",
    "EDGE_TYPES",
    "KIND_ORDER",
    "MAX_EDGES_PER_SYSTEM",
    "MAX_NODES_PER_SYSTEM",
    "NODE_KINDS",
    "VIDEO_SCALE_DEG_MAX",
    "BeamGroupCandidate",
    "BeamSegmentCandidate",
    "Candidate",
    "ChordCandidate",
    "DotCandidate",
    "FlagCandidate",
    "HeadCandidate",
    "RelationEdge",
    "RestCandidate",
    "StemCandidate",
    "SymbolGraph",
    "SymbolNode",
    "SystemCandidates",
    "TabBlockCandidate",
    "TieCandidate",
    "build_edges",
    "build_system_graph",
    "extract_page_graphs",
    "graphs_counts",
    "structure_payload",
    "write_structure_dump",
]
