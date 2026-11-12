"""灰度观测模型（P1a，`score/locate/ink.py`）的合成测试。

按 `out/analysis/2026-11-10-hanabi-truth-eval/GRAYSCALE-MODELING.md` 的缺陷清单造样本：
亮度梯度（D1/D3）、细笔画 + 模糊 + 孤点（D4）、半透明水印（D3）、低对比双峰（D8）、
normalized/cut 语义（旧检测器复用）、灰度域谱线减除（D6）。

这里只锁"模型性质"，不锁实现细节；数值是文献初值（待标定），没有用 truth 调过。
"""

from __future__ import annotations

import cv2
import numpy as np

from aiaomr.score.locate.ink import (
    INK_STRONG_DEFAULT,
    INK_WEAK_DEFAULT,
    observe,
    remove_staff_lines,
    thickness_fwhm,
)
from aiaomr.score.locate.preprocess import adaptive_cut
from tests.fixtures.pages import page_with_systems


def _gradient_page() -> tuple[np.ndarray, np.ndarray]:
    """纸色从 140 线性升到 240、墨色 = 0.2×局部纸色的三根粗横笔画。"""
    width, height = 320, 240
    ramp = np.linspace(140.0, 240.0, width, dtype=np.float32)
    page = np.repeat(ramp[None, :], height, axis=0)
    strokes = np.zeros((height, width), dtype=bool)
    for top in (40, 120, 200):
        page[top : top + 8] = 0.2 * page[top : top + 8]
        strokes[top : top + 8] = True
    return np.clip(np.rint(page), 0, 255).astype(np.uint8), strokes


def _split_lighting_page() -> tuple[np.ndarray, np.ndarray]:
    """左半纸色 170（暗光/水印带）、右半 240；横贯一条 2 px 线 + 一个孤立弱墨点。"""
    height, width = 240, 320
    page = np.full((height, width), 240.0, dtype=np.float32)
    page[:, :160] = 170.0
    page[120:122, :] = 0.2 * page[120:122, :]
    page[36:39, 26:29] = 100.0
    blurred = cv2.GaussianBlur(page, (0, 0), 1.2)
    line = np.zeros((height, width), dtype=bool)
    line[120:123, :] = True
    return np.clip(np.rint(blurred), 0, 255).astype(np.uint8), line


def test_illumination_gradient_contrast_is_flat() -> None:
    page, strokes = _gradient_page()

    obs = observe(page)

    ink_contrast = obs.contrast[strokes]
    assert abs(float(np.median(ink_contrast)) - 0.8) <= 0.05
    low, high = np.percentile(ink_contrast, [5.0, 95.0])
    assert float(high - low) <= 0.05, f"对比度应沿亮度梯度保持常数，实测 {low:.3f}..{high:.3f}"
    assert float(obs.strong[strokes].mean()) > 0.95
    assert float(obs.weak[~strokes].mean()) < 0.02
    assert obs.quality["bimodal"] is True

    # 旧 P80−60 把暗端的纸也判成墨（D1）：这正是要替换的内容分位数硬切。
    old_ink = page < adaptive_cut(page)
    assert float(old_ink[~strokes].mean()) > 0.10


def test_thin_blurred_stroke_keeps_weak_edges_and_drops_isolated_speck() -> None:
    page, line = _split_lighting_page()
    obs = observe(page, block_px=32)

    # 暗端纸色不再被硬切洪水淹没：整页墨比例接近笔画本身。
    assert float(obs.quality["inkFraction"]) < 0.10
    old_ink = page < adaptive_cut(page)
    assert float(old_ink[:, :140].mean()) > 0.80

    # 迟滞：强墨芯 + 连到强墨的模糊弱边都保留；孤立弱墨点被丢掉。
    assert float(obs.strong[120:122].mean()) > 0.9
    assert float(obs.weak[122].mean()) > 0.5
    assert float(obs.weak[line].mean()) > float(obs.strong[line].mean())
    assert not obs.weak[37, 27]
    assert float(obs.contrast[37, 27]) >= INK_WEAK_DEFAULT
    assert bool(old_ink[37, 27])
    # 迟滞后只剩背景 + 这条笔画（孤立弱墨没有成为连通域）。
    components, _ = cv2.connectedComponents((obs.strong | obs.weak).astype(np.uint8), connectivity=8)
    assert components == 2

    # 半高宽应接近真实线宽（2 px，σ=1.2 模糊后 2–4 px）。
    width = thickness_fwhm(obs.contrast, 60, 121)
    assert width is not None
    assert 1.8 <= width <= 4.2, f"FWHM 应接近 2 px 线宽，实测 {width:.2f}"

    # 无模糊的 3 px 粗笔画：FWHM 应量到约 3 px；不在墨上返回 None。
    sharp = np.zeros((21, 5), dtype=np.float32)
    sharp[8:11, :] = 0.8
    assert 2.8 <= thickness_fwhm(sharp, 2, 9) <= 3.2
    assert thickness_fwhm(sharp, 2, 16) is None


