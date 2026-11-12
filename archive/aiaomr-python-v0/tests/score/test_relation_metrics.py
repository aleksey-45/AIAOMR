"""关系指标 harness 与节点匹配协议（spec-structural-scoring §5.1/§5.4）。

测试里的 bbox/分数都是手算写死的：匹配权重 = IoU × 检测分，IoU < T_MATCH 的配对不可行。
"""

from __future__ import annotations

import pytest

from aiaomr.score.metrics import (
    ECE_MIN_SAMPLES,
    EDGE_STATUSES,
    EDGE_TYPES,
    MATCH_CLASS,
    NODE_KINDS,
    T_MATCH,
    decide_relations,
    evaluate_relations,
    match_nodes,
)


def _node(node_id: str, kind: str, *, bbox=None, key=None, score=None) -> dict:
    return {"id": node_id, "kind": kind, "bbox": bbox, "key": key, "score": score,
            "evidence": {}}


def _edge(edge_type: str, source_id: str, target_id: str, *, status="support",
          score=0.9, margin=None, evidence=None) -> dict:
    return {"edge_type": edge_type, "source_id": source_id, "target_id": target_id,
            "status": status, "score": score, "margin": margin,
            "evidence": [] if evidence is None else list(evidence)}


def _hand_graph():
    """3 检测头/3 GT 头、2 检测干/3 GT 干；head-stem 边 tp=2、fp=1、fn=1。"""
    gt_nodes = [
        _node("g_h1", "head", bbox=[0, 0, 10, 10]),
        _node("g_h2", "head", bbox=[20, 0, 30, 10]),
        _node("g_h3", "head", bbox=[40, 0, 50, 10]),
        _node("g_s1", "stem", bbox=[4, 10, 6, 30]),
        _node("g_s2", "stem", bbox=[24, 10, 26, 30]),
        _node("g_s3", "stem", bbox=[44, 10, 46, 30]),
    ]
    gt_edges = [
        _edge("head-stem", "g_h1", "g_s1", score=None),
        _edge("head-stem", "g_h2", "g_s2", score=None),
        _edge("head-stem", "g_h3", "g_s3", score=None),
    ]
    det_nodes = [
        _node("d_h1", "head", bbox=[0, 0, 10, 10], score=0.9),
        _node("d_h2", "head", bbox=[20, 0, 30, 10], score=0.9),
        _node("d_x", "head", bbox=[60, 0, 70, 10], score=0.9),
        _node("d_s1", "stem", bbox=[4, 10, 6, 30], score=0.9),
        _node("d_s2", "stem", bbox=[24, 10, 26, 30], score=0.9),
    ]
    det_edges = [
        _edge("head-stem", "d_h1", "d_s1", score=0.9),
        _edge("head-stem", "d_h2", "d_s2", score=0.9),
        _edge("head-stem", "d_h2", "d_s1", score=0.8),
    ]
    return {"nodes": det_nodes, "edges": det_edges}, {"nodes": gt_nodes, "edges": gt_edges}


