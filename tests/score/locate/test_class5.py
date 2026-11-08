"""C1：class-5 UI 掩码 / 小节线闭合 / 视频尺度印刷号（合成 + 真实帧跳过式真图门）。"""

from __future__ import annotations

from pathlib import Path

import numpy as np
import pytest
from PIL import Image, ImageDraw

from aiaomr.kernel.contracts import MeasureBox, PageSet, System
from aiaomr.score.locate.class5 import barline_closures, ui_profile
from aiaomr.score.locate.staff.numbers import read_printed_chain

ROOT = Path(__file__).resolve().parents[3]
CLASS5_INPUT = ROOT / "out/tmp/class5/page1input"
CLASS5_RUN = ROOT / "out/tmp/class5/page1run"


def _system() -> System:
    return System(
        id=1, page=0, y0=40.0, y1=90.0,
        staffLines=[50.0, 60.0, 70.0, 80.0, 90.0],
        tabY0=130.0, tabY1=190.0, tabLines=[140.0, 155.0, 170.0, 185.0],
        measures=[MeasureBox(index=1, x0=20.0, x1=400.0, width=380.0)],
        headerX0=20.0, headerX1=80.0,
    )


def _frame() -> tuple[Image.Image, np.ndarray]:
    image = Image.new("RGB", (500, 220), (255, 255, 255))
    draw = ImageDraw.Draw(image)
    for row in _system().staffLines + _system().tabLines:
        draw.line([(20, row), (400, row)], fill=(0, 0, 0), width=1)
    draw.line([(100, 45), (100, 195)], fill=(0, 0, 0), width=2)  # 完整小节线
    draw.line([(300, 45), (300, 95)], fill=(0, 0, 0), width=2)   # 只有谱表段
    mask = np.zeros((220, 500), dtype=bool)
    draw.rectangle([290, 125, 315, 195], fill=(255, 255, 255))  # 不透明 UI 压 TAB
    mask[125:196, 290:316] = True
    return image, mask


def test_ui_mask_only_marks_overlays() -> None:
    clean = Image.new("RGB", (300, 200), (255, 255, 255))
    profile = ui_profile(clean)
    assert not profile.mask.any()

    frame = Image.new("RGB", (300, 200), (255, 255, 255))
    draw = ImageDraw.Draw(frame)
    draw.rectangle([40, 40, 160, 110], fill=(245, 246, 207))  # 黄高亮
    draw.rectangle([180, 20, 220, 180], fill=(90, 90, 90))    # 播放头底衬
    draw.line([(200, 20), (200, 180)], fill=(255, 255, 255), width=3)  # 播放头
    draw.rectangle([0, 0, 299, 12], fill=(20, 20, 20))  # 标题条
    profile = ui_profile(frame)

    assert profile.mask.any()
    assert profile.colored_ratio > 0.0
    assert profile.playhead_xs
    labels = {overlay["label"] for overlay in profile.overlays}
    assert {"colored_overlay", "playhead", "dark_bar"} & labels


def test_barline_closes_when_tab_part_is_masked() -> None:
    image, mask = _frame()

    closures = barline_closures(image, _system(), mask)

    assert [closure["x"] for closure in closures] == [300]
    closure = closures[0]
    assert closure["staffCover"] >= 0.75
    assert closure["tabCover"] <= 0.30
    assert closure["masked"] >= 0.45
    assert closure["reason"] == "staff_only_barline"


def test_barline_with_visible_tab_is_not_closed() -> None:
    image, mask = _frame()
    mask[:, :] = False

    assert barline_closures(image, _system(), mask) == ()


def test_barline_closures_are_deterministic() -> None:
    image, mask = _frame()
    first = barline_closures(image, _system(), mask)
    second = barline_closures(image, _system(), mask)
    assert first == second


@pytest.mark.slow
def test_real_class5_frame_ui_and_video_numbers() -> None:
    if not (CLASS5_INPUT / "p1.png").exists() or not CLASS5_RUN.exists():
        pytest.skip("缺少 class-5 page1 帧/基线")
    image = Image.open(CLASS5_INPUT / "p1.png").convert("RGB")
    profile = ui_profile(image)
    assert profile.colored_ratio > 0.01
    pageset = PageSet.model_validate_json(
        (CLASS5_RUN / "pageset.json").read_text(encoding="utf-8"))
    images = [Image.open(CLASS5_INPUT / f"p{page_number}.png").convert("RGB")
              for page_number in range(1, len(pageset.pages) + 1)]
    chain = read_printed_chain(pageset, images, video_scale=True)
    values = chain.report()["values"]
    # 第 1 页 sys01–04 的印刷号链（与 clean page1 的 1,17,... 同源）。
    assert values == [1, 17, 18, 19, 20, 21, 22, 23, 25, 26, 27, 28,
                      29, 30, 31, 32, 33, 45, 46, 47, 48, 49, 50, 51]
    for page in pageset.pages:
        closures = barline_closures(image, page.systems[0], profile.mask)
        assert isinstance(closures, tuple)
