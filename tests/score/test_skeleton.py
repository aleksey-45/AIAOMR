"""骨架读取的测试（规格 §2.2 S-01/S-05、§2.2.1 兜底；计划任务 8 的五个用例）。

另含 class-5 计数字形多小节休止路径（F4）：合成页 + 合成图像，不跑模型。
"""

from __future__ import annotations

import json
from pathlib import Path
from types import SimpleNamespace

import numpy as np
from PIL import Image

from aiaomr.cli import stage_skeleton
from aiaomr.kernel.config import load_config
from aiaomr.kernel.contracts import (
    Crop,
    MeasureBox,
    Page,
    PageSet,
    System,
)
from aiaomr.providers.base import VisionResponse
from aiaomr.score.locate.skeleton import page_region
from aiaomr.score.skeleton.read import apply_structure, default_skeleton, read_skeleton
from tests.fixtures.fakes import make_ctx

#: 合成页的几何：一格 300 px、一个系统 4 格高（与 count 判据的"格"一致）。
DEG = 20.0


class FakeProvider:
    def __init__(self, content: dict) -> None:
        self.content = content
        self.calls = []

    def read(self, request):
        self.calls.append(request)
        return VisionResponse(
            content=json.dumps(self.content, ensure_ascii=False),
            usage={"prompt_tokens": 100, "completion_tokens": 20},
            duration_ms=3,
        )


def make_crop(tmp_path: Path, name: str = "header.png") -> Crop:
    path = tmp_path / name
    Image.new("RGB", (200, 80), "white").save(path)
    return Crop(path=str(path), box=[0, 0, 200, 80], kind="sheet", px=16000, deg=17.0, has_clef=True)


FULL = {
    "timeSignature": {"beats": 4, "beatType": 4},
    "keySignature": "BMajor",
    "tempo": 96,
    "tuning": [28, 33, 38, 43],
    "stringCount": 4,
    "title": "打上花火",
    "artist": "DAOKO",
}


def test_header_is_read(tmp_path: Path) -> None:
    cfg = load_config("deepseek_flash")
    skel = read_skeleton(make_crop(tmp_path), FakeProvider(FULL), cfg)

    assert skel.title == "打上花火"
    assert skel.artist == "DAOKO"
    assert skel.timeSignatures[0].beats == 4
    assert skel.keySignatures[0].key == "BMajor"
    assert skel.tempos[0].bpm == 96
    assert skel.tuning == [28, 33, 38, 43]
    assert skel.provenance.timeSignatures == "read"
    assert skel.provenance.tempos == "read"


# ---- class-5 计数字形多小节休止（F4，不跑模型）---------------------------------

#: 打上花火整曲 68 格网格的号链（1/8/17 段首可信号 + 缺 72 的那一格靠前后夹）。
WHOLE_SONG_TRUSTED = {
    1: 1, 2: 17, 3: 18, 4: 23, 5: 25, 6: 26, 7: 33, 8: 45, 9: 46,
    10: 72, 11: 84, 12: 85,
}


def _system(system_id: int, y0: float, count: int, first_index: int) -> System:
    staff = [y0 + DEG * line for line in range(5)]
    measures = [
        MeasureBox(index=first_index + offset, printed=None,
                   x0=100.0 + 300.0 * offset, x1=400.0 + 300.0 * offset, width=300.0)
        for offset in range(count)
    ]
    return System(
        id=system_id, page=1, y0=y0, y1=staff[-1], staffLines=staff,
        tabY0=y0 + 160.0, tabY1=y0 + 240.0, tabLines=[],
        measures=measures, headerX0=20.0, headerX1=90.0,
    )


