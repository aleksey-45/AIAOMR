"""`tools/review/rhythm_review.py` 的纯函数测试（不依赖 out/ 产物、不调模型）。"""

from __future__ import annotations

import importlib.util
import sys
from pathlib import Path

import pytest

SCRIPT = Path(__file__).resolve().parents[2] / "tools" / "review" / "rhythm_review.py"


def _tool():
    spec = importlib.util.spec_from_file_location("rhythm_review_tool", SCRIPT)
    module = importlib.util.module_from_spec(spec)
    sys.modules[spec.name] = module   # dataclass 注解解析需要模块已注册
    spec.loader.exec_module(module)
    return module


def test_format_reference_keeps_rest_and_dots() -> None:
    tool = _tool()
    assert tool.format_reference([("eighth", 1, False), ("quarter", 0, True)]) == "eighth. quarterr"


def test_candidate_bars_skips_multi_rest_and_ignores_geometry_ok() -> None:
    tool = _tool()
    rows = [
        {"bar": 1, "multiRest": True, "modelSeq": [], "geomSeq": [],
         "geomStatus": "unknown", "geomSumMatches": False},
        {"bar": 6, "multiRest": False, "modelSeq": [("eighth", 0, False)],
         "geomSeq": [("eighth", 1, False)], "geomStatus": "ok", "geomSumMatches": True},
        {"bar": 9, "multiRest": False, "modelSeq": [("quarter", 0, False)],
         "geomSeq": [("quarter", 0, False)], "geomStatus": "ok", "geomSumMatches": True},
    ]
    assert tool.candidate_bars(rows) == [6]


def test_candidate_bars_wants_bad_geometry_even_when_sequences_match() -> None:
    tool = _tool()
    rows = [
        {"bar": 3, "multiRest": False, "modelSeq": [("half", 0, True)],
         "geomSeq": [("half", 0, True)], "geomStatus": "ok", "geomSumMatches": True},
        {"bar": 4, "multiRest": False, "modelSeq": [("half", 0, True)],
         "geomSeq": [("half", 0, True)], "geomStatus": "partial", "geomSumMatches": None},
    ]
    assert tool.candidate_bars(rows) == [4]


def test_score_arm_counts_corrections_and_breakage() -> None:
    tool = _tool()
    truth = {
        6: [("eighth", 1, False), ("16th", 0, False)],   # 参考 1 拍、真值 2 拍 → 可改对
        7: [("eighth", 0, False), ("eighth", 0, False)],  # 参考 == 真值 → 改错算 broken
    }
    reference = {
        6: [("eighth", 0, False)],
        7: [("eighth", 0, False), ("eighth", 0, False)],
    }
    records = [
        {"bar": 6, "arm": "with-reference",
         "review": [("eighth", 1, False), ("16th", 0, False)],
         "reference": reference[6], "unreadable": False},
        {"bar": 7, "arm": "without-reference",
         "review": [("quarter", 0, True)],
         "reference": reference[7], "unreadable": False},
    ]
    with_ref = tool.score_arm(
        [record for record in records if record["arm"] == "with-reference"], truth, reference
    )
    assert with_ref["exact"] == 1 and with_ref["corrected"] == 1
    assert with_ref["echoes"] == 0
    assert with_ref["exactRate"] == 1.0
    without_ref = tool.score_arm(
        [record for record in records if record["arm"] == "without-reference"], truth, reference
    )
    assert without_ref["exact"] == 0
    assert without_ref["broken"] == 1
    assert without_ref["exactRate"] == 0.0


def test_budget_guard_stops_before_any_call() -> None:
    tool = _tool()
    with pytest.raises(SystemExit):
        tool._budget_guard(calls=33, max_calls=32, budget_yuan=0.08)


def test_reference_keeps_tied_continuation_beat() -> None:
    """m13 第 1 拍是 m12 的连音后半：它仍是一个书写时值的音符头，参考里不能少一拍。"""
    tool = _tool()
    reference = tool.format_reference([("quarter", 0, False)] * 4)
    assert reference == "quarter quarter quarter quarter"
    assert len(reference.split()) == 4    # 连音后半没有被丢掉
