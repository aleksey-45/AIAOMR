"""`measure/rhythm_review.py`：节奏复审 prompt/schema/请求（AD-06..AD-08）。

只测 L2 的形状与请求：裁片抹白在 Task 2，候选/评分在 tools（Task 3-4）。
"""

from __future__ import annotations

import json
from pathlib import Path

import pytest
from PIL import Image

from aiaomr.kernel.config import load_config
from aiaomr.kernel.contracts import Crop, MeasureBox, MeasureTask
from aiaomr.kernel.errors import ErrorCode
from aiaomr.measure.rhythm_review import (
    build_review_suffix,
    load_review_prompt,
    review_systems,
    validate_review,
)
from aiaomr.measure.schema import SchemaError
from aiaomr.providers.base import VisionResponse


class FakeProvider:
    def __init__(self, contents: list[dict], max_concurrency: int = 4) -> None:
        self.contents = list(contents)
        self.requests = []
        self.calls = []          # 兼容旧写法：FakeProvider.calls
        self.caps = type("Caps", (), {"max_concurrency": max_concurrency})()

    def read(self, request):
        self.requests.append(request)
        self.calls.append(request)
        index = min(len(self.calls) - 1, len(self.contents) - 1)
        return VisionResponse(
            content=json.dumps(self.contents[index], ensure_ascii=False),
            usage={"prompt_tokens": 100, "completion_tokens": 10},
            duration_ms=5,
        )


def _cfg():
    return load_config("deepseek_flash")


def _task(tmp_path: Path, index: int = 6, has_clef: bool = True) -> MeasureTask:
    Image.new("RGB", (80, 40), "white").save(tmp_path / "crop.png")
    box = MeasureBox(index=index, printed=None, x0=10.0 * index, x1=10.0 * (index + 1), width=10.0)
    return MeasureTask(
        system=1,
        measures=[box],
        crop=Crop(
            path=str(tmp_path / "crop.png"),
            box=[0.0, 0.0, 80.0, 40.0],
            kind="reread",
            px=3200,
            deg=17.0,
            has_clef=has_clef,
        ),
        hints={
            "measures": str(index),
            "timeSignature": "4/4",
            "rhythmReference": "quarter quarter quarter quarter",
        },
        callId=f"rhythm-with-reference-{index}",
    )


def test_review_schema_accepts_rhythm_only() -> None:
    raw = json.dumps({"measures": [{"index": 6, "beats": [
        {"duration": "eighth", "dots": 1, "rest": False},
        {"duration": "eighth", "dots": 0, "rest": True},
    ]}]})
    response = validate_review(raw)
    assert response.measures[0].beats[0].duration == "eighth"
    assert response.measures[0].unreadable is False


def test_review_schema_rejects_pitch_fields() -> None:
    raw = json.dumps({"measures": [{"index": 6, "beats": [
        {"duration": "quarter", "dots": 0, "rest": False, "notes": [{"fret": 3}]}
    ]}]})
    with pytest.raises(SchemaError):
        validate_review(raw)


def test_review_suffix_contains_reference_and_time_signature() -> None:
    suffix = build_review_suffix({
        "measures": "6",
        "timeSignature": "4/4",
        "rhythmReference": "eighth. 16th eighth eighth eighthr eighth eighthr eighth",
    })
    assert "4/4" in suffix
    assert "eighth. 16th eighth" in suffix
    assert "音高" in suffix and "不要输出" in suffix


def test_review_suffix_omits_reference_when_unavailable() -> None:
    suffix = build_review_suffix({"measures": "6", "timeSignature": "4/4",
                                  "rhythmReference": None})
    assert "机器读不出" in suffix


def test_review_suffix_never_mentions_tab_or_note_counts() -> None:
    """五线谱有头/TAB 无数字的排版不能成为复审的依赖：suffix 不提 TAB/数字块/音数。"""
    suffix = build_review_suffix({"measures": "13", "timeSignature": "4/4",
                                  "rhythmReference": "quarterr eighthr eighth quarter eighth eighth"})
    assert "TAB" not in suffix
    assert "数字块" not in suffix
    assert "音数" not in suffix


def test_review_systems_repairs_once_after_pitch_field(tmp_path: Path) -> None:
    provider = FakeProvider([
        # 第一次：模型习惯性带 notes/fret → schema 拒绝
        {"measures": [{"index": 6, "beats": [
            {"duration": "quarter", "dots": 0, "rest": False,
             "notes": [{"fret": 3, "string": 2}]}]}]},
        # 第二次：只给节奏 → 通过
        {"measures": [{"index": 6, "beats": [
            {"duration": "quarter", "dots": 0, "rest": False}]}]},
    ])
    results = review_systems([_task(tmp_path)], provider, _cfg())
    assert len(results) == 1
    assert len(results[0].reviews) == 1
    assert results[0].reviews[0].beats[0].duration == "quarter"
    assert len(provider.requests) == 2
    assert provider.requests[1].prompt_suffix.count("failed validation") == 1
    assert "pitch" not in provider.requests[0].prompt_suffix.lower()


def test_review_systems_rejects_measure_index_mismatch(tmp_path: Path) -> None:
    provider = FakeProvider([{"measures": [{"index": 7, "beats": []}]},
                             {"measures": [{"index": 7, "beats": []}]}])
    result = review_systems([_task(tmp_path, index=6)], provider, _cfg())[0]
    assert result.errorCode == ErrorCode.E_VLM_SCHEMA


def test_review_systems_refuses_crop_without_clef(tmp_path: Path) -> None:
    task = _task(tmp_path, has_clef=False)
    with pytest.raises(ValueError):
        review_systems([task], FakeProvider([]), _cfg())


def test_review_prompt_prefix_is_stable() -> None:
    prefix_a = load_review_prompt()
    prefix_b = load_review_prompt()
    assert prefix_a == prefix_b
    assert "{{" not in prefix_a
    assert "rhythm-review-1" in prefix_a
    assert "只有五线谱" in prefix_a
