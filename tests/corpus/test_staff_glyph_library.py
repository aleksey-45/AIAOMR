"""TAB 字形切分真图回归：gallery page1 的 4 个数字块（附点层之外的 R-14 门）。

口径来自 task-18 的 Lead 对照原型：
- page1 sys1 共 4 个数字块，块内标签 4/4 与旧实现一致（`0` / `12` / `0` / `7`）；
- 字形掩码的每个像素都必须来自原图墨迹（`synthetic == 0`）——旧「±2px 整行擦 + 1×9 竖闭」
  会在数字内部合成 202 px 墨迹，污染自举字形库。
"""
from __future__ import annotations

from pathlib import Path

import numpy as np
import pytest

from aiaomr.score.locate.page import locate
from aiaomr.score.locate.tab import glyphs as glyphs_module
from aiaomr.score.locate.tab.digits import _scan_candidates, ink_mask, scan_digits
from aiaomr.score.locate.tab.glyphs import GlyphLibrary, glyphs_of, normalize

GALLERY = Path(__file__).resolve().parents[1] / "fixtures" / "staff" / "gallery" / "export"

#: 真图验收（4960×7015 整页定位），日常开发用 `-m "not slow"` 跳过。
pytestmark = pytest.mark.slow


def _page1_sys1_glyphs():
    pages = [str(GALLERY / "page01.png")]
    pageset, images = locate(pages, 3)
    page = pageset.pages[0]
    arr = np.asarray(images[0].convert("L"), dtype=np.float32)
    height, width = arr.shape
    system = page.systems[0]
    tab_fracs = [(float(line) - float(system.y0)) / (float(system.tabY1) - float(system.y0))
                 for line in system.tabLines]
    top_frac = float(system.y0) / height
    bottom_frac = float(system.tabY1) / height
    strip_frac = max(0.0, min(0.9, float(system.headerX1) / width))
    scanned = _scan_candidates(arr, tab_fracs, len(system.tabLines),
                               top_frac=top_frac, bottom_frac=bottom_frac,
                               strip_frac=strip_frac)
    assert scanned is not None
    _candidates, line_rows, spacing, *_rest = scanned
    blocks = scan_digits(arr, tab_fracs, len(system.tabLines),
                         top_frac=top_frac, bottom_frac=bottom_frac,
                         strip_frac=strip_frac)
    boxes = glyphs_of(arr, blocks, spacing, line_rows)
    return arr, blocks, boxes, spacing, line_rows


@pytest.fixture(scope="module")
def page1_sys1_glyphs():
    """整页定位 + 字形切分只跑一次（两个测试共用同一份结果）。"""
    return _page1_sys1_glyphs()


def test_gallery_page1_glyph_blocks_keep_labels(page1_sys1_glyphs) -> None:
    """page1 sys1 的 4 个块切出的字形标签与旧实现 4/4 一致（不回归）。"""
    arr, blocks, boxes, _spacing, _line_rows = page1_sys1_glyphs
    library = GlyphLibrary()
    library.add_priors()
    by_block: dict[int, list] = {}
    for box in boxes:
        by_block.setdefault(box.block_index, []).append(box)
    labels = []
    for block_index in range(len(blocks)):
        block_boxes = sorted(by_block.get(block_index, []), key=lambda b: b.left)
        result = library.classify_block([normalize(box.mask) for box in block_boxes])
        labels.append(None if result is None else result.labels)
    assert labels == [("0",), ("1", "2"), ("0",), ("7",)]
    assert len(boxes) == 5


def test_gallery_glyph_masks_have_no_synthetic_ink(page1_sys1_glyphs) -> None:
    """字形掩码必须全部来自原图墨迹：投票擦线不做闭运算，合成像素 = 0。"""
    arr, _blocks, boxes, _spacing, _line_rows = page1_sys1_glyphs
    ink = ink_mask(arr)
    synthetic = 0
    for box in boxes:
        raw = ink[box.top : box.bottom + 1, box.left : box.right + 1]
        synthetic += int((box.mask.astype(bool) & ~raw).sum())
    assert synthetic == 0


def test_glyph_module_has_no_pixel_erase_constants() -> None:
    """R-03：擦线不再用 px 常量（`_LINE_ROW_PAD`/`_VERTICAL_CLOSE_KERNEL`），只有一个比例常量。"""
    assert glyphs_module._LINE_KEEP_RUN_RATIO == 3.0
    assert not hasattr(glyphs_module, "_LINE_ROW_PAD")
    assert not hasattr(glyphs_module, "_VERTICAL_CLOSE_KERNEL")
