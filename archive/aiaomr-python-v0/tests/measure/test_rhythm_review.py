"""`measure/rhythm_review.py`：节奏复审 prompt/schema/请求（AD-06..AD-08）。

只测 L2 的形状与请求：裁片抹白在 Task 2，候选/评分在 tools（Task 3-4）。
"""

from __future__ import annotations

import json
from pathlib import Path

import numpy as np
import pytest
from PIL import Image

from aiaomr.kernel.config import load_config
from aiaomr.kernel.contracts import Crop, MeasureBox, MeasureTask
from aiaomr.measure.rhythm_review import (
    build_review_suffix,
    mask_tab_band,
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


def test_review_schema_rejects_pitch_fields() -> None:
    raw = json.dumps({"measures": [{"index": 6, "beats": [
        {"duration": "quarter", "dots": 0, "rest": False, "notes": [{"fret": 3}]}
    ]}]})
    with pytest.raises(SchemaError):
        validate_review(raw)


def test_review_suffix_never_mentions_tab_or_note_counts() -> None:
    """五线谱有头/TAB 无数字的排版不能成为复审的依赖：suffix 不提 TAB/数字块/音数。"""
    suffix = build_review_suffix({"measures": "13", "timeSignature": "4/4",
                                  "rhythmReference": "quarterr eighthr eighth quarter eighth eighth"})
    assert "TAB" not in suffix
    assert "数字块" not in suffix
    assert "音数" not in suffix


def test_review_systems_refuses_crop_without_clef(tmp_path: Path) -> None:
    task = _task(tmp_path, has_clef=False)
    with pytest.raises(ValueError):
        review_systems([task], FakeProvider([]), _cfg())


# ---- Task 2：staff-only 裁片（TAB 带抹白）------------------------------------


def test_mask_tab_band_keeps_clef_area_untouched() -> None:
    arr = np.full((200, 120), 255, np.uint8)
    arr[10:40, 5:25] = 0        # 谱号字形（谱表内）
    masked = mask_tab_band(arr, [20.0, 32.0, 44.0], (0.0, 0.0, 120.0, 200.0),
                           tab_top=64.0)
    assert masked[10:40, 5:25].max() == 0


