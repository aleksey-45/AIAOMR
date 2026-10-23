"""骨架阶段结构读取（RD-12）：每页系统谱表带 → 多小节休止（页/行/行内小节/条数）。"""

from __future__ import annotations

import json
from pathlib import Path

from PIL import Image

from aiaomr.kernel.contracts import Page, PageSet
from aiaomr.measure.structure import StructureBar, build_page_crops, read_structure
from aiaomr.providers.base import VisionResponse
from aiaomr.score.locate.tab.bars import find_bars
from aiaomr.score.skeleton.read import apply_structure, default_skeleton
from tests.fixtures.pages import one_system_page, system_of


class FakeProvider:
    def __init__(self, payload: dict) -> None:
        self.payload = payload

    def read(self, request):
        return VisionResponse(
            content=json.dumps(self.payload, ensure_ascii=False),
            usage={"prompt_tokens": 10, "completion_tokens": 5, "prompt_cache_miss_tokens": 10},
            duration_ms=1,
        )


def _pageset() -> tuple[PageSet, list[Image.Image]]:
    deg = 12
    arr, bands = one_system_page(width=1200, height=600, deg=deg, margin=160, bars=(60, 400, 740, 1140))
    system = system_of(bands, tab_spacing=18, page_width=1200)
    system.measures = find_bars(arr, system, deg=float(deg))
    system.headerX1 = system.measures[0].x0 + 60  # 合成页的 header 默认整页宽，这里按真实谱号区收窄
    page = Page(path="page.png", width=1200, height=600, deg=float(deg), systems=[system])
    return PageSet(pages=[page], class_=3, degGlobal=float(deg)), [Image.fromarray(arr).convert("RGB")]


def test_build_structure_crops_keeps_clef(tmp_path: Path) -> None:
    pageset, images = _pageset()

    crops = build_page_crops(pageset, images, tmp_path)

    assert len(crops) == 1
    assert crops[0].has_clef is True
    assert Path(crops[0].path).exists()
    assert crops[0].px > 0


def test_read_structure_parses_model_bars(tmp_path: Path) -> None:
    pageset, images = _pageset()
    crops = build_page_crops(pageset, images, tmp_path)
    provider = FakeProvider({"bars": [{"row": 1, "measure": 2, "count": 9}]})

    bars, usages, error = read_structure(pageset, crops, provider)

    assert error is None
    assert len(usages) == 1
    assert bars == [(1, StructureBar(row=1, measure=2, count=9))]


def test_apply_structure_maps_to_global_measure() -> None:
    pageset, _images = _pageset()
    skel = default_skeleton("t")

    apply_structure(skel, [(1, StructureBar(row=1, measure=2, count=9))], pageset)

    assert len(skel.multiRest) == 1
    assert skel.multiRest[0].page == 1
    assert skel.multiRest[0].measure == 2
    assert skel.multiRest[0].count == 9


def test_apply_structure_filters_out_of_range() -> None:
    pageset, _images = _pageset()
    skel = default_skeleton("t")

    apply_structure(skel, [(1, StructureBar(row=9, measure=2, count=9))], pageset)

    assert skel.multiRest == []
