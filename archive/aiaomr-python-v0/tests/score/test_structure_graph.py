"""P1 符号图（spec-structural-scoring §1.2）：节点/边契约、上限截断、确定性、class-3 不接线。

图只暴露候选与关系边，不做时值/接受决策（`decision` 先留 None，P2/P3 才约简）。
"""

from __future__ import annotations

from types import SimpleNamespace

import pytest

from aiaomr.cli.stage_read import build_read_relations
from aiaomr.cli.stage_verify import relations_for_judgements
from aiaomr.score.structure.candidates import (
    EDGE_TYPES,
    NODE_KINDS,
    HeadCandidate,
    StemCandidate,
    SystemCandidates,
)
from aiaomr.score.structure.dump import structure_payload
from aiaomr.score.structure.graph import (
    MAX_EDGES_PER_SYSTEM,
    MAX_NODES_PER_SYSTEM,
    SymbolGraph,
    SymbolNode,
    build_system_graph,
    graphs_counts,
)
from aiaomr.score.structure.relations import RelationEdge

_DEG = 10.0


def _candidates() -> SystemCandidates:
    head = HeadCandidate(
        id="head:0", measure=1, bbox=(94.0, 195.0, 106.0, 205.0),
        score=0.9, margin=None, evidence=("notehead_ncc",), filled=True)
    stem = StemCandidate(
        id="stem:0", measure=1, bbox=(99.0, 160.0, 101.0, 205.0),
        score=None, margin=None, evidence=("stem_geometry",), x=100.0,
        thickness=2.0, direction="up", head_ids=("head:0",))
    return SystemCandidates(heads=[head], stems=[stem])


class _Reporter:
    """收集事件，供接线单测断言（真实 Reporter 会写文件，测试不碰文件）。"""

    def __init__(self) -> None:
        self.events: list[tuple[str, str, dict]] = []

    def emit(self, stage: str, name: str, level: str = "info", **data) -> None:
        self.events.append((stage, name, {"level": level, **data}))


def _ctx(input_class: int) -> SimpleNamespace:
    return SimpleNamespace(
        args=SimpleNamespace(input_class=input_class),
        reporter=_Reporter(),
        pageset=object(),
        images=[object()],
    )


def test_graph_exposes_nodes_edges_and_json_contract() -> None:
    graph = build_system_graph(_candidates(), system=1, page=0, deg=_DEG)

    assert graph.system == 1 and graph.page == 0 and graph.deg == _DEG
    assert [node.kind for node in graph.nodes] == ["head", "stem"]
    assert [node.id for node in graph.nodes] == ["head:0", "stem:0"]
    assert graph.nodes[0].key == {"measure": 1}
    assert graph.edges[0].edge_type == "head-stem"
    assert graph.edges[0].source_id == "head:0"
    assert graph.edges[0].target_id == "stem:0"
    assert graph.edges[0].status == "support"
    assert graph.edges[0].decision is None
    assert graph.dropped_nodes == 0 and graph.dropped_edges == 0

    payload = graph.to_metrics_json()
    assert set(payload) == {"system", "page", "deg", "nodes", "edges"}
    assert set(payload["nodes"][0]) == {
        "id", "kind", "bbox", "key", "score", "margin", "evidence"}
    assert set(payload["edges"][0]) == {
        "edge_type", "source_id", "target_id", "status", "decision",
        "score", "margin", "evidence"}
    assert payload["nodes"][0]["kind"] in NODE_KINDS
    assert payload["edges"][0]["edge_type"] in EDGE_TYPES

    judged = graph.judgement_edges()
    assert set(judged[0]) == {
        "edge_type", "system", "measure", "source_id", "target_id", "status",
        "decision", "score", "margin", "evidence"}
    assert judged[0]["system"] == 1 and judged[0]["measure"] == 1


