"""`tab/glyphs.py`：字形切分、归一化、自举字形库（kNN 投票 + 清理 + abstain）。

数据来源是"第一次真实读数"：模型 digit 字符串当弱标签，同一页/同一曲的同形字形投票固化。
本文件全部用合成字形（`cv2.putText`）测行为，不依赖 out/ 运行时产物。
"""

from __future__ import annotations

import cv2
import numpy as np

from aiaomr.score.locate.tab.digits import DigitBlock, ink_mask
from aiaomr.score.locate.tab import glyphs as glyphs_module
from aiaomr.score.locate.tab.glyphs import (
    MUTE_LABEL,
    GlyphBox,
    GlyphLibrary,
    _line_thickness,
    glyphs_of,
    normalize,
    value_of_digits,
)

SPACING = 40.0


def _draw(image: np.ndarray, text: str, left: int, baseline: int, *, scale: float = 1.15,
          thickness: int = 2) -> tuple[int, int, int, int]:
    """在图上画一个字形，返回它的 bbox (left, right, top, bottom)。"""
    cv2.putText(image, text, (left, baseline), cv2.FONT_HERSHEY_SIMPLEX, scale, 0,
                thickness, cv2.LINE_AA)
    width, height = cv2.getTextSize(text, cv2.FONT_HERSHEY_SIMPLEX, scale, thickness)[0]
    return (left, left + width - 1, baseline - height, baseline - 1)


def _block(bbox, *, glyphs: int = 1, tied: bool = False, string: int = 2) -> DigitBlock:
    left, right, top, bottom = bbox
    return DigitBlock(
        x_frac=0.5, string=string, left=left, right=right, top=top, bottom=bottom,
        glyphs=glyphs, tied=tied,
    )


def _blank(width: int = 600, height: int = 300) -> np.ndarray:
    return np.full((height, width), 255, dtype=np.uint8)


# ---------------------------------------------------------------- 切分


def test_single_glyph_is_cut_from_block() -> None:
    image = _blank()
    bbox = _draw(image, "6", 120, 200)

    glyphs = glyphs_of(image, [_block(bbox)], SPACING, [])

    assert len(glyphs) == 1
    glyph = glyphs[0]
    assert isinstance(glyph, GlyphBox)
    assert glyph.block_index == 0 and glyph.glyph_index == 0
    assert glyph.right > glyph.left and glyph.bottom > glyph.top
    assert glyph.mask.dtype == np.uint8 and glyph.mask.max() == 1


def test_two_digit_block_is_split_in_x_order() -> None:
    image = _blank()
    bbox12 = _draw(image, "12", 100, 200)

    glyphs = glyphs_of(image, [_block(bbox12, glyphs=2)], SPACING, [])

    assert [glyph.glyph_index for glyph in glyphs] == [0, 1]
    assert glyphs[0].left < glyphs[1].left
    # 两位数块要真的被切成两个字形，而不是一整块
    assert glyphs[0].right < glyphs[1].left


def test_parentheses_are_not_glyphs() -> None:
    """`(3)` 的括号是细高字形，块 bbox 只框数字；即便括号落在 bbox 里也要按尺寸挡掉。"""
    image = _blank()
    inner = _draw(image, "3", 140, 200)
    # 括号画得比数字高（1.2 弦距），落在数字左右
    cv2.putText(image, "(", (100, 210), cv2.FONT_HERSHEY_SIMPLEX, 1.5, 0, 2, cv2.LINE_AA)
    cv2.putText(image, ")", (190, 210), cv2.FONT_HERSHEY_SIMPLEX, 1.5, 0, 2, cv2.LINE_AA)
    bbox = (100, 200, inner[2] + 20, inner[3] + 10)

    glyphs = glyphs_of(image, [_block(bbox, tied=True)], SPACING, [])

    assert len(glyphs) == 1


def test_line_through_glyph_is_removed_and_glyph_kept() -> None:
    """线未断开时（数字和 TAB 线粘连），按已知线行局部投票擦线，字形不能丢。"""
    image = _blank()
    bbox = _draw(image, "6", 120, 200)
    line_row = (bbox[2] + bbox[3]) // 2
    image[line_row : line_row + 3, :] = 0

    glyphs = glyphs_of(image, [_block(bbox)], SPACING, [float(line_row)])

    assert len(glyphs) == 1
    removed = image < 128
    glyph = glyphs[0]
    assert glyph.mask.sum() > 0
    # 抹线后的字形仍应该覆盖原来的数字区域
    assert glyph.left <= bbox[1] and glyph.top <= bbox[3]


