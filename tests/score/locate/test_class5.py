"""C1：class-5 UI 掩码 / 白控件 / 小节线闭合 / 视频尺度印刷号（合成帧 + 真图跳过式门）。"""

from __future__ import annotations

from pathlib import Path

import numpy as np
import pytest
from PIL import Image, ImageDraw

from aiaomr.kernel.contracts import MeasureBox, Page, PageSet, System
from aiaomr.score.locate.class5 import (
    barline_closures,
    close_measure_boxes,
    text_ui_mask,
    ui_profile,
    white_control_mask,
)
from aiaomr.score.locate.staff.numbers import read_printed_chain

ROOT = Path(__file__).resolve().parents[3]
CLASS5_INPUT = ROOT / "out/tmp/class5/page1input"
CLASS5_RUN = ROOT / "out/tmp/class5/page1run"
#: 视频截图底色（实测 243 灰，不是纯白）：白控件只在非白底页上有意义。
VIDEO_BACKDROP = (243, 243, 243)
#: 合成系统的格距：(90-40)/4。
DEG = 12.5


def _system() -> System:
    return System(
        id=1, page=0, y0=40.0, y1=90.0,
        staffLines=[50.0, 60.0, 70.0, 80.0, 90.0],
        tabY0=130.0, tabY1=190.0, tabLines=[140.0, 155.0, 170.0, 185.0],
        measures=[MeasureBox(index=1, x0=20.0, x1=400.0, width=380.0)],
        headerX0=20.0, headerX1=80.0,
    )


def _frame(occluded: bool = True, full_staff_line: bool = True) -> Image.Image:
    """合成视频帧：灰底、谱表+TAB 横线、x=100 完整小节线、x=300 只有谱表段。"""
    image = Image.new("RGB", (500, 220), VIDEO_BACKDROP)
    draw = ImageDraw.Draw(image)
    for row in _system().staffLines + _system().tabLines:
        draw.line([(20, row), (400, row)], fill=(0, 0, 0), width=1)
    draw.line([(100, 45), (100, 195)], fill=(0, 0, 0), width=2)
    if full_staff_line:
        draw.line([(300, 45), (300, 95)], fill=(0, 0, 0), width=2)
    else:
        draw.line([(300, 60), (300, 95)], fill=(0, 0, 0), width=2)  # 符干：从第 2 条线起
    if occluded:
        draw.rectangle([275, 125, 330, 195], fill=(255, 255, 255))  # 白色控件压 TAB
    return image


def _edge_system() -> System:
    """右端小节线只有谱表段、TAB 被白控件压住的系统（last box 右界停在 300）。"""
    return System(
        id=1, page=0, y0=40.0, y1=90.0,
        staffLines=[50.0, 60.0, 70.0, 80.0, 90.0],
        tabY0=130.0, tabY1=190.0, tabLines=[140.0, 155.0, 170.0, 185.0],
        measures=[MeasureBox(index=1, x0=20.0, x1=300.0, width=280.0)],
        headerX0=20.0, headerX1=80.0,
    )


def _edge_frame() -> Image.Image:
    image = Image.new("RGB", (520, 220), VIDEO_BACKDROP)
    draw = ImageDraw.Draw(image)
    for row in _edge_system().staffLines + _edge_system().tabLines:
        draw.line([(20, row), (490, row)], fill=(0, 0, 0), width=1)
    draw.line([(490, 45), (490, 95)], fill=(0, 0, 0), width=2)
    draw.rectangle([460, 125, 520, 195], fill=(255, 255, 255))
    return image


def test_ui_profile_marks_video_overlays_only() -> None:
    clean = Image.new("RGB", (300, 200), (255, 255, 255))
    assert not ui_profile(clean).mask.any()
    assert not white_control_mask(clean).any()  # 白底页没有"白色控件"

    frame = Image.new("RGB", (300, 200), VIDEO_BACKDROP)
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
    white = white_control_mask(frame)
    assert white[30:60, 210:250].mean() == 0.0  # 背景不是白色控件