def test_hand_calc_fixture():
    detect, gt = _hand_graph()
    artifact = evaluate_relations(detect, gt, corpus="handcalc")

    assert artifact["mode"] == "bbox"
    assert artifact["gtComplete"] is True
    assert artifact["matching"]["mode"] == "bbox"
    assert artifact["matching"]["T_match"] == T_MATCH
    assert artifact["matching"]["nodes"] == {"matched": 4, "tp": 4, "fp": 1, "fn": 2}
    assert [item["id"] for item in artifact["matching"]["unmatchedDetections"]] == ["d_x"]
    assert sorted(item["id"] for item in artifact["matching"]["unmatchedTruth"]) == [
        "g_h3", "g_s3",
    ]

    head_stem = artifact["edges"]["byType"]["head-stem"]
    assert head_stem["scored"] is True
    assert (head_stem["tp"], head_stem["fp"], head_stem["fn"]) == (2, 1, 1)
    assert head_stem["precision"] == 2 / 3
    assert head_stem["recall"] == 2 / 3
    assert head_stem["f1"] == 2 / 3
    assert head_stem["matched"] == 3
    assert head_stem["denominators"] == {"detected": 3, "truth": 3, "matched": 3}

    assert artifact["nodes"]["matched"] == 4
    assert artifact["nodes"]["fp"] == 1
    assert artifact["nodes"]["fn"] == 2
    assert artifact["nodes"]["precision"] == 4 / 5
    assert artifact["nodes"]["recall"] == 2 / 3
    assert artifact["nodes"]["byKind"]["head"] == {
        "detect": 3, "gt": 3, "matched": 2, "fp": 1, "fn": 1,
        "precision": 2 / 3, "recall": 2 / 3,
    }
    assert artifact["nodes"]["byKind"]["stem"]["matched"] == 2
    assert artifact["nodes"]["byKind"]["stem"]["fn"] == 1

    assert artifact["matched"] == 4
    assert (artifact["tp"], artifact["fp"], artifact["fn"]) == (2, 1, 1)
    assert artifact["denominators"] == {"detected": 3, "truth": 3, "matched": 3}
    assert artifact["coverage"]["decisions"] == {
        "accepted": 3, "abstained": 0, "conflict": 0,
    }
    assert artifact["coverage"]["ratio"] == 1.0
    assert artifact["acceptPrecision"]["accepted"] == 3
    assert artifact["acceptPrecision"]["value"] == 2 / 3
    assert artifact["ece"] is None
    assert artifact["calibration"]["status"] == "not_calibrated"

    points = {point["score"]: point for point in artifact["thresholds"]}
    assert len(points) >= 3
    assert points[0.0]["tp"] == 2
    assert points[0.5]["tp"] == 2 and points[0.5]["fp"] == 1
    assert points[0.9]["tp"] == 2 and points[0.9]["fp"] == 0 and points[0.9]["fn"] == 1
    assert points[0.9]["precision"] == 1.0
    assert points[1.0]["tp"] == 0 and points[1.0]["recall"] == 0.0
    assert points[1.0]["precision"] is None
    assert len({point["precision"] for point in artifact["thresholds"]}) >= 2


def test_max_weight_matching_beats_greedy():
    """贪心先拿 A-g1(0.9) 后 B 无可配；最大权二分拿 A-g2+B-g1=1.0。"""
    gt_nodes = [
        _node("g1", "head", bbox=[0, 0, 10, 10], score=None),
        _node("g2", "head", bbox=[0, 0, 10, 4.5], score=None),
    ]
    det_nodes = [
        _node("A", "head", bbox=[0, 0, 10, 9], score=1.0),
        _node("B", "head", bbox=[0, 5, 10, 10], score=1.0),
    ]
    match = match_nodes(det_nodes, gt_nodes)

    assert match.det_to_gt == {"A": "g2", "B": "g1"}
    assert match.weights == {"A": 0.5, "B": 0.5}
    assert match.unmatched_detect == ()

    weights = [[0.9, 0.5], [0.5, 0.0]]
    greedy = []
    free_rows, free_cols = {0, 1}, {0, 1}
    for weight, row, col in sorted(
        ((weights[r][c], r, c) for r in range(2) for c in range(2)), reverse=True
    ):
        if weight >= T_MATCH and row in free_rows and col in free_cols:
            greedy.append((row, col))
            free_rows.discard(row)
            free_cols.discard(col)
    assert greedy == [(0, 0)]


def test_class_mismatch_never_matches():
    gt_nodes = [_node("g_stem", "stem", bbox=[0, 0, 10, 10])]
    det_nodes = [_node("d_head", "head", bbox=[0, 0, 10, 10], score=1.0)]

    match = match_nodes(det_nodes, gt_nodes)

    assert match.det_to_gt == {}
    assert match.unmatched_detect == ("d_head",)
    assert match.unmatched_gt == ("g_stem",)