def _page_set(boxes_per_system: list[int]) -> tuple[PageSet, np.ndarray]:
    """一串系统各带若干显示格；系统间距 240 px，使上一系统的谱线不落进下一系统的计数字形带。"""
    systems, first = [], 1
    for position, count in enumerate(boxes_per_system):
        systems.append(_system(position + 1, 120.0 + 240.0 * position, count, first))
        first += count
    width = int(200 + 300 * max(boxes_per_system))
    height = int(120 + 240 * (len(boxes_per_system) - 1) + 320)
    canvas = np.full((height, width), 255, np.uint8)
    page = Page(path="", width=width, height=height, deg=DEG, systems=systems)
    return PageSet(pages=[page], **{"class": 5}, degGlobal=DEG), canvas


def _with_count_glyphs(canvas: np.ndarray, pageset: PageSet, indexes: set[int]) -> Image.Image:
    """在指定显示格上方画一个大号方块（落在计数数字判据内），表示"这条是休止条"。"""
    arr = canvas.copy()
    for page in pageset.pages:
        for system in page.systems:
            for box in system.measures:
                if box.index not in indexes:
                    continue
                top = int(round(system.y0 - 3.0 * DEG))
                left = int(round(box.x0)) + 40
                arr[top: top + 40, left: left + 20] = 0
    return Image.fromarray(arr)


def _facts(image: Image.Image) -> SimpleNamespace:
    return SimpleNamespace(page_regions={1: page_region(image)}, printed={}, multiRest=[],
                           timeSignature=None, keySignature=None, clef=None)


def _chain(trusted: dict[int, int]):
    entries = [SimpleNamespace(anchor_bar=index, value=value)
               for index, value in trusted.items()]
    return SimpleNamespace(entries=entries)


def _ctx(pageset, image, tmp_path: Path, *, input_class: int = 5, printed_chain=None):
    """只喂 class-5 骨架路径需要的字段；不提供 provider 时不会调用模型。"""
    ctx = make_ctx(
        pageset=pageset, images=[image], printed_chain=printed_chain,
        out_dir=tmp_path / "out", song="测试曲",
        args={"input_class": input_class},
        cfg=SimpleNamespace(provider=SimpleNamespace(max_concurrency=4)),
    )
    ctx.out_dir.mkdir(parents=True, exist_ok=True)
    return ctx


def _sections(skeleton) -> list[tuple[int, int]]:
    return [(section.measure, section.count) for section in skeleton.multiRest]


def test_class5_count_glyph_path_finds_four_sections(tmp_path: Path) -> None:
    """整曲页：4 段休止（段首 + 条数都来自号链，计数字形只给"这里有条"）。"""
    pageset, canvas = _page_set([12])
    image = _with_count_glyphs(canvas, pageset, {1, 4, 7, 10})
    ctx = _ctx(pageset, image, tmp_path, printed_chain=_chain(WHOLE_SONG_TRUSTED))
    skeleton = default_skeleton("T", 4)

    counted = stage_skeleton._apply_count_multirest(ctx, skeleton, _facts(image))

    assert counted is True
    assert _sections(skeleton) == [(1, 16), (4, 2), (7, 12), (10, 12)]
    assert [(s.page, s.system) for s in skeleton.multiRest] == [(1, 1)] * 4


def test_apply_structure_reports_out_of_range_bars(tmp_path: Path) -> None:
    """越界行/小节不再静默丢弃：记 warning 事件（行号、行内小节、实际格数）。"""
    pageset, _canvas = _page_set([5])
    skeleton = default_skeleton("T", 4)
    emitted: list[tuple] = []

    apply_structure(
        skeleton,
        [(1, SimpleNamespace(row=1, measure=6, count=12)),
         (1, SimpleNamespace(row=9, measure=1, count=4))],
        pageset,
        emit=lambda *args, **kwargs: emitted.append((args, kwargs)),
    )

    assert skeleton.multiRest == []
    dropped = [kwargs for args, kwargs in emitted if args[1] == "skeleton.structure.dropped"]
    assert dropped == [{"level": "warn", "bars": [
        {"row": 1, "measure": 6, "count": 12, "reason": "measure_out_of_range",
         "measures": 5},
        {"row": 9, "measure": 1, "count": 4, "reason": "row_out_of_range", "rows": 1},
    ]}]