def test_white_control_marks_near_white_block_on_video_backdrop() -> None:
    frame = Image.new("RGB", (300, 200), VIDEO_BACKDROP)
    ImageDraw.Draw(frame).rectangle([100, 100, 180, 160], fill=(253, 253, 253))

    white = white_control_mask(frame)

    assert white[110:150, 110:170].mean() > 0.9
    assert white[10:50, 10:50].mean() == 0.0


def test_text_ui_mask_only_removes_cold_colored_ui() -> None:
    frame = Image.new("RGB", (60, 40), VIDEO_BACKDROP)
    draw = ImageDraw.Draw(frame)
    draw.rectangle([0, 0, 19, 39], fill=(245, 246, 207))   # 黄高亮底衬
    draw.rectangle([20, 0, 39, 39], fill=(139, 145, 109))  # 高亮底衬下的暗色印刷墨迹
    draw.rectangle([40, 0, 59, 39], fill=(185, 215, 216))  # 蓝播放头

    mask = text_ui_mask(frame)

    assert not mask[:, 0:20].any()   # 高亮底衬本身不是墨迹，但也不能连累印刷墨迹
    assert not mask[:, 20:40].any()  # 被高亮染色的暗字必须留下
    assert mask[:, 40:60].all()


def test_barline_closes_when_tab_is_white_controlled() -> None:
    closures = barline_closures(_frame(), _system())

    assert [closure["x"] for closure in closures] == [300]
    closure = closures[0]
    assert closure["staffCover"] >= 0.75
    assert closure["tabCover"] <= 0.30
    assert closure["whiteCover"] >= 0.45
    assert closure["rightEdge"] is False  # 系统右端在 x=400，闭合证据只报不建格
    assert closure["reason"] == "staff_only_barline"


def test_barline_with_visible_tab_is_not_closed() -> None:
    assert barline_closures(_frame(occluded=False), _system()) == ()


def test_barline_scan_reaches_staff_ink_right_end_and_builds_measure() -> None:
    page = Page(path="synthetic.png", width=520, height=220, deg=DEG,
                systems=[_edge_system()])

    closures = barline_closures(_edge_frame(), _edge_system())
    assert [closure["x"] for closure in closures] == [490]
    assert closures[0]["rightEdge"] is True

    added = close_measure_boxes(page, _edge_frame())

    assert added == [{"page": 0, "system": 1, "x0": 300.0, "x1": 490.0,
                      "width": 190.0}]
    measures = page.systems[0].measures
    assert len(measures) == 2
    assert (measures[-1].x0, measures[-1].x1, measures[-1].width) == (300.0, 490.0, 190.0)


def test_stem_starting_below_first_staff_line_is_not_closed() -> None:
    """sys12 x=2009 假闭合的合成形态：符干从第 2 条谱线起、白控件证据也够，仍必须拒绝。"""
    closures = barline_closures(_frame(full_staff_line=False), _system())

    assert closures == ()
    page = Page(path="synthetic.png", width=520, height=220, deg=DEG, systems=[_system()])
    assert close_measure_boxes(page, _frame(full_staff_line=False)) == []
    assert len(page.systems[0].measures) == 1


def test_yellow_highlight_is_not_occlusion_evidence() -> None:
    image = _frame(occluded=False)
    draw = ImageDraw.Draw(image)
    draw.rectangle([275, 125, 330, 195], fill=(245, 246, 207))  # 半透明黄高亮
    mask = ui_profile(image).mask
    assert mask[125:196, 275:331].mean() > 0.5  # 高亮进了 UI 掩码（只作无证据）

    assert barline_closures(image, _system()) == ()


def test_barline_closures_are_deterministic() -> None:
    first = barline_closures(_frame(), _system())
    second = barline_closures(_frame(), _system())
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
        closures = barline_closures(image, page.systems[0])
        assert isinstance(closures, tuple)