def test_t_match_boundary():
    """IoU 恰为 T_MATCH（0.3）的配对可行；IoU 0.29 不可行。"""
    on_boundary = [_node("g1", "head", bbox=[0, 0, 10, 3])]
    below = [_node("g1", "head", bbox=[0, 0, 10, 2.9])]
    det = [_node("d1", "head", bbox=[0, 0, 10, 10], score=1.0)]

    match = match_nodes(det, on_boundary)
    assert T_MATCH == 0.3
    assert match.det_to_gt == {"d1": "g1"}
    assert match.weights["d1"] == 0.3
    assert match_nodes(det, below).det_to_gt == {}


def test_chord_heads_match_one_to_one():
    """和弦多 head：每个检测头各配一个 GT 头；多出来的检测头记 FP，不合并。"""
    gt_nodes = [
        _node("g1", "head", bbox=[0, 0, 10, 10]),
        _node("g2", "head", bbox=[0, 12, 10, 22]),
        _node("g3", "head", bbox=[0, 24, 10, 34]),
    ]
    det_nodes = [
        _node("d1", "head", bbox=[0, 0, 10, 10], score=1.0),
        _node("d2", "head", bbox=[0, 12, 10, 22], score=1.0),
        _node("d3", "head", bbox=[0, 24, 10, 34], score=1.0),
        _node("d4", "head", bbox=[0, 2, 10, 12], score=1.0),
    ]
    match = match_nodes(det_nodes, gt_nodes)

    assert match.det_to_gt == {"d1": "g1", "d2": "g2", "d3": "g3"}
    assert match.unmatched_detect == ("d4",)
    assert all(len(det_ids) == 1 for det_ids in match.gt_to_det.values())


def test_chord_nodes_match_through_member_heads_not_bbox():
    """chord 是虚拟 onset 节点：bbox 完全相同也不算命中；靠匹配后的成员 head 结构匹配。"""
    gt_nodes = [
        _node("g1", "head", bbox=[0, 0, 10, 10]),
        _node("g2", "head", bbox=[0, 12, 10, 22]),
        _node("gc", "chord", bbox=[0, 0, 10, 22]),
    ]
    gt_edges = [
        _edge("chord-member", "g1", "gc", score=None),
        _edge("chord-member", "g2", "gc", score=None),
    ]
    det_nodes = [
        _node("d1", "head", bbox=[0, 0, 10, 10], score=1.0),
        _node("d2", "head", bbox=[0, 12, 10, 22], score=1.0),
        _node("dc", "chord", bbox=[0, 0, 10, 22], score=1.0),
    ]
    det_edges = [
        _edge("chord-member", "d1", "dc", score=0.9),
        _edge("chord-member", "d2", "dc", score=0.9),
    ]

    bbox_only = match_nodes(det_nodes, gt_nodes)
    assert bbox_only.det_to_gt == {"d1": "g1", "d2": "g2"}
    assert bbox_only.unmatched_detect == ("dc",)
    assert bbox_only.unmatched_gt == ("gc",)

    match = match_nodes(det_nodes, gt_nodes, detect_edges=det_edges, gt_edges=gt_edges)
    assert match.det_to_gt == {"d1": "g1", "d2": "g2", "dc": "gc"}

    artifact = evaluate_relations({"nodes": det_nodes, "edges": det_edges},
                                  {"nodes": gt_nodes, "edges": gt_edges})
    chord_member = artifact["edges"]["byType"]["chord-member"]
    assert (chord_member["tp"], chord_member["fp"], chord_member["fn"]) == (2, 0, 0)
    assert artifact["matching"]["multiToOne"]["chordStructural"] == 1


