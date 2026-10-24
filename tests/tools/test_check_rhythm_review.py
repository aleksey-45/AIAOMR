"""`tools/review/rhythm_review.py` 的纯函数测试（不依赖 out/ 产物、不调模型）。"""

from __future__ import annotations

import importlib.util
import json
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


# ---- Task 4：调用路径 / 缓存 / 报告 -----------------------------------------


class FakeProvider:
    """返回固定节奏复审 JSON；同时记录请求，供断言裁片/提示词。"""

    def __init__(self, bar: int, beats: list[tuple[str, int, bool]] | None = None) -> None:
        self.bar = bar
        self.beats = beats or [("eighth", 1, False), ("16th", 0, False),
                               ("eighth", 0, False), ("eighth", 0, False)]
        self.requests = []
        self.caps = type("Caps", (), {"max_concurrency": 1})()

    def read(self, request):
        from aiaomr.providers.base import VisionResponse

        self.requests.append(request)
        content = json.dumps({"measures": [{"index": self.bar, "beats": [
            {"duration": duration, "dots": dots, "rest": rest}
            for duration, dots, rest in self.beats
        ]}]})
        return VisionResponse(content=content, usage={"prompt_tokens": 100}, duration_ms=1)


def _candidate(tool, bar: int = 6, image=None):
    import numpy as np

    if image is None:
        image = np.full((60, 40), 255, dtype=np.float32)
        image[5, :] = 0
        image[25, :] = 0        # 末线
        image[40:55, 2:38] = 0  # TAB 墨迹
    reference = (("eighth", 1, False), ("16th", 0, False),
                 ("eighth", 0, False), ("eighth", 0, False))
    truth = reference
    return tool.Candidate(
        bar=bar,
        call_id=f"rhythm-review-{bar}",
        reference=reference,
        model_seq=(("eighth", 0, False),),
        truth_seq=truth,
        image=image,
        staff_lines=(5.0, 10.0, 15.0, 20.0, 25.0),
        crop_box=(0.0, 0.0, 40.0, 60.0),
        deg=5.0,
        has_clef=True,
        time_signature="4/4",
        tab_top=45.0,
    )


def test_run_arm_masks_tab_and_caches(tmp_path: Path) -> None:
    import numpy as np
    from PIL import Image

    tool = _tool()
    candidate = _candidate(tool)
    provider = FakeProvider(bar=6)
    result = tool.run_arm([candidate], provider, tmp_path, "with-reference")
    assert result["calls"] == 1
    assert result["records"][0]["review"] == candidate.truth_seq
    # 提示词带参考节奏
    assert tool.format_reference(candidate.reference) in provider.requests[0].prompt_suffix
    # 裁片已落盘且 TAB 带（TAB 顶线 45 上方 0.5 格 = 42 行起）全白
    crop_path = tmp_path / "crops" / "with-reference" / "6.png"
    assert crop_path.exists()
    masked = np.asarray(Image.open(crop_path).convert("L"))
    assert masked[42:60, :].min() == 255
    # 结果缓存
    assert (tmp_path / "raw" / "with-reference" / "6.json").exists()


def test_run_arm_without_reference_says_so(tmp_path: Path) -> None:
    tool = _tool()
    provider = FakeProvider(bar=6)
    tool.run_arm([_candidate(tool)], provider, tmp_path, "without-reference")
    assert "不提供参考节奏" in provider.requests[0].prompt_suffix
    assert "机器参考节奏" not in provider.requests[0].prompt_suffix


def test_run_arm_reuses_cache_without_second_call(tmp_path: Path) -> None:
    tool = _tool()
    first = FakeProvider(bar=6)
    tool.run_arm([_candidate(tool)], first, tmp_path, "with-reference")
    second = FakeProvider(bar=6)
    result = tool.run_arm([_candidate(tool)], second, tmp_path, "with-reference")
    assert result["calls"] == 0
    assert result["cached"] == 1
    assert second.requests == []


def test_build_report_scores_both_arms(tmp_path: Path) -> None:
    tool = _tool()
    reference = {6: (("eighth", 0, False),)}
    truth = {6: (("eighth", 1, False), ("16th", 0, False))}
    records = {
        "with-reference": [{"bar": 6, "review": truth[6], "reference": reference[6],
                            "unreadable": False}],
        "without-reference": [{"bar": 6, "review": reference[6], "reference": reference[6],
                               "unreadable": False}],
    }
    report = tool.build_report(records, reference, truth)
    assert report["arms"]["with-reference"]["exact"] == 1
    assert report["arms"]["with-reference"]["corrected"] == 1
    assert report["arms"]["without-reference"]["echoes"] == 1
    assert report["arms"]["without-reference"]["exact"] == 0