def test_semi_transparent_watermark_does_not_pull_paper_down() -> None:
    page = np.full((160, 256), 240, dtype=np.uint8)
    for top in (40, 140):
        page[top : top + 2, :] = 40
    patch = np.zeros(page.shape, dtype=bool)
    patch[60:84, 40:216] = True
    page[patch] = 200

    obs = observe(page)

    assert float(obs.paper[patch].min()) >= 235
    patch_contrast = obs.contrast[patch]
    assert 0.12 <= float(np.median(patch_contrast)) <= 0.22
    assert not obs.strong[patch].any()
    assert not obs.weak[patch].any()
    assert float(obs.strong[~patch].mean()) > 0.01
    assert obs.quality["bimodal"] is True
    assert float(obs.quality["inkFraction"]) < 0.06


def test_low_contrast_page_abstains_instead_of_hard_cut() -> None:
    noisy = np.random.default_rng(11)
    flat = np.clip(220.0 + noisy.normal(0.0, 4.0, (120, 160)), 0, 255).astype(np.uint8)
    same_gray = np.full((160, 160), 200, dtype=np.uint8)
    same_gray[40:100, 40:120] = 185

    for page in (flat, same_gray):
        obs = observe(page, block_px=32)
        assert obs.quality["bimodal"] is False
        assert obs.quality["reason"] == "low_contrast"
        assert not obs.strong.any()
        assert not obs.weak.any()


def test_normalized_map_follows_legacy_gray_convention_and_cut() -> None:
    page = page_with_systems(n_systems=1, width=400, height=200, deg=12, line_thickness=2)
    page[30:50, 60:90] = 0
    obs = observe(page)
    normalized = obs.normalized()

    # 旧检测器约定：低值 = 墨。normalized 必须能直接喂 `arr < cut`。
    assert normalized.dtype == np.uint8
    assert normalized.shape == page.shape
    paper = page >= 250
    assert int(normalized[paper].min()) >= 253
    assert int(normalized[30:50, 60:90].max()) <= 2
    assert int(normalized.min()) == 0
    assert int(normalized.max()) == 255

    expected_cut = float(round(255.0 * (1.0 - INK_WEAK_DEFAULT)))
    assert obs.cut == expected_cut
    # 无迟滞前 `normalized < cut` 与 `contrast >= weak` 逐像素一致（同一刻度）。
    assert np.array_equal(normalized < obs.cut, obs.contrast >= INK_WEAK_DEFAULT)
    assert not bool((normalized[paper] < obs.cut).any())
    assert abs(INK_STRONG_DEFAULT - 0.45) < 1e-9


def test_remove_staff_lines_erases_line_rows_but_keeps_crossing_glyph() -> None:
    page = np.full((140, 200), 240, dtype=np.uint8)
    page[50:52, :] = 30
    page[70:72, :] = 30
    page[30:90, 100:103] = 20

    out = remove_staff_lines(page, (50.0, 70.0), deg=20.0)

    assert out.dtype == np.uint8
    assert out.shape == page.shape
    assert int(out[50:52, 20].min()) >= 230
    assert int(out[70:72, 190].min()) >= 230
    assert int(out[50:52, 100:103].max()) <= 60
    assert bool((out[30:90, 101] < 120).all())
    assert np.array_equal(out[30:49], page[30:49])
    assert np.array_equal(remove_staff_lines(page, (), 20.0), page)
