"""骨架机器读取的单元测试：模板、孔洞/竖笔判据、印刷号跳变推休止段。

真图回归在 `tests/corpus/test_skeleton_cv.py`（gallery 非留出 + 四曲留出）；
这里锁的是纯函数与文档登记值，跑得快、离线。
"""

from __future__ import annotations

import numpy as np
from PIL import Image

from aiaomr.kernel.contracts import MeasureBox, Page, PageSet, System
from aiaomr.score import skeleton_cv as skeleton_cv_mod
from aiaomr.score.locate import skeleton as locate_skeleton
from aiaomr.score.locate.staff import numbers as numbers_mod
from aiaomr.score.skeleton_cv import (
    MULTIREST_MIN_COVERAGE,
    chain_coverage_ok,
    count_glyph_boxes,
    detect_multirest,
    multirest_from_counts,
    read_skeleton_cv,
)


def _blank_image(width: int = 1400, height: int = 600) -> Image.Image:
    return Image.fromarray(np.full((height, width), 255, np.uint8))


def _with_count_glyph(image: Image.Image, x: int = 220, top: int = 100) -> Image.Image:
    """在休止条上方画一个大号方块（尺寸落在计数数字判据内），表示"这条是休止条"。"""
    arr = np.asarray(image).copy()
    arr[top: top + 70, x: x + 50] = 0
    return Image.fromarray(arr)


def _fake_pageset(boxes: int = 4, deg: float = 35.5) -> PageSet:
    measures = [
        MeasureBox(index=index + 1, printed=None, x0=100.0 + 300.0 * index,
                   x1=400.0 + 300.0 * index, width=300.0)
        for index in range(boxes)
    ]
    system = System(
        id=1, page=1, y0=200.0, y1=float(200.0 + 4 * deg),
        staffLines=[200.0, 200.0 + deg, 200.0 + 2 * deg, 200.0 + 3 * deg, 200.0 + 4 * deg],
        tabY0=400.0, tabY1=560.0, tabLines=[400.0, 453.0, 506.0, 560.0],
        measures=measures, headerX0=100.0, headerX1=280.0,
    )
    page = Page(path="", width=1400, height=600, deg=deg, systems=[system])
    return PageSet(pages=[page], **{"class": 3}, degGlobal=deg)


def test_text_templates_cover_all_digits_with_enough_samples() -> None:
    """每类字形模板必须有 ≥3 个非留出真图样本才接线（T2 教训）。"""
    assert set(locate_skeleton.TEXT_DIGITS) == set("0123456789")
    assert all(template.shape == (24, 16) for template in locate_skeleton.TEXT_DIGITS.values())


def test_timesig_templates_only_include_wired_classes() -> None:
    """拍号数字只接线非留出样本 ≥3 的类：4（12 个）与 2（3 个）。"""
    assert set(locate_skeleton.TIMESIG_DIGITS) == {"2", "4"}


def test_template_matches_itself_with_high_score() -> None:
    for label, template in locate_skeleton.TEXT_DIGITS.items():
        scores = locate_skeleton.score(template, locate_skeleton.TEXT_DIGITS)
        assert scores[0][1] == label and scores[0][0] > 0.95


def test_count_glyph_abstains_on_blank_area() -> None:
    """休止条上方没有字形时不许猜：`(None, False)`。"""
    from aiaomr.score.locate.skeleton import gray, page_cut, read_count_glyph

    pageset = _fake_pageset(boxes=1)
    system = pageset.pages[0].systems[0]
    arr = gray(_blank_image())
    assert read_count_glyph(arr, system, 35.5, page_cut(arr), system.measures[0]) == (None, False)


def test_count_glyph_presence_is_detected_without_value() -> None:
    """大号方块落在尺寸判据内 → 判"有计数数字"（值可以是 None，不起跳变条件）。"""
    from aiaomr.score.locate.skeleton import gray, page_cut, read_count_glyph

    pageset = _fake_pageset(boxes=1)
    system = pageset.pages[0].systems[0]
    arr = gray(_with_count_glyph(_blank_image()))
    _value, present = read_count_glyph(arr, system, 35.5, page_cut(arr), system.measures[0])
    assert present is True


def test_hole_features_disambiguate_0_6_9_and_8() -> None:
    holes = locate_skeleton.TEMPLATE_HOLES
    assert holes["2"] == 0 and holes["3"] == 0 and holes["5"] == 0
    assert holes["8"] == 2
    for label in ("0", "6", "9"):
        assert holes[label] == 1
    centroids = locate_skeleton.TEMPLATE_HOLE_CENTROIDS
    assert centroids["9"] < centroids["0"] < centroids["6"]


def test_stroke_kinds_single_pair_aligned_pair_offset_pair() -> None:
    """单竖笔=降号、双竖笔齐平=升号、双竖笔错位=还原号（判据见 docs/detectors.md）。"""
    deg = 35.5
    flat = [{"x": 0.0, "top": 0, "bottom": 100}]
    sharp = [{"x": 0.0, "top": 10, "bottom": 100}, {"x": 17.0, "top": 16, "bottom": 106}]
    natural = [{"x": 0.0, "top": 10, "bottom": 90}, {"x": 18.0, "top": 40, "bottom": 120}]
    assert locate_skeleton.stroke_kinds(flat, deg) == ["flat"]
    assert locate_skeleton.stroke_kinds(sharp, deg) == ["sharp"]
    assert locate_skeleton.stroke_kinds(natural, deg) == ["natural"]


def test_key_names_map_accidental_counts() -> None:
    assert locate_skeleton.KEY_NAMES_FLAT[0] == "CMajor"
    assert locate_skeleton.KEY_NAMES_FLAT[2] == "BbMajor"
    assert locate_skeleton.KEY_NAMES_FLAT[1] == "FMajor"
    assert locate_skeleton.KEY_NAMES_SHARP[2] == "DMajor"


