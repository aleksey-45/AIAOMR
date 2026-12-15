"""V/P stitch eval harness 测试：row 关系解析、assembly 优先与 fallback。"""
from __future__ import annotations

import json
from pathlib import Path

from aiaomr_assess.harness import eval_harness


def _write_stitch_dump(dump_dir: Path, systems: int, warnings: list[dict]) -> None:
    (dump_dir / "purify").mkdir(parents=True, exist_ok=True)
    (dump_dir / "skeleton").mkdir(parents=True, exist_ok=True)
    (dump_dir / "purify" / "report.json").write_text(json.dumps({
        "layer": "purify", "input_frames": 17, "output_pages": 3,
        "pages": [], "warnings": warnings}), encoding="utf-8")
    (dump_dir / "skeleton" / "skeleton.json").write_text(json.dumps({
        "layer": "skeleton", "systems": [{"index": near} for near in range(systems)],
        "measures": []}), encoding="utf-8")


def _write_stitch_assembly(dump_dir: Path, systems: int,
                           assembly: dict) -> None:
    _write_stitch_dump(dump_dir, systems=systems, warnings=[])
    (dump_dir / "purify" / "stitch_assembly.json").write_text(
        json.dumps(assembly), encoding="utf-8")


def _assembly_payload(decisions: list[dict], output_rows: list[dict],
                      unique_rows: int) -> dict:
    return {
        "schema_version": 1, "layer": "purify_stitch_assembly",
        "domain": "video_row",
        "declared": {"staff_lines": 5, "tab_strings": 4, "source": "layout_prior"},
        "fragments": [
            {"frame": 0, "band": 0, "observation_id": "f0b0-11111111",
             "content_hash": "11111111"},
            {"frame": 1, "band": 0, "observation_id": "f1b0-22222222",
             "content_hash": "22222222"},
        ],
        "authoritative_rows": [], "decisions": decisions,
        "output_rows": output_rows,
        "metrics": {"unique_rows": unique_rows, "covered": 1, "merged": 1,
                    "unmerged": 0, "duplicate": 1},
    }


def test_parse_stitch_actual_relations() -> None:
    report = {"warnings": [
        {"code": "row_duplicate_dropped",
         "message": "row mode: frame 0 band 1 duplicate of frame 1 band 0 (content_ncc=0.98); kept"},
        {"code": "row_partial_merged",
         "message": ("row mode: merged partial row frame 6 band 3 [row 1,2) + frame 7 band 0 "
                     "[1,206); staff lines 1-5")},
        {"code": "row_partial_covered",
         "message": "row mode: partial row frame 3 band 3 covered by complete row frame 4 band 2"},
        {"code": "row_partial_unmerged",
         "message": "row mode: unmerged partial row frame 7 band 4 (reason)"},
    ]}
    actual = eval_harness.parse_stitch_actual(report)
    assert len(actual["pairs"]["duplicate"]) == 1
    assert len(actual["pairs"]["merged"]) == 1
    assert len(actual["pairs"]["covered"]) == 1
    assert actual["unmerged"] == {(7, 4)}


def test_parse_stitch_actual_prefers_code_over_message_text() -> None:
    """C5：结构化 warning.code 优先；message 里夹带的其它关系字样不再把 warning 归错类。"""
    report = {"warnings": [
        {"code": "row_partial_unmerged",
         "message": ("row mode: unmerged partial row frame 7 band 4 "
                     "(merged partial row frame 9 band 0 [a,b) + frame 10 band 0 [c,d))")},
        {"code": "row_partial_merged",
         "message": "row mode: merged partial row frame 6 band 3 [a,b) + frame 7 band 0 [c,d)"},
    ]}
    actual = eval_harness.parse_stitch_actual(report)
    assert actual["unmerged"] == {(7, 4)}
    assert len(actual["pairs"]["merged"]) == 1
    assert ((6, 3), (7, 0)) in actual["pairs"]["merged"]
    assert actual["pairs"]["duplicate"] == {}


def test_parse_stitch_actual_reads_structured_fields_without_message() -> None:
    """结构化坐标字段可用时直接读取（fragment/partner、fragment_a/b、a/b、frame/band）。"""
    report = {"warnings": [
        {"code": "row_duplicate_dropped", "message": "",
         "fragment": {"frame": 0, "band": 1}, "partner": {"frame": 1, "band": 0}},
        {"code": "row_partial_merged", "message": "no coordinates",
         "fragment_a": {"frame": 6, "band": 3}, "fragment_b": {"frame": 7, "band": 0}},
        {"code": "row_partial_covered", "message": "",
         "a": {"frame": 3, "band": 3}, "b": {"frame": 4, "band": 2}},
        {"code": "row_partial_unmerged", "message": "", "frame": 7, "band": 4},
    ]}
    actual = eval_harness.parse_stitch_actual(report)
    assert len(actual["pairs"]["duplicate"]) == 1
    assert len(actual["pairs"]["merged"]) == 1
    assert len(actual["pairs"]["covered"]) == 1
    assert actual["unmerged"] == {(7, 4)}


def test_parse_stitch_actual_legacy_text_fallback_without_known_code() -> None:
    """旧 dump（无 code）或未知 code 仍按旧文本正则解析，保持兼容。"""
    report = {"warnings": [
        {"message": "row mode: frame 0 band 1 duplicate of frame 1 band 0 (ncc); kept"},
        {"message": "row mode: unmerged partial row frame 7 band 4 (reason)"},
        {"code": "unknown_code",
         "message": "row mode: partial row frame 3 band 3 covered by complete row frame 4 band 2"},
    ]}
    actual = eval_harness.parse_stitch_actual(report)
    assert len(actual["pairs"]["duplicate"]) == 1
    assert len(actual["pairs"]["covered"]) == 1
    assert actual["unmerged"] == {(7, 4)}


