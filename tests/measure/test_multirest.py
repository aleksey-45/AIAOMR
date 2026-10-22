"""多小节休止单独读取（measure 层，规格 RD-12）的测试。"""

from __future__ import annotations

import json
from pathlib import Path

import numpy as np
from PIL import Image

from aiaomr.kernel.config import load_config
from aiaomr.kernel.contracts import Page, PageSet
from aiaomr.kernel.errors import ErrorCode
from aiaomr.measure.multirest import build_task, find_rest_bars, read_multirests
from aiaomr.providers.base import ProviderError, VisionResponse
from aiaomr.score.locate.tab.bars import find_bars
from tests.fixtures.pages import one_system_page, system_of


class FakeProvider:
    def __init__(self, contents: list[dict]) -> None:
        self.contents = list(contents)
        self.calls = []

    def read(self, request):
        self.calls.append(request)
        index = min(len(self.calls) - 1, len(self.contents) - 1)
        return VisionResponse(
            content=json.dumps(self.contents[index], ensure_ascii=False),
            usage={"prompt_tokens": 100, "completion_tokens": 10, "prompt_cache_miss_tokens": 100},
            duration_ms=5,
        )


def _make_page(x0: int, x1: int, offset_deg: float = 0.0) -> tuple[PageSet, list[Image.Image]]:
    """一页一个系统，第 2 小节（x0..x1）画多小节休止条 + 大号计数数字。

    `offset_deg` 把粗横线从五线谱中线挪开，用来模拟符杠/连梁（假休止条）。
    """
    deg = 12
    arr, bands = one_system_page(
        width=1600, height=700, deg=deg, margin=160, bars=(60, 500, 940, 1380)
    )
    note_top = bands[0]
    middle = note_top + 2 * deg + int(round(offset_deg * deg))
    arr[middle - 4 : middle + 4, x0:x1] = 0
    center = (x0 + x1) // 2
    arr[note_top - 7 * deg : note_top - 5 * deg, center - 12 : center + 12] = 0
    system = system_of(bands, tab_spacing=18, page_width=1600)
    system.measures = find_bars(arr, system, deg=float(deg))
    page = Page(path="page.png", width=1600, height=700, deg=float(deg), systems=[system])
    pageset = PageSet(pages=[page], class_=3, degGlobal=float(deg))
    return pageset, [Image.fromarray(arr).convert("RGB")]


def test_find_rest_bars_locates_measure() -> None:
    pageset, images = _make_page(510, 930)

    bars = find_rest_bars(pageset, images)

    assert len(bars) == 1
    assert bars[0].measure_index == 2
    assert bars[0].system_id == 1


def test_beam_off_middle_is_not_rest_bar() -> None:
    """偏离开中线的粗横线是符杠/连梁，不是多小节休止条（六兆年实测过招）。"""
    pageset, images = _make_page(510, 930, offset_deg=0.5)

    assert find_rest_bars(pageset, images) == []


def test_build_task_makes_clef_safe_contact_sheet(tmp_path: Path) -> None:
    pageset, images = _make_page(510, 930)
    bars = find_rest_bars(pageset, images)

    task = build_task(bars, images, tmp_path)

    assert task.crop.has_clef is True
    assert task.crop.kind == "reread"
    assert task.hints["multiRestBars"] == [2]
    assert task.hints["rows"] == 1
    assert Path(task.crop.path).exists()
    assert task.crop.px > 0


def test_read_multirests_maps_counts_in_order(tmp_path: Path) -> None:
    pageset, images = _make_page(510, 930)
    task = build_task(find_rest_bars(pageset, images), images, tmp_path)
    provider = FakeProvider([{"counts": [16]}])

    counts, usage, error = read_multirests(task, provider, load_config("deepseek_flash"))

    assert counts == {2: 16}
    assert usage is not None
    assert error is None


def test_read_multirests_rejects_bad_counts(tmp_path: Path) -> None:
    pageset, images = _make_page(510, 930)
    task = build_task(find_rest_bars(pageset, images), images, tmp_path)
    provider = FakeProvider([{"counts": ["16"]}, {"counts": []}])

    counts, _usage, error = read_multirests(task, provider, load_config("deepseek_flash"))

    assert counts == {}
    assert error is not None


def test_read_multirests_maps_provider_error(tmp_path: Path) -> None:
    pageset, images = _make_page(510, 930)
    task = build_task(find_rest_bars(pageset, images), images, tmp_path)

    class Failing:
        def read(self, request):
            raise ProviderError(ErrorCode.E_VLM_HTTP, "boom")

    counts, _usage, error = read_multirests(task, Failing(), load_config("deepseek_flash"))

    assert counts == {}
    assert error is ErrorCode.E_VLM_HTTP