def test_beam_group_edges_fan_out_from_one_group():
    """beam-group 一对多：一个组节点接多条 beam-group 边，每条边仍是一对一端点。"""
    gt_nodes = [
        _node("g_b1", "beam_segment", bbox=[0, 0, 40, 8]),
        _node("g_b2", "beam_segment", bbox=[60, 0, 100, 8]),
        _node("g_group", "beam_group", bbox=[0, 0, 100, 8]),
    ]
    gt_edges = [
        _edge("beam-group", "g_b1", "g_group", score=None),
        _edge("beam-group", "g_b2", "g_group", score=None),
    ]
    det_nodes = [
        _node("d_b1", "beam_segment", bbox=[0, 0, 40, 8], score=1.0),
        _node("d_b2", "beam_segment", bbox=[60, 0, 100, 8], score=1.0),
        _node("d_group", "beam_group", bbox=[0, 0, 100, 8], score=1.0),
    ]
    det_edges = [
        _edge("beam-group", "d_b1", "d_group", score=0.9),
        _edge("beam-group", "d_b2", "d_group", score=0.9),
    ]
    match = match_nodes(det_nodes, gt_nodes, detect_edges=det_edges, gt_edges=gt_edges)

    assert match.det_to_gt == {"d_b1": "g_b1", "d_b2": "g_b2", "d_group": "g_group"}
    assert match.gt_to_det["g_group"] == ("d_group",)
    artifact = evaluate_relations({"nodes": det_nodes, "edges": det_edges},
                                  {"nodes": gt_nodes, "edges": gt_edges})
    beam_group = artifact["edges"]["byType"]["beam-group"]
    assert (beam_group["tp"], beam_group["fp"], beam_group["fn"]) == (2, 0, 0)


def test_key_mode_matches_truth_derived_notes():
    """key 模式：note 级 GT 用 (measure, beat, string, fret) 全等键匹配。"""
    gt_nodes = [
        _node("g_n1", "head", key={"measure": 1, "beat": 1, "string": 2, "fret": 3}),
        _node("g_n2", "head", key={"measure": 1, "beat": 1, "string": 3, "fret": 5}),
        _node("g_n3", "head", key={"measure": 1, "beat": 2, "string": 2, "fret": 0}),
    ]
    det_nodes = [
        _node("d_n1", "head", key={"measure": 1, "beat": 1, "string": 2, "fret": 3},
              bbox=[0, 0, 10, 10]),
        _node("d_n2", "head", key={"measure": 1, "beat": 1, "string": 3, "fret": 4},
              bbox=[10, 0, 20, 10]),
    ]
    match = match_nodes(det_nodes, gt_nodes, mode="key")

    assert match.mode == "key"
    assert match.det_to_gt == {"d_n1": "g_n1"}
    assert match.unmatched_detect == ("d_n2",)
    assert match.unmatched_gt == ("g_n2", "g_n3")


def test_key_mode_evaluate_derived_relations():
    """key 模式评 truth 派生的 tab-note/chord-member/tie（chord 是虚拟 onset 节点）。"""
    def key(measure, beat, fret=None, string=None):
        payload = {"measure": measure, "beat": beat}
        if string is not None:
            payload["string"] = string
        if fret is not None:
            payload["fret"] = fret
        return payload

    gt_nodes = [
        _node("g_tab", "tab_block", key=key(1, 1, string=2, fret=3)),
        _node("g_h", "head", key=key(1, 1, string=2, fret=3)),
        _node("g_h2", "head", key=key(1, 1, string=3, fret=5)),
        _node("g_h3", "head", key=key(1, 2, string=2, fret=0)),
        _node("g_chord", "chord", key=key(1, 1)),
    ]
    gt_edges = [
        _edge("tab-note", "g_tab", "g_h", score=None),
        _edge("chord-member", "g_h", "g_chord", score=None),
        _edge("chord-member", "g_h2", "g_chord", score=None),
        _edge("tie", "g_h2", "g_h3", score=None),
    ]
    det_nodes = [
        _node("d_tab", "tab_block", key=key(1, 1, string=2, fret=3)),
        _node("d_h", "head", key=key(1, 1, string=2, fret=3)),
        _node("d_h2", "head", key=key(1, 1, string=3, fret=5)),
        _node("d_h3", "head", key=key(1, 2, string=2, fret=0)),
        _node("d_chord", "chord", key=key(1, 1)),
    ]
    det_edges = [
        _edge("tab-note", "d_tab", "d_h", score=0.9),
        _edge("chord-member", "d_h", "d_chord", score=0.8),
        _edge("chord-member", "d_h2", "d_chord", score=0.8),
        _edge("tie", "d_h2", "d_h3", score=0.7),
        _edge("tie", "d_h", "d_h3", score=0.6),
    ]
    artifact = evaluate_relations({"nodes": det_nodes, "edges": det_edges},
                                  {"nodes": gt_nodes, "edges": gt_edges}, corpus="keys")

    assert artifact["mode"] == "key"
    assert artifact["matching"]["mode"] == "key"
    by_type = artifact["edges"]["byType"]
    assert (by_type["tab-note"]["tp"], by_type["tab-note"]["fp"]) == (1, 0)
    assert (by_type["chord-member"]["tp"], by_type["chord-member"]["fp"]) == (2, 0)
    assert (by_type["tie"]["tp"], by_type["tie"]["fp"], by_type["tie"]["fn"]) == (1, 1, 0)


