"""`tools/relation_metrics.py` 的读写契约（artifact schema/原子写/UTF-8/严格 JSON）。"""

from __future__ import annotations

import hashlib
import importlib.util
import json
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]


def _load(name: str):
    spec = importlib.util.spec_from_file_location(
        f"tools_{name}_under_test", ROOT / "tools" / f"{name}.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


relation_metrics = _load("relation_metrics")


def _write_json(path: Path, payload) -> Path:
    path.write_text(json.dumps(payload, ensure_ascii=False), encoding="utf-8")
    return path


def _node(node_id: str, kind: str, *, bbox=None, key=None, score=None) -> dict:
    return {"id": node_id, "kind": kind, "bbox": bbox, "key": key, "score": score}


def _edge(edge_type: str, source_id: str, target_id: str, *, status="support",
          score=0.9) -> dict:
    return {"edge_type": edge_type, "source_id": source_id, "target_id": target_id,
            "status": status, "score": score, "margin": None, "evidence": {}}


def _detect_graph() -> dict:
    return {
        "version": 1,
        "corpus": "handcalc",
        "codeState": {"consensus": True},
        "nodes": [
            _node("d_h1", "head", bbox=[0, 0, 10, 10], score=0.9),
            _node("d_s1", "stem", bbox=[4, 10, 6, 30], score=0.9),
            _node("d_x", "head", bbox=[60, 0, 70, 10], score=0.9),
        ],
        "edges": [
            _edge("head-stem", "d_h1", "d_s1", score=0.9),
            _edge("head-stem", "d_x", "d_s1", score=0.8),
        ],
    }


def _gt_graph() -> dict:
    return {
        "version": 1,
        "corpus": "handcalc",
        "source": {"kind": "manual", "path": "memory", "sha256": "0" * 64},
        "nodes": [
            _node("g_h1", "head", bbox=[0, 0, 10, 10]),
            _node("g_s1", "stem", bbox=[4, 10, 6, 30]),
        ],
        "edges": [_edge("head-stem", "g_h1", "g_s1", score=None)],
        "scope": {"edgeTypes": ["head-stem"], "complete": True},
        "annotation": {"annotators": ["a"], "adjudication": "none", "iaa": None},
    }


def test_gt_mode_writes_artifact(tmp_path: Path, capfd) -> None:
    detect = _write_json(tmp_path / "detect.json", _detect_graph())
    gt = _write_json(tmp_path / "gt.json", _gt_graph())
    out = tmp_path / "relations-handcalc.json"

    code = relation_metrics.main([
        "--detect", str(detect), "--gt", str(gt), "--out", str(out), "--corpus", "打上花火",
    ])

    assert code == 0
    stdout = capfd.readouterr().out
    assert len(stdout.strip().splitlines()) == 1
    summary = json.loads(stdout.strip())
    assert summary["mode"] == "bbox"
    assert summary["out"] == str(out)
    assert summary["thresholdPoints"] >= 3

    raw = out.read_text(encoding="utf-8")
    assert "打上花火" in raw
    assert "\\u6253" not in raw
    artifact = json.loads(raw)
    for field in ("version", "corpus", "generator", "mode", "gt", "source", "gtComplete",
                  "gtScope", "matching", "nodes", "edges", "matched", "tp", "fp", "fn",
                  "denominators", "thresholds", "coverage", "acceptPrecision", "ece",
                  "calibration", "internal", "samples"):
        assert field in artifact
    assert artifact["corpus"] == "打上花火"
    assert artifact["gt"]["sha256"] == hashlib.sha256(gt.read_bytes()).hexdigest()
    assert len(artifact["source"]["inputSha256"]) == 64
    assert artifact["source"]["codeState"] == {"consensus": True}
    assert artifact["gtComplete"] is True
    assert artifact["matching"]["mode"] == "bbox"
    assert artifact["matching"]["nodes"] == {"matched": 2, "tp": 2, "fp": 1, "fn": 0}
    assert (artifact["tp"], artifact["fp"], artifact["fn"]) == (1, 1, 0)
    assert len(artifact["thresholds"]) >= 3
    head_stem = artifact["edges"]["byType"]["head-stem"]
    for field in ("matched", "tp", "fp", "fn", "precision", "recall", "f1",
                  "denominators", "thresholds"):
        assert field in head_stem
    assert head_stem["precision"] == 0.5
    assert head_stem["recall"] == 1.0
    assert not list(tmp_path.glob("*.tmp"))


def test_internal_mode_needs_no_gt(tmp_path: Path, capfd) -> None:
    detect = _write_json(tmp_path / "detect.json", {
        "version": 1,
        "corpus": "internal",
        "nodes": [_node("h1", "head"), _node("h2", "head"), _node("s1", "stem")],
        "edges": [_edge("head-stem", "h1", "s1")],
    })
    out = tmp_path / "relations-internal.json"

    code = relation_metrics.main(["--detect", str(detect), "--out", str(out), "--internal"])

    assert code == 0
    summary = json.loads(capfd.readouterr().out.strip())
    assert summary["mode"] == "internal"
    artifact = json.loads(out.read_text(encoding="utf-8"))
    assert artifact["mode"] == "internal"
    assert artifact["gt"] is None
    assert artifact["internal"]["headStem"]["unattachedRate"] == 0.5
    assert artifact["internal"]["headStem"]["headlessRate"] == 0.0
    assert "edges" not in artifact
    assert not list(tmp_path.glob("*.tmp"))


def test_key_mode_is_selected_automatically(tmp_path: Path) -> None:
    def key(measure, beat, string, fret):
        return {"measure": measure, "beat": beat, "string": string, "fret": fret}

    detect = _write_json(tmp_path / "detect.json", {
        "version": 1,
        "nodes": [
            _node("d_tab", "tab_block", key=key(1, 1, 2, 3)),
            _node("d_h", "head", key=key(1, 1, 2, 3)),
            _node("d_chord", "chord", key={"measure": 1, "beat": 1}),
        ],
        "edges": [
            _edge("tab-note", "d_tab", "d_h", score=0.8),
            _edge("chord-member", "d_h", "d_chord", score=0.8),
        ],
    })
    gt = _write_json(tmp_path / "gt.json", {
        "version": 1,
        "corpus": "keys",
        "nodes": [
            _node("g_tab", "tab_block", key=key(1, 1, 2, 3)),
            _node("g_h", "head", key=key(1, 1, 2, 3)),
            _node("g_chord", "chord", key={"measure": 1, "beat": 1}),
        ],
        "edges": [
            _edge("tab-note", "g_tab", "g_h", score=None),
            _edge("chord-member", "g_h", "g_chord", score=None),
        ],
    })
    out = tmp_path / "relations-keys.json"

    assert relation_metrics.main([
        "--detect", str(detect), "--gt", str(gt), "--out", str(out)]) == 0
    artifact = json.loads(out.read_text(encoding="utf-8"))
    assert artifact["mode"] == "key"
    assert artifact["matching"]["mode"] == "key"
    assert artifact["edges"]["byType"]["tab-note"]["tp"] == 1
    assert artifact["edges"]["byType"]["chord-member"]["tp"] == 1


def test_systems_page_payload_is_flattened(tmp_path: Path) -> None:
    """structure dump 的页级 systems 包装也能读；空 key 节点走 bbox 模式。"""
    def page_nodes(x0):
        return [
            _node("h1", "head", bbox=[x0, 0, x0 + 10, 10], key={}, score=0.9),
            _node("s1", "stem", bbox=[x0 + 4, 10, x0 + 6, 30], key={}, score=0.9),
        ]

    detect = _write_json(tmp_path / "structure.json", {
        "version": 1, "corpus": "page",
        "systems": [
            {"system": 1, "nodes": page_nodes(0),
             "edges": [_edge("head-stem", "h1", "s1", score=0.9)]},
            {"system": 2, "nodes": page_nodes(20),
             "edges": [_edge("head-stem", "h1", "s1", score=0.9)]},
        ],
    })
    gt = _write_json(tmp_path / "gt.json", {
        "version": 1, "corpus": "page",
        "nodes": [_node("g_h1", "head", bbox=[0, 0, 10, 10]),
                  _node("g_s1", "stem", bbox=[4, 10, 6, 30]),
                  _node("g_h2", "head", bbox=[20, 0, 30, 10]),
                  _node("g_s2", "stem", bbox=[24, 10, 26, 30])],
        "edges": [_edge("head-stem", "g_h1", "g_s1", score=None),
                  _edge("head-stem", "g_h2", "g_s2", score=None)],
    })
    out = tmp_path / "relations-page.json"

    assert relation_metrics.main([
        "--detect", str(detect), "--gt", str(gt), "--out", str(out)]) == 0
    artifact = json.loads(out.read_text(encoding="utf-8"))
    assert artifact["matching"]["mode"] == "bbox"
    assert artifact["matching"]["nodes"]["matched"] == 4
    assert artifact["edges"]["byType"]["head-stem"]["tp"] == 2


def test_strict_json_rejects_malformed_input(tmp_path: Path, capfd) -> None:
    detect = tmp_path / "detect.json"
    detect.write_text("{nodes: []}", encoding="utf-8")
    out = tmp_path / "relations-bad.json"

    code = relation_metrics.main(["--detect", str(detect), "--out", str(out),
                                  "--internal"])

    assert code == 2
    assert not out.exists()
    assert "JSON" in capfd.readouterr().err


def test_usage_errors_return_two(tmp_path: Path, capfd) -> None:
    detect = _write_json(tmp_path / "detect.json", _detect_graph())
    gt = _write_json(tmp_path / "gt.json", _gt_graph())
    out = tmp_path / "relations.json"

    assert relation_metrics.main(["--detect", str(detect), "--out", str(out)]) == 2
    assert relation_metrics.main([
        "--detect", str(detect), "--gt", str(gt), "--out", str(out), "--internal"]) == 2
    assert relation_metrics.main(["--gt", str(gt), "--out", str(out)]) == 2
    assert not out.exists()
    assert capfd.readouterr().err


def test_invalid_detect_contract_is_reported(tmp_path: Path, capfd) -> None:
    detect = _write_json(tmp_path / "detect.json", {
        "version": 1,
        "nodes": [{"id": "d1", "kind": "note_head", "bbox": [0, 0, 1, 1]}],
        "edges": [],
    })
    out = tmp_path / "relations.json"

    code = relation_metrics.main(["--detect", str(detect), "--out", str(out),
                                  "--internal"])

    assert code == 2
    assert not out.exists()
    assert "kind" in capfd.readouterr().err
