"""`assets/glyphs` 的 SVG 字形资产与加载器（R-14）。"""

from __future__ import annotations

import numpy as np

from aiaomr.score.locate.tab.glyph_svg import (
    DATA_DIR,
    parse_paths,
    render,
)

EXPECTED = {str(digit) for digit in range(10)} | {"x", "paren-left", "paren-right"}


def test_every_asset_parses_and_renders() -> None:
    for path in sorted(DATA_DIR.glob("*.svg")):
        text = path.read_text(encoding="utf-8")
        assert parse_paths(text), f"{path.name} 没有可解析的多边形"
        mask = render(text)
        assert mask.sum() > 0, f"{path.name} 渲染为空"
        assert mask.dtype == np.uint8


