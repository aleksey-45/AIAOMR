"""truth_scope 范围外检测的 fabrication 口径。"""
from __future__ import annotations

from pathlib import Path

from conftest import actual_measures, column, evaluate, expected_two_cells, note


def test_full_scope_out_of_scope_detections_count_as_fabrication(tmp_path: Path) -> None:
    """truth_scope=full：expected 范围外的检测格也计入 fabrication 并显式计数（C5）。"""
    expected = expected_two_cells()
    measures = actual_measures() + [
        {"index": 3, "abstain": None, "evidence": [], "warnings": [],
         "columns": [column(0.1, [note(4, 99)])]}]
    evaluation = evaluate(tmp_path, measures, expected)
    assert expected["truth_scope"]["kind"] == "full"
    # cell 3 不在 expected scope 内：计入 fabrication（避免范围外多检被静默忽略），
    # 但 note_f1 仍只按 expected 范围内格计算，不受范围外格影响。
    assert evaluation["metrics"]["fabrication"]["actual"] == 1
    assert evaluation["metrics"]["fabrication"]["status"] == "fail"
    assert evaluation["metrics"]["tab_note_f1"]["value"] == 1.0
    out_of_scope = evaluation["out_of_scope"]
    assert out_of_scope["scope_kind"] == "full"
    assert out_of_scope["cells"] == [3]
    assert out_of_scope["new_notes"] == 1
    assert out_of_scope["counted_in_fabrication"] is True
    metric = evaluation["metrics"]["out_of_scope_notes"]
    assert metric["status"] == "record" and metric["gate"] is False
    assert metric["actual"] == 1 and metric["observed"] == "fail"
    assert evaluation["actual_notes_total"] == evaluation["actual_notes"] + 1


def test_partial_scope_out_of_scope_detections_reported_not_fabrication(
        tmp_path: Path) -> None:
    """truth_scope=printed_range（old_man 类）：范围外格只计数记录，不伪造 fabrication。"""
    expected = expected_two_cells()
    expected["truth_scope"]["kind"] = "printed_range"
    measures = actual_measures() + [
        {"index": 3, "abstain": None, "evidence": [], "warnings": [],
         "columns": [column(0.1, [note(4, 99)])]}]
    evaluation = evaluate(tmp_path, measures, expected)
    # 局部 truth 未覆盖的范围外格：单独计数/记录，不进入 fabrication（否则是 truth 缺口误判）
    assert evaluation["metrics"]["fabrication"]["actual"] == 0
    assert evaluation["metrics"]["fabrication"]["status"] == "pass"
    assert evaluation["metrics"]["tab_note_f1"]["value"] == 1.0
    out_of_scope = evaluation["out_of_scope"]
    assert out_of_scope["scope_kind"] == "printed_range"
    assert out_of_scope["cells"] == [3]
    assert out_of_scope["new_notes"] == 1
    assert out_of_scope["counted_in_fabrication"] is False
    metric = evaluation["metrics"]["out_of_scope_notes"]
    assert metric["actual"] == 1 and metric["observed"] == "fail"
    assert "scope_kind=printed_range" in metric["detail"]