def test_no_synthetic_ink_from_vertical_closing() -> None:
    """投票擦线**不做闭运算**：字形掩码的每个像素都必须来自原图墨迹。

    旧实现「线行 ±2px 整行擦 + 1×9 竖直闭运算」会在被擦掉的空白行上补出原图没有的
    墨迹（闭运算把线两侧的数字墨迹竖向"缝合"），污染自举字形库。
    """
    image = _blank()
    bbox = _draw(image, "6", 120, 200)
    line_row = (bbox[2] + bbox[3]) // 2
    image[line_row, :] = 0  # 1 px 线穿过数字

    glyphs = glyphs_of(image, [_block(bbox)], SPACING, [float(line_row)])

    assert len(glyphs) == 1
    glyph = glyphs[0]
    raw = ink_mask(image)[glyph.top : glyph.bottom + 1,
                          glyph.left : glyph.right + 1].astype(bool)
    assert raw.shape == glyph.mask.shape
    synthetic = int((glyph.mask.astype(bool) & ~raw).sum())
    assert synthetic == 0


def test_line_thickness_is_measured_page_wide() -> None:
    """线厚 = 整页（裁片）线行上暗列的纵向行程 20 分位，不是块内估。"""
    image = _blank(width=400, height=200)
    for row in (100, 101):
        image[row, :] = 0  # 2 px 粗的弦线

    thickness = _line_thickness(ink_mask(image), [100.0])

    assert abs(thickness - 2.0) <= 0.01


def test_thin_line_thickness_falls_back_to_one() -> None:
    """没有可测线墨时线厚退化到 1（不会把线厚估成 0 或很大）。"""
    assert _line_thickness(np.zeros((50, 80), dtype=bool), [25.0]) == 1.0


def test_vertical_stroke_through_line_is_one_glyph() -> None:
    """数字的竖笔画穿过线行：该列纵向行程 ≥ 3×线厚 → 笔画保留，字形仍是一个连通块。"""
    image = _blank(width=200, height=200)
    image[70:100, 100:106] = 0  # 数字竖笔画（模拟"1"的干，高 30 px ≤ 1.05 弦距）
    image[84:86, :] = 0         # 2 px 弦线穿过笔画
    block = _block((96, 110, 66, 104))
    glyphs = glyphs_of(image, [block], SPACING, [84.0])

    assert len(glyphs) == 1
    glyph = glyphs[0]
    # 线行处笔画列（原图墨迹）必须保留，不许被整行擦掉
    for row in (83, 84, 85):
        assert bool(ink_mask(image)[row, 100:106].any())
    assert glyph.height >= 25


def test_ratio_constant_replaces_pixel_constants() -> None:
    """R-03：删掉 `_LINE_ROW_PAD`/`_VERTICAL_CLOSE_KERNEL` 两个 px 常量，换 1 个比例常量。"""
    assert glyphs_module._LINE_KEEP_RUN_RATIO == 3.0
    assert not hasattr(glyphs_module, "_LINE_ROW_PAD")
    assert not hasattr(glyphs_module, "_VERTICAL_CLOSE_KERNEL")


def test_ink_mask_is_public_and_read_only() -> None:
    image = _blank()
    _draw(image, "5", 100, 200)
    original = image.copy()

    mask = ink_mask(image)

    assert mask.dtype == bool
    assert mask.sum() > 0
    assert np.array_equal(image, original)


# ---------------------------------------------------------------- 归一化


def test_normalize_uses_fixed_canvas_and_keeps_aspect() -> None:
    wide = np.zeros((20, 40), dtype=np.uint8)
    wide[5:15, 5:35] = 1
    tall = np.zeros((40, 20), dtype=np.uint8)
    tall[5:35, 5:15] = 1

    first = normalize(wide)
    second = normalize(tall)

    assert first.shape == second.shape == (24, 16)
    assert first.dtype == np.float32
    # letterbox：宽字形在画布上更宽，高字形更高
    assert first.sum() > 0 and second.sum() > 0


def test_normalize_empty_mask_returns_blank_canvas() -> None:
    canvas = normalize(np.zeros((0, 0), dtype=np.uint8))

    assert canvas.shape == (24, 16)
    assert canvas.sum() == 0


# ---------------------------------------------------------------- 自举库


def _digit_samples(library: GlyphLibrary, digits: str, *, variants: int = 3) -> None:
    """给每个类画 variants 个略不同的样本（同一字体、不同位置/粗细）。"""
    for char in digits:
        for variant in range(variants):
            image = _blank()
            bbox = _draw(image, char, 120 + 3 * variant, 200,
                         scale=1.15 + 0.03 * variant, thickness=2 + (variant % 2))
            glyphs = glyphs_of(image, [_block(bbox)], SPACING, [])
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
        glyphs = glyphs_of(image, [_block(bbox)], SPACING, [])
        label, score, margin = library.classify(normalize(glyphs[0].mask))
        assert label == char, f"{char} 被分成 {label}（score {score:.3f}）"


def test_class_too_small_abstains() -> None:
    library = GlyphLibrary()
    _digit_samples(library, "01", variants=1)  # 每个类只有 1 个样本
    image = _blank()
    bbox = _draw(image, "1", 150, 220)
    glyphs = glyphs_of(image, [_block(bbox)], SPACING, [])

    label, _score, _margin = library.classify(normalize(glyphs[0].mask))

    assert label is None