def test_internal_self_consistency_report():
    detect = {
        "nodes": [
            *[_node(f"h{index}", "head") for index in range(1, 5)],
            _node("s1", "stem"), _node("s2", "stem"),
            _node("f1", "flag"), _node("f2", "flag"),
            _node("b1", "beam_segment"), _node("b2", "beam_segment"),
            _node("b3", "beam_segment"),
            _node("bgA", "beam_group"), _node("bgB", "beam_group"),
            _node("t1", "tab_block"), _node("t2", "tab_block"), _node("t3", "tab_block"),
            _node("r1", "rest"), _node("r2", "rest"),
        ],
        "edges": [
            _edge("head-stem", "h1", "s1"), _edge("head-stem", "h2", "s1"),
            _edge("head-stem", "h3", "s1"),
            _edge("beam-group", "b1", "bgA", status="neutral"),
            _edge("beam-group", "b2", "bgA", status="neutral"),
            _edge("beam-group", "b3", "bgB"),
            _edge("stem-beam", "s1", "b1"), _edge("stem-beam", "s2", "b1"),
            _edge("stem-beam", "s1", "b2"), _edge("stem-beam", "s1", "b3"),
            _edge("flag-stem", "f1", "s1"),
            _edge("tab-note", "t1", "h1"), _edge("tab-note", "t2", "h2"),
            _edge("rest-tab", "r1", "t1"),
        ],
    }
    artifact = evaluate_relations(detect)

    assert artifact["mode"] == "internal"
    assert artifact["gt"] is None
    assert "nodes" not in artifact
    assert "edges" not in artifact
    assert "thresholds" not in artifact
    internal = artifact["internal"]
    assert internal["headStem"] == {"heads": 4, "attached": 3, "unattachedRate": 0.25,
                                    "stems": 2, "withHead": 1, "headlessRate": 0.5}
    assert internal["beamGroup"] == {
        "groups": 2, "evaluable": 2, "inconsistent": 1, "rate": 0.5,
        "byStatus": {"support": 1, "negative": 0, "neutral": 2}, "neutralEdges": 2,
        "classification": {"uniform": 0, "legal_mixture": 0, "conflict": 0, "missing": 2},
        "classified": 0, "conflictRate": None, "layerRate": None,
    }
    assert internal["flagStem"] == {"flags": 2, "attached": 1, "rate": 0.5}
    assert internal["tabNote"] == {"tabBlocks": 3, "onsetHit": 2, "rate": 2 / 3}
    assert internal["restTab"] == {"rests": 2, "conflicts": 1, "rate": 0.5}
    # bgA 的组归属边全标 neutral（组内入射数不一致），仍必须进梁组分母。
    assert internal["beamGroup"]["evaluable"] == 2