def test_multirest_count_from_confirmed_printed_jumps() -> None:
    pageset = _fake_pageset(boxes=4)
    blank = [_blank_image()]
    assert detect_multirest(pageset, blank, {1: 1, 2: 2, 3: 3, 4: 4}) == []

    confirmed = [_with_count_glyph(_blank_image(), x=220)]
    assert detect_multirest(pageset, confirmed, {1: 1, 2: 6, 3: 7, 4: 8}) == [(1, 5)]


def test_multirest_rejects_jump_without_count_glyph() -> None:
    """印刷号跳变必须有大号计数字形确认，否则可能是误读的印刷号（gallery m23 反例）。"""
    pageset = _fake_pageset(boxes=4)
    images = [_blank_image()]
    assert detect_multirest(pageset, images, {1: 1, 2: 6, 3: 7, 4: 8}) == []


def test_multirest_abstains_when_printed_numbers_too_sparse() -> None:
    pageset = _fake_pageset(boxes=4)
    images = [_with_count_glyph(_blank_image(), x=220)]
    assert detect_multirest(pageset, images, {1: 1, 2: 6}) == []


def test_multirest_coverage_threshold_is_registered_value() -> None:
    assert MULTIREST_MIN_COVERAGE == 0.75


def test_chain_coverage_needs_three_quarters_of_boxes() -> None:
    """class-5 视频尺度用号链覆盖率（可信条目/显示格）决定是否还叫结构模型。"""
    pageset = _fake_pageset(boxes=4)
    assert chain_coverage_ok(pageset, {1: 1, 2: 2, 3: 3}) is True  # 3/4 = 0.75
    assert chain_coverage_ok(pageset, {1: 1, 2: 2}) is False
    assert chain_coverage_ok(pageset, {}) is False
    # 号链里的 anchor 落在本页格之外（旧链）不算覆盖。
    assert chain_coverage_ok(pageset, {99: 1, 98: 2, 97: 3}) is False


def test_count_glyph_boxes_marks_only_rest_boxes() -> None:
    """只有休止条上方的大号字形算计数字形；普通小节上方的小号印刷号不算。"""
    pageset = _fake_pageset(boxes=4)
    image = _with_count_glyph(_blank_image(), x=220)
    regions = {1: locate_skeleton.page_region(image)}
    assert set(count_glyph_boxes(pageset, regions)) == {1}

    blank = {1: locate_skeleton.page_region(_blank_image())}
    assert count_glyph_boxes(pageset, blank) == {}


def test_multirest_counts_come_from_printed_jumps_not_glyph_values() -> None:
    """单字形读数不可靠（16/12 会被读成 6/2）；条数优先用印刷号差。"""
    present = {1: 6, 4: 3, 7: 5, 10: 5}
    trusted = {1: 1, 2: 17, 3: 18, 4: 23, 5: 25, 6: 26,
               7: 33, 8: 45, 9: 46, 10: 72, 11: 84, 12: 85}
    assert multirest_from_counts(present, trusted) == [
        (1, 16), (4, 2), (7, 12), (10, 12),
    ]


def test_multirest_counts_bracket_missing_printed_number() -> None:
    """段首自己的印刷号缺失（sys9 的号 72）时，用前后两个可信号夹出条数。"""
    assert multirest_from_counts({44: 5}, {43: 71, 45: 84}) == [(44, 12)]


def test_multirest_counts_abstain_without_two_sided_chain() -> None:
    """没有可信号链就不猜条数：单边号、无号、或夹着多个休止格都 abstain。"""
    assert multirest_from_counts({1: 6}, {}) == []
    assert multirest_from_counts({1: 6}, {2: 17}) == []
    assert multirest_from_counts({44: 5, 45: 6}, {43: 71, 46: 90}) == []


def test_multirest_counts_abstain_when_delta_exceeds_contract_limit() -> None:
    """号差超出 `MultiRestSection.count` 上限（64）时不构造段，避免 pydantic 校验崩掉骨架。"""
    assert multirest_from_counts({1: 6}, {1: 1, 2: 100}) == []


def _fake_pageset_with_pages(count: int = 2, boxes: int = 4, deg: float = 35.5) -> PageSet:
    """同一版面重复 count 页（只给每页缓存计数用；小节 index 重复不影响本测试）。"""
    base = _fake_pageset(boxes=boxes, deg=deg)
    pages = [base.pages[0].model_copy(deep=True) for _ in range(count)]
    return PageSet(pages=pages, **{"class": 3}, degGlobal=deg)


def test_gray_and_page_cut_once_per_page(monkeypatch) -> None:
    """一次 read_skeleton_cv 里每页只转 1 次灰度、只算 1 次分位阈值（共用 (arr, cut) 缓存）。"""
    pageset = _fake_pageset_with_pages(count=2)
    images = [_blank_image(), _blank_image()]
    counts = {"gray": 0, "page_cut": 0}
    real_gray, real_cut = locate_skeleton.gray, locate_skeleton.page_cut

    def counting_gray(image):
        counts["gray"] += 1
        return real_gray(image)

    def counting_cut(arr):
        counts["page_cut"] += 1
        return real_cut(arr)

    for module in (locate_skeleton, skeleton_cv_mod, numbers_mod):
        if hasattr(module, "gray"):
            monkeypatch.setattr(module, "gray", counting_gray)
        if hasattr(module, "page_cut"):
            monkeypatch.setattr(module, "page_cut", counting_cut)
    read_skeleton_cv(pageset, images)
    assert counts == {"gray": len(images), "page_cut": len(images)}
