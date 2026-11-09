"""pre-locate 画像的等价性与省功（T23b）：RGB 页不做整页 convert，彩色比例逐位不变。"""

from __future__ import annotations

import numpy as np
from PIL import Image

from aiaomr.score import preprofile
from aiaomr.score.locate.page import detection_gray


def _colored_page(width: int = 400, height: int = 300) -> Image.Image:
    """白底 + 一块彩色覆盖物（color_ratio 非零，便于验证公式等价）。"""
    arr = np.full((height, width, 3), 255, dtype=np.uint8)
    arr[40:120, 60:200] = np.array([200, 30, 40], dtype=np.uint8)
    arr[150:200, 250:360] = np.array([20, 180, 60], dtype=np.uint8)
    return Image.fromarray(arr, mode="RGB")


def test_measure_preprofile_skips_rgb_convert_for_rgb_page(monkeypatch) -> None:
    """已是 RGB 的页不再做整页 `convert("RGB")` 拷贝（省 ~40ms/页），像素路径不变。"""
    image = _colored_page()
    modes: list[str | None] = []
    real_convert = Image.Image.convert

    def spy(self, mode=None, *args, **kwargs):
        modes.append(mode)
        return real_convert(self, mode, *args, **kwargs)

    monkeypatch.setattr(Image.Image, "convert", spy)
    profile = preprofile.measure_preprofile([image])

    assert "RGB" not in modes
    assert profile.pages[0].megapixels == 400 * 300 / 1e6


def test_color_ratio_matches_ptp_reference_formula() -> None:
    """彩色比例与旧实现 `np.ptp(rgb) > 40 & gray != 255` 逐位相同（max-min 等价）。"""
    image = _colored_page()
    profile = preprofile.measure_preprofile([image])

    gray = detection_gray(image)
    rgb = np.asarray(image)
    expected = float(((np.ptp(rgb, axis=2) > 40) & (gray != 255)).mean())

    assert profile.pages[0].color_ratio == expected


def test_gray_page_still_converts_and_profiles() -> None:
    """非 RGB（L 模式）页仍走 convert("RGB")，画像字段正常（行为不变）。"""
    image = _colored_page().convert("L")
    profile = preprofile.measure_preprofile([image])

    assert profile.pages[0].width == 400
    assert profile.pages[0].skew_deg == 0.0
    assert profile.pages[0].color_ratio == 0.0
