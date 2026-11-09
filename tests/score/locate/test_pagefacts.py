"""`PageFacts`：定位阶段算一次整页事实，画像阶段等价复用（计划 T6）。

等价门口径：事实字段与"直接调用"逐项相等；`locate_page` 把它们挂在 `Page` 的私有属性上，
`pageset.json` 序列化不含事实（`--resume` 读回后没有 facts，画像回落重算，降级语义不变）。
"""

from __future__ import annotations

import json
from types import SimpleNamespace

import numpy as np
import pytest
from PIL import Image

from aiaomr.cli import stage_locate
from aiaomr.kernel.contracts import PageSet
from aiaomr.score.locate import page, preprocess
from tests.fixtures.pages import one_system_page


def _write_page(tmp_path, arr: np.ndarray, name: str = "page.png") -> str:
    path = tmp_path / name
    Image.fromarray(arr).convert("RGB").save(path)
    return str(path)


def _synthetic_page(tmp_path) -> str:
    arr, _bands = one_system_page(width=1600, height=420, deg=12, bars=(60, 500, 940))
    return _write_page(tmp_path, arr)


def test_page_facts_match_direct_scans(tmp_path) -> None:
    """facts 每个字段与定位阶段同口径的直接调用逐项相等（复用不改变任何判据输入）。"""
    path = _synthetic_page(tmp_path)
    image, array = page.load_page(path)
    cut = preprocess.adaptive_cut(array)

    facts = preprocess.page_facts(image, array, cut)

    assert np.array_equal(facts.arr, array)
    assert facts.cut == cut
    assert np.array_equal(facts.dark, array < cut)
    assert facts.runs == preprocess.line_runs(array, cut=cut)
    assert facts.extents == preprocess.ink_extents(array, cut=cut)
    assert facts.color == pytest.approx(preprocess.color_ratio(image, array))


def test_locate_page_attaches_facts(tmp_path) -> None:
    """`locate_page` 的二元组签名不变，事实挂在 Page 的私有属性上。"""
    path = _synthetic_page(tmp_path)

    located, image = page.locate_page(path)

    facts = page.page_facts_of(located)
    assert facts is not None
    assert np.array_equal(facts.arr, page.detection_gray(image))


def test_locate_attaches_facts_per_page_and_keeps_pageset_json_clean(tmp_path) -> None:
    """多页并行同样每页带 facts；`pageset.json`（model_dump）不含事实，读回后回落重算。"""
    arr, _bands = one_system_page(width=1600, height=420, deg=12, bars=(60, 500, 940))
    paths = [_write_page(tmp_path, arr, f"p{index}.png") for index in range(2)]

    pageset, _images = page.locate(paths, 3)

    assert all(page.page_facts_of(item) is not None for item in pageset.pages)
    assert "_page_facts" not in json.dumps(pageset.model_dump())
    loaded = PageSet.model_validate_json(pageset.model_dump_json())
    assert all(page.page_facts_of(item) is None for item in loaded.pages)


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


def test_measure_profile_falls_back_to_empty_profile_on_error(
    monkeypatch: pytest.MonkeyPatch,
) -> None:
    """画像失败只降级不阻断：异常 → 空画像（与改动前一致）。"""

    def boom(*args, **kwargs):
        raise RuntimeError("画像失败")

    monkeypatch.setattr(stage_locate.PageProfile, "measure", classmethod(boom))
    ctx = SimpleNamespace(pageset=SimpleNamespace(pages=[]), images=[], profile=None)

    stage_locate._measure_profile(ctx)

    assert ctx.profile == stage_locate.PageProfile()