def test_clean_removes_mislabeled_outliers() -> None:
    library = GlyphLibrary()
    _digit_samples(library, "35678")
    # 一个退化掩码（几乎没墨迹）被错标成 "3"：这是清理该抓的离群样本
    # （实图上表现为切分失败/线抹残的碎片）。
    degenerate = np.zeros((6, 6), dtype=np.uint8)
    degenerate[0, 0] = 1
    library.add(normalize(degenerate), "3", origin="poison")

    removed = library.clean()

    assert removed >= 1
    assert library.counts()["3"] == 3


def test_poisoned_seed_does_not_flip_the_vote() -> None:
    """模型把 6 读成 3 的种子混进库后，干净 6 仍然要被投票成 6（spike 里 A8 正是靠这条）。"""
    library = GlyphLibrary()
    _digit_samples(library, "356", variants=4)
    image = _blank()
    bbox = _draw(image, "6", 300, 220)
    glyphs = glyphs_of(image, [_block(bbox)], SPACING, [])
    library.add(normalize(glyphs[0].mask), "3", origin="poison-6-as-3")

    fresh = _blank()
    fresh_bbox = _draw(fresh, "6", 150, 220)
    label, _score, _margin = library.classify(
        normalize(glyphs_of(fresh, [_block(fresh_bbox)], SPACING, [])[0].mask)
    )

    assert label == "6"


def test_classify_can_exclude_a_sample() -> None:
    library = GlyphLibrary()
    _digit_samples(library, "6")
    image = _blank()
    bbox = _draw(image, "6", 150, 220)
    glyphs = glyphs_of(image, [_block(bbox)], SPACING, [])
    mask = normalize(glyphs[0].mask)

    with_self = library.classify(mask)
    without = library.classify(mask, exclude={0})

    assert with_self[0] == "6"
    # 把自身样本排除后，"6" 类只剩 2 个样本 < min_samples → abstain
    assert without[0] is None


def test_value_of_digits_handles_two_digits_and_mute() -> None:
    assert value_of_digits(("1", "2")) == 12
    assert value_of_digits(("0",)) == 0
    assert value_of_digits(("3",)) == 3
    assert value_of_digits((MUTE_LABEL,)) is None
    assert value_of_digits(("1", MUTE_LABEL)) is None


def test_muted_x_goes_through_the_same_vote_as_digits() -> None:
    """闷音 X 和数字走同一条链：进库、kNN 投票、abstain；只是 value 不是品数。"""
    library = GlyphLibrary()
    _digit_samples(library, "356")
    for variant in range(3):
        image = _blank()
        bbox = _draw(image, "X", 120 + 3 * variant, 200, scale=1.15 + 0.02 * variant)
        glyphs = glyphs_of(image, [_block(bbox)], SPACING, [])
        library.add(normalize(glyphs[0].mask), MUTE_LABEL, origin=f"x#{variant}")

    fresh = _blank()
    bbox = _draw(fresh, "X", 150, 220)
    glyphs = glyphs_of(fresh, [_block(bbox)], SPACING, [])
    block = library.classify_block([normalize(glyphs[0].mask)])

    assert block is not None
    assert block.labels == (MUTE_LABEL,)
    assert block.mute is True
    # 分类链与数字一致（能分出来、有分数），但计算音高时它不是品数
    assert block.value is None
    assert block.score > 0.8


def test_mute_label_is_a_reserved_class() -> None:
    """闷音 X 先留口子：库能收 X 样本、能分类出来，但不算品数（value 为 None）。"""
    library = GlyphLibrary()
    _digit_samples(library, "35")
    image = _blank()
    bbox = _draw(image, "X", 150, 220)
    glyphs = glyphs_of(image, [_block(bbox)], SPACING, [])
    library.add(normalize(glyphs[0].mask), MUTE_LABEL, origin="mute#0")
    library.add(normalize(glyphs[0].mask), MUTE_LABEL, origin="mute#1")
    library.add(normalize(glyphs[0].mask), MUTE_LABEL, origin="mute#2")

    label, _score, _margin = library.classify(normalize(glyphs[0].mask))

    assert label == MUTE_LABEL
    assert value_of_digits((label,)) is None


def test_translation_variants_cover_3x3_neighbourhood() -> None:
    """归一化画布的 ±1 px 平移容忍：9 个变体（含原位），抗 1 px 分割抖动。"""
    canvas = np.zeros((24, 16), np.float32)
    canvas[10, 8] = 1.0

    variants = glyphs_module._translation_variants(canvas)

    assert len(variants) == 9
    assert sum(1 for variant in variants if np.array_equal(variant, canvas)) == 1
    assert all(variant.shape == canvas.shape for variant in variants)
    # 平移变体的墨迹位置各不相同（不是 9 份拷贝）
    assert len({variant.tobytes() for variant in variants}) == 9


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
