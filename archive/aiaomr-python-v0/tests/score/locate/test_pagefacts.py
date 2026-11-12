"""`PageFacts`：定位阶段算一次整页事实，画像阶段等价复用（计划 T6）。

等价门口径：事实字段与"直接调用"逐项相等；`locate_page` 把它们挂在 `Page` 的私有属性上，
`pageset.json` 序列化不含事实（`--resume` 读回后没有 facts，画像回落重算，降级语义不变）。
"""

from __future__ import annotations

from types import SimpleNamespace

import numpy as np
import pytest
from PIL import Image

from aiaomr.cli import stage_locate
from aiaomr.score.locate import page
from tests.fixtures.pages import one_system_page


def _write_page(tmp_path, arr: np.ndarray, name: str = "page.png") -> str:
    path = tmp_path / name
    Image.fromarray(arr).convert("RGB").save(path)
    return str(path)


def _synthetic_page(tmp_path) -> str:
    arr, _bands = one_system_page(width=1600, height=420, deg=12, bars=(60, 500, 940))
    return _write_page(tmp_path, arr)


def test_stage_locate_profile_consumes_facts(tmp_path, monkeypatch: pytest.MonkeyPatch) -> None:
    """stage_locate 把每页 facts 传给 `PageProfile.measure`（接线不能静默回落重算）。"""
    path = _synthetic_page(tmp_path)
    pageset, images = page.locate([path], 3)
    captured: dict[str, object] = {}

    class RecordingProfile:
        @classmethod
        def measure(cls, pageset_, images_, facts=None):
            captured["facts"] = facts
            return "PROFILE"

    monkeypatch.setattr(stage_locate, "PageProfile", RecordingProfile)
    ctx = SimpleNamespace(pageset=pageset, images=images, profile=None)
    stage_locate._measure_profile(ctx)

    assert ctx.profile == "PROFILE"
    assert captured["facts"] and all(fact is not None for fact in captured["facts"])


