"""`tools/relation_gt.py` 的测试：从 truth dump 机械派生 key 模式关系 GT。"""

from __future__ import annotations

import importlib.util
import json
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]


def _load():
    """tools/ 不是包，按路径加载被测算脚本。"""
    spec = importlib.util.spec_from_file_location(
        "tools_relation_gt_under_test", ROOT / "tools" / "relation_gt.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


relation_gt = _load()


def _note(string: int, fret: int, tie: bool = False, tie_from: bool = False) -> dict:
    return {
        "string": string, "fret": fret, "pitch": 40,
        "tie": tie, "tieFromPrevious": tie_from, "staccato": False,
    }


def _beat(notes: list[dict], *, ticks: int = 960, rest: bool = False,
          dots: int = 0, duration: int = 4) -> dict:
    return {"ticks": ticks, "duration": duration, "dots": dots, "rest": rest, "notes": notes}


def _measure(index: int, beats: list[dict]) -> dict:
    return {
        "index": index,
        "timeSignature": {"numerator": 4, "denominator": 4},
        "beats": beats,
    }


def _dump(measures: list[dict]) -> dict:
    return {
        "available": True, "title": "synthetic", "tempo": 96,
        "tuning": [28, 33, 38, 43], "measures": measures,
    }


def _prepare(tmp_path: Path, measures: list[dict]) -> tuple[Path, Path]:
    dump_path = tmp_path / "dump.json"
    dump_path.write_text(json.dumps(_dump(measures), ensure_ascii=False), encoding="utf-8")
    source_path = tmp_path / "truth.gp5"
    source_path.write_bytes(b"\x18FICHIER GUITAR PRO v5.10" + bytes(8))
    return dump_path, source_path


def _run(tmp_path: Path, dump_path: Path, source_path: Path, *extra: str,
         out_name: str = "gt.json"):
    out_path = tmp_path / out_name
    code = relation_gt.main([
        "--dump", str(dump_path), "--out", str(out_path), "--corpus", "synthetic",
        "--source", str(source_path), *extra,
    ])
    data = json.loads(out_path.read_text(encoding="utf-8")) if out_path.exists() else None
    return code, data


def test_tab_note_edges_use_key_mode_nodes(tmp_path: Path) -> None:
    """每个真值音符派生 tab_block→head 的 tab-note 边；key 模式不写 bbox/score。"""
    dump_path, source_path = _prepare(tmp_path, [
        _measure(5, [_beat([_note(2, 5)]), _beat([], rest=True)]),
        _measure(6, [_beat([_note(1, 7)]), _beat([], rest=True)]),
    ])

    code, data = _run(tmp_path, dump_path, source_path)

    assert code == 0
    assert data is not None
    assert data["version"] == 1
    assert data["corpus"] == "synthetic"
    assert data["mode"] == "key"
    assert data["scope"] == {"measures": [5, 6], "edgeTypes": ["tab-note"], "complete": True}
    assert data["source"]["kind"] == "truth_gp5"
    assert data["source"]["sha256"] == relation_gt._sha256(source_path)
    assert data["source"]["dumpSha256"] == relation_gt._sha256(dump_path)
    keys = [node["key"] for node in data["nodes"] if node["kind"] == "head"]
    assert keys == [
        {"measure": 5, "beat": 1, "string": 2, "fret": 5},
        {"measure": 6, "beat": 1, "string": 1, "fret": 7},
    ]
    for node in data["nodes"]:
        assert "bbox" not in node and "score" not in node
    heads = [node["id"] for node in data["nodes"] if node["kind"] == "head"]
    blocks = [node["id"] for node in data["nodes"] if node["kind"] == "tab_block"]
    tab_edges = [edge for edge in data["edges"] if edge["edge_type"] == "tab-note"]
    assert len(tab_edges) == 2
    assert [(edge["source_id"], edge["target_id"]) for edge in tab_edges] == list(zip(blocks, heads))
    assert all(edge["status"] == "support" for edge in tab_edges)
    assert data["counts"]["edges"] == {"tab-note": 2, "chord-member": 0, "tie": 0}
    assert data["counts"]["nodes"] == {"head": 2, "tab_block": 2, "chord": 0}
    assert data["samples"]["notes"] == 2 and data["samples"]["rests"] == 2
    assert data["samples"]["chordOnsets"] == 0
    assert any(item["edge_type"] == "chord-member" for item in data["degraded"])
    assert data["annotation"]["annotators"] == []


def test_chord_member_edges_for_multi_note_onset(tmp_path: Path) -> None:
    """同 onset 多音派生虚拟 chord 节点，每个成员一条 head→chord 边；单音 onset 不建 chord。"""
    dump_path, source_path = _prepare(tmp_path, [
        _measure(1, [_beat([_note(2, 5), _note(1, 3)]), _beat([_note(3, 7)])]),
    ])

    code, data = _run(tmp_path, dump_path, source_path)

    assert code == 0
    assert data is not None
    assert data["scope"]["edgeTypes"] == ["tab-note", "chord-member"]
    assert data["scope"]["complete"] is True
    chord_head_keys = [node["key"] for node in data["nodes"]
                       if node["kind"] == "head" and node["key"]["beat"] == 1]
    assert chord_head_keys == [
        {"measure": 1, "beat": 1, "string": 1, "fret": 3},
        {"measure": 1, "beat": 1, "string": 2, "fret": 5},
    ]
    chords = [node for node in data["nodes"] if node["kind"] == "chord"]
    assert len(chords) == 1
    assert chords[0]["key"] == {"measure": 1, "beat": 1, "string": None, "fret": None}
    member_edges = [edge for edge in data["edges"] if edge["edge_type"] == "chord-member"]
    assert len(member_edges) == 2
    assert all(edge["target_id"] == chords[0]["id"] for edge in member_edges)
    chord_heads = {node["id"] for node in data["nodes"]
                   if node["kind"] == "head" and node["key"]["beat"] == 1}
    assert {edge["source_id"] for edge in member_edges} == chord_heads
    assert data["samples"]["chordOnsets"] == 1
    assert data["degraded"] == []


def test_tie_chain_pairs_origin_to_destination(tmp_path: Path) -> None:
    """tie(isTieOrigin) 与下一条同弦 tieFromPrevious 配成一条 tie 边，允许跨小节。"""
    dump_path, source_path = _prepare(tmp_path, [
        _measure(1, [_beat([_note(2, 5, tie=True)]), _beat([_note(2, 5)], rest=True)]),
        _measure(2, [_beat([_note(2, 5, tie_from=True)]), _beat([], rest=True)]),
    ])

    code, data = _run(tmp_path, dump_path, source_path)

    assert code == 0
    assert data is not None
    assert data["scope"]["edgeTypes"] == ["tab-note", "tie"]
    ties = [edge for edge in data["edges"] if edge["edge_type"] == "tie"]
    assert len(ties) == 1
    assert ties[0]["status"] == "support"
    heads = {node["key"]["measure"]: node["id"] for node in data["nodes"]
             if node["kind"] == "head"}
    assert ties[0]["source_id"] == heads[1]
    assert ties[0]["target_id"] == heads[2]
    assert data["unresolved"] == []
    assert data["samples"]["tiePairs"] == 1


def test_unpaired_tie_is_recorded_not_fabricated(tmp_path: Path) -> None:
    """只有起点没有终点时不造边，原因写进 unresolved。"""
    dump_path, source_path = _prepare(tmp_path, [
        _measure(1, [_beat([_note(2, 5, tie=True)]), _beat([_note(2, 7)])]),
    ])

    code, data = _run(tmp_path, dump_path, source_path)

    assert code == 0
    assert [edge for edge in data["edges"] if edge["edge_type"] == "tie"] == []
    assert data["samples"]["tiePairs"] == 0
    assert len(data["unresolved"]) == 1
    assert data["unresolved"][0]["reason"] == "tie_origin_without_destination"


def test_measure_range_filter_limits_scope(tmp_path: Path) -> None:
    """--measures 只保留范围内的 key，scope 记录实际范围。"""
    dump_path, source_path = _prepare(tmp_path, [
        _measure(1, [_beat([_note(1, 1)]), _beat([], rest=True)]),
        _measure(2, [_beat([_note(1, 2)]), _beat([], rest=True)]),
        _measure(3, [_beat([_note(1, 3)]), _beat([], rest=True)]),
    ])

    code, data = _run(tmp_path, dump_path, source_path, "--measures", "2-2")

    assert code == 0
    assert data["scope"] == {"measures": [2, 2], "edgeTypes": ["tab-note"], "complete": True}
    assert [(node["key"]["measure"], node["key"]["fret"])
            for node in data["nodes"] if node["kind"] == "head"] == [(2, 2)]
    assert data["samples"]["measures"] == 1


def test_empty_truth_produces_empty_gt_without_fabrication(tmp_path: Path) -> None:
    """空真值不硬造：0 节点 0 边，chord-member 记为 degraded。"""
    dump_path, source_path = _prepare(tmp_path, [])

    code, data = _run(tmp_path, dump_path, source_path)

    assert code == 0
    assert data is not None
    assert data["scope"] == {"measures": [], "edgeTypes": [], "complete": True}
    assert data["nodes"] == [] and data["edges"] == []
    assert data["counts"] == {
        "nodes": {"head": 0, "tab_block": 0, "chord": 0},
        "edges": {"tab-note": 0, "chord-member": 0, "tie": 0},
    }
    assert data["samples"]["measures"] == 0
    assert any(item["edge_type"] == "chord-member" for item in data["degraded"])


def test_output_is_deterministic(tmp_path: Path) -> None:
    """同一 dump 两次派生字节一致（排序与 id 稳定）。"""
    dump_path, source_path = _prepare(tmp_path, [
        _measure(2, [_beat([_note(2, 3), _note(1, 7)]), _beat([], rest=True)]),
        _measure(4, [_beat([_note(2, 3, tie_from=False)]),
                     _beat([_note(2, 3, tie=True)])]),
    ])

    _run(tmp_path, dump_path, source_path, out_name="a.json")
    _run(tmp_path, dump_path, source_path, out_name="b.json")

    assert (tmp_path / "a.json").read_bytes() == (tmp_path / "b.json").read_bytes()


def test_unavailable_dump_is_clear_error(tmp_path: Path) -> None:
    """alphaTab 不可用/解析失败时明确报错，不写半成品。"""
    dump_path = tmp_path / "dump.json"
    dump_path.write_text(json.dumps({"available": False, "error": "alphaTab not found"}),
                         encoding="utf-8")
    source_path = tmp_path / "truth.gp5"
    source_path.write_bytes(b"x")

    code = relation_gt.main([
        "--dump", str(dump_path), "--out", str(tmp_path / "gt.json"),
        "--corpus", "synthetic", "--source", str(source_path),
    ])

    assert code == 2
    assert not (tmp_path / "gt.json").exists()


def test_missing_source_file_is_clear_error(tmp_path: Path) -> None:
    """source 文件不存在时不伪造 sha256。"""
    dump_path, _ = _prepare(tmp_path, [_measure(1, [_beat([_note(1, 1)])])])

    code = relation_gt.main([
        "--dump", str(dump_path), "--out", str(tmp_path / "gt.json"),
        "--corpus", "synthetic", "--source", str(tmp_path / "missing.gp5"),
    ])

    assert code == 2
    assert not (tmp_path / "gt.json").exists()


def test_bad_measure_range_is_usage_error(tmp_path: Path, capfd) -> None:
    """--measures 写错按用法错误退出（2），不静默忽略。"""
    dump_path, source_path = _prepare(tmp_path, [_measure(1, [_beat([_note(1, 1)])])])

    code = relation_gt.main([
        "--dump", str(dump_path), "--out", str(tmp_path / "gt.json"),
        "--corpus", "synthetic", "--source", str(source_path), "--measures", "1-",
    ])

    assert code == 2
    assert "measures" in capfd.readouterr().err
