"""`tab/glyphs.py`：字形切分、归一化、自举字形库（kNN 投票 + 清理 + abstain）。

数据来源是"第一次真实读数"：模型 digit 字符串当弱标签，同一页/同一曲的同形字形投票固化。
本文件全部用合成字形（`cv2.putText`）测行为，不依赖 out/ 运行时产物。
"""

from __future__ import annotations

import cv2
import numpy as np

from aiaomr.score.locate.tab.glyphs import (
    GlyphLibrary,
    glyphs_of,
    normalize,
)
from tests.fixtures.tab import digit_block

SPACING = 40.0


def _draw(image: np.ndarray, text: str, left: int, baseline: int, *, scale: float = 1.15,
          thickness: int = 2) -> tuple[int, int, int, int]:
    """在图上画一个字形，返回它的 bbox (left, right, top, bottom)。"""
    cv2.putText(image, text, (left, baseline), cv2.FONT_HERSHEY_SIMPLEX, scale, 0,
                thickness, cv2.LINE_AA)
    width, height = cv2.getTextSize(text, cv2.FONT_HERSHEY_SIMPLEX, scale, thickness)[0]
    return (left, left + width - 1, baseline - height, baseline - 1)


def _blank(width: int = 600, height: int = 300) -> np.ndarray:
    return np.full((height, width), 255, dtype=np.uint8)


# ---------------------------------------------------------------- 切分


def test_single_glyph_is_cut_from_block() -> None:
    image = _blank()
    bbox = _draw(image, "6", 120, 200)

    glyphs = glyphs_of(image, [digit_block(bbox)], SPACING, [])

    assert len(glyphs) == 1
    glyph = glyphs[0]
    assert glyph.block_index == 0 and glyph.glyph_index == 0
    assert glyph.right > glyph.left and glyph.bottom > glyph.top
    assert glyph.mask.dtype == np.uint8 and glyph.mask.max() == 1


# ---------------------------------------------------------------- 归一化


# ---------------------------------------------------------------- 自举库


def _digit_samples(library: GlyphLibrary, digits: str, *, variants: int = 3) -> None:
    """给每个类画 variants 个略不同的样本（同一字体、不同位置/粗细）。"""
    for char in digits:
        for variant in range(variants):
            image = _blank()
            bbox = _draw(image, char, 120 + 3 * variant, 200,
                         scale=1.15 + 0.03 * variant, thickness=2 + (variant % 2))
            glyphs = glyphs_of(image, [digit_block(bbox)], SPACING, [])
            assert len(glyphs) == 1
            library.add(normalize(glyphs[0].mask), char, origin=f"{char}#{variant}")
            if variant == 0:
                # 一个类只保留第一个样本的 bbox 给后面的测试用
                pass


def test_library_classifies_puttext_digits() -> None:
    library = GlyphLibrary()
    _digit_samples(library, "0123456789")

    for char in "0123456789":
        image = _blank()
        bbox = _draw(image, char, 150, 220)
        glyphs = glyphs_of(image, [digit_block(bbox)], SPACING, [])
        label, score, margin = library.classify(normalize(glyphs[0].mask))
        assert label == char, f"{char} 被分成 {label}（score {score:.3f}）"


def test_classify_tolerates_one_pixel_segmentation_jitter() -> None:
    """同一字形因分割差 1 px（bbox 多一行白边）时，平移容忍要能读回来。

    对应六兆年 m34 的普通 `9`：mask 比邻居宽 1 px 时旧分类分数正好压线 0.800 → abstain。
    """
    from aiaomr.score.locate.tab.glyphs import template_priors

    prior = (template_priors()["1"] > 0.3).astype(np.uint8)
    base = cv2.resize(prior, (28, 44), interpolation=cv2.INTER_NEAREST)
    jittered = np.zeros((45, 28), np.uint8)
    jittered[0:44, 0:28] = base

    library = GlyphLibrary()
    library.add_priors()
    label, score, _margin = library.classify(normalize(jittered))

    assert label == "1"
    assert score >= 0.80