def test_beam_group_inconsistency_keeps_neutral_edges():
    """组内入射数不一致的组会被生产者标成 neutral；只用 support 建组会漏掉整组。"""
    def graph(segment_stems: dict[str, tuple[str, ...]]) -> dict:
        nodes = [
            _node("s1", "stem"), _node("s2", "stem"),
            _node("b1", "beam_segment"), _node("b2", "beam_segment"),
            _node("bg", "beam_group"),
        ]
        edges = [_edge("beam-group", "b1", "bg", status="neutral"),
                 _edge("beam-group", "b2", "bg", status="neutral")]
        for segment_id, stem_ids in segment_stems.items():
            edges.extend(_edge("stem-beam", stem_id, segment_id) for stem_id in stem_ids)
        return {"nodes": nodes, "edges": edges}

    inconsistent = evaluate_relations(graph({"b1": ("s1", "s2"), "b2": ("s1",)}))
    assert inconsistent["internal"]["beamGroup"] == {
        "groups": 1, "evaluable": 1, "inconsistent": 1, "rate": 1.0,
        "byStatus": {"support": 0, "negative": 0, "neutral": 2}, "neutralEdges": 2,
        "classification": {"uniform": 0, "legal_mixture": 0, "conflict": 0, "missing": 1},
        "classified": 0, "conflictRate": None, "layerRate": None,
    }
    consistent = evaluate_relations(graph({"b1": ("s1",), "b2": ("s2",)}))
    assert consistent["internal"]["beamGroup"] == {
        "groups": 1, "evaluable": 1, "inconsistent": 0, "rate": 0.0,
        "byStatus": {"support": 0, "negative": 0, "neutral": 2}, "neutralEdges": 2,
        "classification": {"uniform": 0, "legal_mixture": 0, "conflict": 0, "missing": 1},
        "classified": 0, "conflictRate": None, "layerRate": None,
    }


def test_beam_group_classification_counts_and_rates():
    """uniform/legal_mixture/conflict/missing 按组计数；rates 分母=非 missing 组数。"""
    nodes = [
        *[_node(f"s{index}", "stem") for index in (1, 2, 3)],
        _node("a1", "beam_segment"), _node("a2", "beam_segment"),
        _node("b1", "beam_segment"), _node("b2", "beam_segment"),
        _node("b3", "beam_segment"),
        _node("c1", "beam_segment"), _node("c2", "beam_segment"),
        _node("d1", "beam_segment"),
        _node("gA", "beam_group"), _node("gB", "beam_group"),
        _node("gC", "beam_group"), _node("gD", "beam_group"),
    ]
    evidence = {
        "uniform": ("group:gA", "classification:uniform", "incidents:1,1"),
        "legal_mixture": ("group:gB", "classification:legal_mixture", "incidents:2,2,1"),
        "conflict": ("group:gC", "classification:conflict", "incidents:2,1"),
    }

    def _group(group_id, segments, kind, status):
        return [_edge("beam-group", segment, group_id, status=status,
                      evidence=evidence[kind]) for segment in segments]

    def _stems(stem_ids, segment_id):
        return [_edge("stem-beam", stem_id, segment_id) for stem_id in stem_ids]

    edges = [
        *_group("gA", ("a1", "a2"), "uniform", "support"),
        *_group("gB", ("b1", "b2", "b3"), "legal_mixture", "support"),
        *_group("gC", ("c1", "c2"), "conflict", "neutral"),
        _edge("beam-group", "d1", "gD", evidence=("group:gD",)),
        *_stems(("s1",), "a1"), *_stems(("s2",), "a2"),
        *_stems(("s1", "s2"), "b1"), *_stems(("s1", "s2"), "b2"),
        *_stems(("s3",), "b3"),
        *_stems(("s1", "s2"), "c1"), *_stems(("s1",), "c2"),
        *_stems(("s3",), "d1"),
    ]
    internal = evaluate_relations({"nodes": nodes, "edges": edges})["internal"]

    assert internal["beamGroup"] == {
        "groups": 4, "evaluable": 4, "inconsistent": 2, "rate": 0.5,
        "byStatus": {"support": 6, "negative": 0, "neutral": 2}, "neutralEdges": 2,
        "classification": {"uniform": 1, "legal_mixture": 1, "conflict": 1, "missing": 1},
        "classified": 3, "conflictRate": 1 / 3, "layerRate": 1 - 1 / 3,
    }