def test_evaluate_stitch_metrics(tmp_path: Path) -> None:
    dump_dir = tmp_path / "dump"
    _write_stitch_dump(dump_dir, systems=3, warnings=[
        {"code": "row_duplicate_dropped",
         "message": "row mode: frame 0 band 1 duplicate of frame 1 band 0 (ncc); kept"},
        {"code": "row_partial_merged",
         "message": "row mode: merged partial row frame 6 band 3 [a,b) + frame 7 band 0 [c,d)"},
        {"code": "row_partial_merged",
         "message": "row mode: merged partial row frame 1 band 2 [a,b) + frame 2 band 0 [c,d)"},
    ])
    truth = {
        "schema_version": 1, "layer": "purify_stitch", "unit": "unit_a",
        "class": "V", "domain": "V_row", "expected_unique_rows": 3,
        "relation_pairs": [
            {"relation": "duplicate", "a": {"frame": 0, "band": 1},
             "b": {"frame": 1, "band": 0}, "evidence": "dup"},
            {"relation": "merged", "a": {"frame": 6, "band": 3},
             "b": {"frame": 7, "band": 0}, "evidence": "merge"},
        ],
        "unmerged": [],
        "notes": "synthetic",
    }
    result = eval_harness.evaluate_stitch(dump_dir, truth)
    assert result["row_tp"] == 2
    assert result["row_fp"] == 1  # 多出的 merged pair
    assert result["row_fn"] == 0
    assert result["merge_precision"] == 0.5
    assert result["merge_expected"] == 1 and result["merge_detected"] == 2
    assert result["unmerged_correct"] is True
    assert result["unique_rows_match"] is True
    assert result["row_recall"] == 1.0


def test_evaluate_stitch_prefers_assembly_and_counts_leakage(tmp_path: Path) -> None:
    dump_dir = tmp_path / "dump"
    assembly = _assembly_payload(
        decisions=[
            {"decision": "merged",
             "fragment_a": {"frame": 6, "band": 3},
             "fragment_b": {"frame": 7, "band": 0}},
            {"decision": "covered",
             "fragment": {"frame": 3, "band": 3},
             "partner": {"frame": 4, "band": 2}},
            {"decision": "duplicate",
             "fragment": {"frame": 0, "band": 1},
             "partner": {"frame": 1, "band": 0}},
        ],
        output_rows=[
            {"index": 0, "sources": [{"frame": 0, "band": 0}]},
            {"index": 1, "sources": [{"frame": 0, "band": 0}]},  # 复用 → leakage
        ],
        unique_rows=3,
    )
    _write_stitch_assembly(dump_dir, systems=3, assembly=assembly)
    truth = {
        "schema_version": 1, "layer": "purify_stitch", "unit": "unit_a",
        "class": "V", "domain": "V_row", "expected_unique_rows": 3,
        "relation_pairs": [
            {"relation": "duplicate", "a": {"frame": 0, "band": 1},
             "b": {"frame": 1, "band": 0}, "evidence": "dup"},
            {"relation": "merged", "a": {"frame": 6, "band": 3},
             "b": {"frame": 7, "band": 0}, "evidence": "merge"},
            {"relation": "covered", "a": {"frame": 3, "band": 3},
             "b": {"frame": 4, "band": 2}, "evidence": "covered"},
        ],
        "unmerged": [], "notes": "synthetic",
    }
    result = eval_harness.evaluate_stitch(dump_dir, truth)
    assert result["assembly_present"] is True
    assert result["assembly_schema_version"] == 1
    assert result["row_tp"] == 3 and result["row_fp"] == 0 and result["row_fn"] == 0
    assert result["row_precision"] == 1.0 and result["row_recall"] == 1.0
    assert result["merge_precision"] == 1.0
    assert result["unique_rows_match"] is True
    leakage = result["duplicate_leakage"]
    assert leakage["reused_observations"] == [(0, 0)]
    assert leakage["leakage"] >= 1
    assert result["observation_ids_sample"] == ["f0b0-11111111", "f1b0-22222222"]


def test_evaluate_stitch_falls_back_when_assembly_schema_bad(tmp_path: Path) -> None:
    dump_dir = tmp_path / "dump"
    _write_stitch_dump(dump_dir, systems=2, warnings=[
        {"code": "row_partial_merged",
         "message": "row mode: merged partial row frame 6 band 3 [a,b) + frame 7 band 0 [c,d)"},
    ])
    (dump_dir / "purify" / "stitch_assembly.json").write_text(
        json.dumps({"schema_version": 99}), encoding="utf-8")
    truth = {
        "schema_version": 1, "layer": "purify_stitch", "unit": "unit_a",
        "class": "V", "domain": "V_row", "expected_unique_rows": 2,
        "relation_pairs": [
            {"relation": "merged", "a": {"frame": 6, "band": 3},
             "b": {"frame": 7, "band": 0}, "evidence": "merge"},
        ],
        "unmerged": [], "notes": "synthetic",
    }
    result = eval_harness.evaluate_stitch(dump_dir, truth)
    assert result["assembly_present"] is False
    assert result["row_tp"] == 1