def test_graph_limits_truncate_and_record_abstain() -> None:
    """超限先截节点、再截边，并记 truncated（不静默丢）。"""
    heads = [
        HeadCandidate(id=f"head:{index}", measure=1, bbox=(float(index), 0.0, 1.0, 1.0),
                      score=0.9, margin=None, evidence=(), filled=True)
        for index in range(2)
    ]
    stems = [
        StemCandidate(id=f"stem:{index}", measure=1,
                      bbox=(float(index) * 5.0, 0.0, 1.0, 1.0), score=None,
                      margin=None, evidence=(), x=float(index) * 5.0, thickness=1.0,
                      direction="up", head_ids=(f"head:{index}",))
        for index in range(2)
    ]
    candidates = SystemCandidates(heads=heads, stems=stems)

    node_capped = build_system_graph(
        candidates, system=1, page=0, deg=_DEG, max_nodes=3, max_edges=10)
    assert len(node_capped.nodes) == 3
    assert node_capped.dropped_nodes == 1  # 4 个节点 - 3
    assert "truncated_nodes:1" in node_capped.warnings
    assert len(node_capped.edges) == 1  # 只剩 head:0 - stem:0
    kept = {node.id for node in node_capped.nodes}
    assert all(edge.source_id in kept and edge.target_id in kept
               for edge in node_capped.edges)

    edge_capped = build_system_graph(
        candidates, system=1, page=0, deg=_DEG, max_nodes=10, max_edges=1)
    assert len(edge_capped.nodes) == 4
    assert len(edge_capped.edges) == 1
    assert edge_capped.dropped_edges == 1
    assert "truncated_edges:1" in edge_capped.warnings
    assert MAX_NODES_PER_SYSTEM >= 100 and MAX_EDGES_PER_SYSTEM >= 200


def test_graph_is_deterministic_under_candidate_order() -> None:
    candidates = _candidates()
    shuffled = SystemCandidates(
        heads=list(candidates.heads), stems=list(candidates.stems))
    first = build_system_graph(candidates, system=1, page=0, deg=_DEG).to_metrics_json()
    second = build_system_graph(shuffled, system=1, page=0, deg=_DEG).to_metrics_json()

    assert first == second
    assert first["nodes"] == sorted(
        first["nodes"], key=lambda node: (node["id"][: node["id"].index(":")], node["id"]))
    assert first["edges"] == sorted(
        first["edges"], key=lambda edge: (edge["source_id"], edge["target_id"]))


def test_relation_edge_and_node_validate_contract() -> None:
    RelationEdge(edge_type="head-stem", source_id="head:0", target_id="stem:0",
                 status="neutral", score=None, margin=None, evidence=())
    RelationEdge(edge_type="tie", source_id="head:0", target_id="head:1",
                 status="support", decision="abstained", score=0.5, margin=0.1, evidence=())

    with pytest.raises(ValueError, match="status"):
        RelationEdge(edge_type="head-stem", source_id="a", target_id="b",
                     status="accepted", score=0.5, margin=None, evidence=())
    with pytest.raises(ValueError, match="decision"):
        RelationEdge(edge_type="head-stem", source_id="a", target_id="b",
                     status="support", decision="maybe", score=None, margin=None,
                     evidence=())
    with pytest.raises(ValueError, match="score"):
        RelationEdge(edge_type="head-stem", source_id="a", target_id="b",
                     status="support", score=1.5, margin=None, evidence=())
    with pytest.raises(ValueError, match="bbox"):
        SymbolNode(id="head:0", kind="head", bbox=(0.0, 0.0, 1.0), score=None,
                   margin=None, evidence=())


def test_class3_wiring_builds_nothing_and_emits_nothing() -> None:
    ctx = _ctx(3)

    assert build_read_relations(ctx) is None
    assert getattr(ctx, "structure_graphs", None) is None
    assert ctx.reporter.events == []
    assert relations_for_judgements(ctx) is None


