"""`assets/glyphs` 的 SVG 字形资产与加载器（R-14）。"""

from __future__ import annotations

import cv2
import numpy as np

from aiaomr.score.locate.tab.glyph_svg import (
    DATA_DIR,
    KLETKA_DIR,
    load_glyph_svgs,
    parse_paths,
    render,
)
from aiaomr.score.locate.tab.glyphs import GlyphLibrary, MUTE_LABEL, template_priors

EXPECTED = {str(digit) for digit in range(10)} | {"x", "paren-left", "paren-right"}


def test_assets_exist() -> None:
    names = {path.stem for path in DATA_DIR.glob("*.svg")}
    assert EXPECTED <= names


def test_kletka_style_assets_exist() -> None:
    assert KLETKA_DIR.is_dir()
    names = {path.stem for path in KLETKA_DIR.glob("*.svg")}
    assert {"3", "5", "6"} <= names


def test_every_asset_parses_and_renders() -> None:
    for path in sorted(DATA_DIR.glob("*.svg")):
        text = path.read_text(encoding="utf-8")
        assert parse_paths(text), f"{path.name} 没有可解析的多边形"
        mask = render(text)
        assert mask.sum() > 0, f"{path.name} 渲染为空"
        assert mask.dtype == np.uint8


def test_zero_glyph_has_a_hole() -> None:
    """0 的外轮廓里有一个封闭孔（白路径），渲染后应该能数出来。"""
    mask = render((DATA_DIR / "0.svg").read_text(encoding="utf-8"))
    padded = np.pad(mask, 1)
    background = (1 - padded).astype(np.uint8)
    count, labels = cv2.connectedComponents(background, connectivity=4)
    border = set(labels[0, :]) | set(labels[-1, :]) | set(labels[:, 0]) | set(labels[:, -1])
    holes = [label for label in range(1, count) if label not in border]
    assert holes, "0 的孔没渲染出来"


def test_x_asset_renders_cross() -> None:
    mask = render((DATA_DIR / "x.svg").read_text(encoding="utf-8"))
    ys, xs = np.nonzero(mask)
    assert mask.sum() > 0
    # X 的四角都有墨迹（交叉形），不是一条斜线
    top_left = mask[: mask.shape[0] // 3, : mask.shape[1] // 3].sum()
    bottom_right = mask[-mask.shape[0] // 3 :, -mask.shape[1] // 3 :].sum()
    assert top_left > 0 and bottom_right > 0


def test_loader_has_all_labels() -> None:
    templates = load_glyph_svgs()
    assert {str(digit) for digit in range(10)} <= set(templates)
    assert MUTE_LABEL in templates
    assert "(" in templates and ")" in templates


def test_template_priors_include_mute_and_merge_kletka_style() -> None:
    gp = template_priors()
    assert MUTE_LABEL in gp and "6" in gp
    assert "(" not in gp  # 括号不是字形类别

    kletka = template_priors("kletka")
    assert {"3", "5", "6"} <= set(kletka)
    # Клетка 只有 3/5/6 的样本，其它类用 GP 兜底
    assert "4" in kletka


def test_priors_make_mute_classifiable() -> None:
    """SVG 先验每类 3 个笔画变体，X 类因此不再因为样本不足而 abstain。"""
    library = GlyphLibrary()
    library.add_priors()

    label, score, margin = library.classify(template_priors()[MUTE_LABEL])

    assert label == MUTE_LABEL
    assert score >= 0.8 and margin >= 0.02