def test_gt_scope_controls_scoring():
    gt_nodes = [
        _node("g_h", "head", bbox=[0, 0, 10, 10]),
        _node("g_s", "stem", bbox=[4, 10, 6, 30]),
        _node("g_tab", "tab_block", bbox=[0, 0, 8, 8]),
    ]
    det_nodes = [
        _node("d_h", "head", bbox=[0, 0, 10, 10], score=1.0),
        _node("d_s", "stem", bbox=[4, 10, 6, 30], score=1.0),
        _node("d_tab", "tab_block", bbox=[0, 0, 8, 8], score=1.0),
    ]
    gt_edges = [
        _edge("head-stem", "g_h", "g_s", score=None),
        _edge("tab-note", "g_tab", "g_h", score=None),
    ]
    det_edges = [
        _edge("head-stem", "d_h", "d_s", score=0.9),
        _edge("tab-note", "d_tab", "d_h", score=0.9),
    ]
    detect = {"nodes": det_nodes, "edges": det_edges}
    gt = {"nodes": gt_nodes, "edges": gt_edges,
          "scope": {"edgeTypes": ["head-stem"], "complete": True}}

    artifact = evaluate_relations(detect, gt)

    assert artifact["gtComplete"] is True
    assert artifact["gtScope"] == {"edgeTypes": ["head-stem"], "complete": True}
    assert artifact["edges"]["byType"]["head-stem"]["scored"] is True
    assert artifact["edges"]["byType"]["head-stem"]["tp"] == 1
    tab_note = artifact["edges"]["byType"]["tab-note"]
    assert tab_note["scored"] is False
    assert tab_note["reason"] == "out_of_scope"
    assert tab_note["tp"] is None and tab_note["denominators"] is None
    assert tab_note["detectSide"]["edges"] == 1
    assert tab_note["detectSide"]["accepted"] == 1
    assert tab_note["thresholds"] == []

    gt["scope"] = {"edgeTypes": ["head-stem"], "complete": False}
    artifact = evaluate_relations(detect, gt)
    assert artifact["gtComplete"] is False
    head_stem = artifact["edges"]["byType"]["head-stem"]
    assert head_stem["scored"] is False
    assert head_stem["reason"] == "gt_incomplete"
    assert head_stem["tp"] is None
    assert head_stem["detectSide"]["edges"] == 1


def test_status_and_decision_are_separate():
    edges = [
        _edge("head-stem", "h1", "s1", score=0.9),
        _edge("head-stem", "h1", "s2", score=0.2),
        _edge("flag-stem", "f1", "s1", status="neutral", score=0.9),
        _edge("dot-attach", "d1", "h1", status="negative", score=0.9),
        _edge("head-stem", "h2", "s2", score=0.8),
        _edge("head-stem", "h2", "s2", status="negative", score=0.7),
    ]
    decided = decide_relations(edges, threshold=0.5)

    assert [edge["decision"] for edge in decided] == [
        "accepted", "abstained", "abstained", "abstained", "conflict", "conflict",
    ]
    assert [edge["status"] for edge in edges] == [
        "support", "support", "neutral", "negative", "support", "negative",
    ]
    assert all("decision" not in edge for edge in edges)