def test_class5_wiring_builds_graph_and_emits_read_relations(monkeypatch) -> None:
    graph = build_system_graph(_candidates(), system=1, page=0, deg=_DEG)
    calls: list[tuple] = []
    monkeypatch.setattr(
        "aiaomr.cli.stage_read.extract_page_graphs",
        lambda pageset, images, tab=None: calls.append((pageset, images, tab)) or [graph],
    )
    ctx = _ctx(5)

    graphs = build_read_relations(ctx)

    assert graphs == [graph]
    assert ctx.structure_graphs == [graph]
    assert len(calls) == 1
    events = [event for event in ctx.reporter.events if event[1] == "read.relations"]
    assert len(events) == 1
    stage, _name, data = events[0]
    assert stage == "read"
    assert data["version"] == 1
    assert data["systems"] == 1 and data["nodes"] == 2 and data["edges"] == 1
    assert data["byType"] == {"head-stem": 1}
    assert data["byStatus"] == {"support": 1}
    assert data["abstain"] == 0 and data["truncated"] == 0

    judged = relations_for_judgements(ctx)
    assert judged is not None and len(judged) == 1
    assert judged[0]["edge_type"] == "head-stem"
    assert judged[0]["measure"] == 1


def test_structure_payload_matches_metrics_contract() -> None:
    graph = build_system_graph(_candidates(), system=1, page=0, deg=_DEG)

    payload = structure_payload([graph], corpus="synthetic", inputs={"a": "b"})

    assert payload["version"] == 1
    assert payload["corpus"] == "synthetic"
    assert payload["inputs"] == {"a": "b"}
    assert payload["systems"][0]["system"] == 1
    assert len(payload["systems"][0]["nodes"]) == 2
    assert payload["stats"]["systems"] == 1
    assert payload["stats"]["nodes"] == 2
    assert payload["stats"]["edges"] == 1
    assert graphs_counts([graph])["byType"] == {"head-stem": 1}


def test_graph_carries_unavailable_detector_data() -> None:
    candidates = _candidates()
    candidates.unavailable = ("stem:score", "tie_arc:bbox")
    graph = build_system_graph(candidates, system=1, page=0, deg=_DEG)

    assert graph.unavailable == ("stem:score", "tie_arc:bbox")
    assert structure_payload([graph], corpus="x")["unavailable"] == [
        "stem:score", "tie_arc:bbox"]
    assert isinstance(graph, SymbolGraph)


def test_extract_page_graphs_runs_detectors_on_synthetic_page() -> None:
    """页级提取端到端（合成空白页）：裁带 → 检测器 → 空图，不崩且带不可得清单。"""
    from aiaomr.kernel.contracts import MeasureBox, Page, PageSet, System
    from aiaomr.score.structure.pages import extract_page_graphs
    from tests.fixtures.pages import one_system_page

    arr, bands = one_system_page()
    note_top, note_bottom, tab_top, tab_bottom = bands
    staff_lines = [note_top + index * (note_bottom - note_top) / 4.0 for index in range(5)]
    system = System(
        id=1, page=0, y0=staff_lines[0], y1=staff_lines[-1], staffLines=staff_lines,
        tabY0=float(tab_top), tabY1=float(tab_bottom),
        tabLines=[float(tab_top + index * 18.0) for index in range(4)],
        measures=[MeasureBox(index=1, x0=80.0, x1=400.0, width=320.0)],
        headerX0=0.0, headerX1=80.0,
    )
    page = Page(path="p.png", width=int(arr.shape[1]), height=int(arr.shape[0]),
                deg=17.0, systems=[system])
    pageset = PageSet(pages=[page], **{"class": 5}, degGlobal=17.0)

    graphs = extract_page_graphs(pageset, [arr])

    assert len(graphs) == 1
    assert (graphs[0].system, graphs[0].page, graphs[0].deg) == (1, 0, 17.0)
    assert graphs[0].to_metrics_json()["nodes"] == []
    assert graphs[0].unavailable  # 不可得数据清单随图带出
