"""关系指标 harness 与节点匹配协议（spec-structural-scoring §5.1/§5.4）。"""

from .artifact import ECE_BINS, ECE_MIN_SAMPLES
from .matching import (
    DECISION_STATES,
    EDGE_STATUSES,
    EDGE_TYPES,
    MATCH_CLASS,
    NODE_KINDS,
    T_MATCH,
    NodeMatch,
    match_nodes,
    validate_edges,
    validate_nodes,
)
from .relations import (
    DEFAULT_THRESHOLD,
    PROBING_THRESHOLDS,
    decide_relations,
    evaluate_relations,
)

__all__ = [
    "DEFAULT_THRESHOLD",
    "DECISION_STATES",
    "ECE_BINS",
    "ECE_MIN_SAMPLES",
    "EDGE_STATUSES",
    "EDGE_TYPES",
    "MATCH_CLASS",
    "NODE_KINDS",
    "PROBING_THRESHOLDS",
    "T_MATCH",
    "NodeMatch",
    "decide_relations",
    "evaluate_relations",
    "match_nodes",
    "validate_edges",
    "validate_nodes",
]