def test_closed_sets_and_bool_only_edge_rejected():
    assert frozenset({
        "head", "stem", "beam_segment", "beam_group", "flag", "rest", "dot",
        "accidental", "tie_arc", "tab_block", "chord",
    }) == NODE_KINDS
    assert EDGE_TYPES == (
        "head-stem", "stem-beam", "beam-group", "flag-stem", "tab-note",
        "rest-tab", "dot-attach", "tie", "chord-member",
    )
    assert EDGE_STATUSES == ("support", "negative", "neutral")
    assert {kind: kind for kind in NODE_KINDS} == MATCH_CLASS

    detect, gt = _hand_graph()
    detect["edges"].append({"edge_type": "head-stem", "source_id": "d_h1",
                            "target_id": "d_s2", "present": True})
    with pytest.raises(ValueError, match="bool-only"):
        evaluate_relations(detect, gt)


def test_invalid_edges_are_rejected():
    nodes = [_node("h1", "head", bbox=[0, 0, 10, 10]),
             _node("s1", "stem", bbox=[4, 10, 6, 30]),
             _node("d1", "dot", bbox=[20, 0, 22, 2]),
             _node("arc1", "tie_arc", bbox=[0, 20, 30, 24]),
             _node("c1", "chord", bbox=[0, 0, 10, 10])]
    template = {"nodes": nodes, "edges": []}

    def _reject(edge):
        with pytest.raises(ValueError):
            evaluate_relations({"nodes": nodes, "edges": [edge]}, template)

    _reject(_edge("head-head", "h1", "s1"))
    _reject(_edge("head-stem", "s1", "h1"))
    _reject(_edge("dot-attach", "d1", "s1"))
    _reject(_edge("head-stem", "h1", "missing"))
    _reject(_edge("head-stem", "h1", "s1", status="accepted"))
    _reject(_edge("head-stem", "h1", "s1", score=1.5))
    _reject(_edge("chord-member", "c1", "h1"))
    _reject(_edge("flags-stem", "arc1", "s1"))


def test_ece_reported_when_enough_samples():
    """100 条全对、分全 0.5 的边：ECE = |0.5-1.0| = 0.5（达到最小样本数才报）。"""
    def key(measure):
        return {"measure": measure, "beat": 1, "string": 2, "fret": 0}

    gt_nodes, det_nodes, gt_edges, det_edges = [], [], [], []
    for index in range(1, ECE_MIN_SAMPLES + 1):
        gt_nodes.append(_node(f"g_h{index}", "head", key=key(index)))
        gt_nodes.append(_node(f"g_s{index}", "stem", key={"measure": index, "beat": 1}))
        det_nodes.append(_node(f"d_h{index}", "head", key=key(index)))
        det_nodes.append(_node(f"d_s{index}", "stem", key={"measure": index, "beat": 1}))
        gt_edges.append(_edge("head-stem", f"g_h{index}", f"g_s{index}", score=None))
        det_edges.append(_edge("head-stem", f"d_h{index}", f"d_s{index}", score=0.5))
    artifact = evaluate_relations({"nodes": det_nodes, "edges": det_edges},
                                  {"nodes": gt_nodes, "edges": gt_edges})

    assert artifact["mode"] == "key"
    assert artifact["acceptPrecision"]["accepted"] == ECE_MIN_SAMPLES
    assert artifact["ece"] == 0.5
    assert artifact["calibration"]["status"] == "provisional_not_calibrated"
    assert artifact["calibration"]["samples"] == ECE_MIN_SAMPLES


def test_artifact_has_required_threshold_points():
    detect, gt = _hand_graph()
    artifact = evaluate_relations(detect, gt, corpus="handcalc")

    assert artifact["corpus"] == "handcalc"
    assert artifact["version"] == 1
    assert artifact["generator"] == "tools/relation_metrics.py"
    assert artifact["samples"]["detectNodes"] == 5
    assert artifact["samples"]["gtEdges"] == 3
    assert len(artifact["thresholds"]) >= 3
    for edge_type in EDGE_TYPES:
        block = artifact["edges"]["byType"][edge_type]
        for field in ("matched", "tp", "fp", "fn", "precision", "recall", "f1",
                      "denominators", "thresholds"):
            assert field in block
        assert len(block["thresholds"]) >= 3
