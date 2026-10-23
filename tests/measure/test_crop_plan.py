"""裁切规划的测试（规格 §2.4 RD-02/03；计划任务 5）。"""

from __future__ import annotations

from pathlib import Path

import numpy as np
from PIL import Image

from aiaomr.kernel.config import load_config
from aiaomr.measure.crop_plan import _STAFF_PAD_DEG, _TAB_PAD_DEG, plan
from aiaomr.score.locate.tab.bars import find_bars
from tests.fixtures.pages import one_system_page, system_of


def _tasks(tmp_path: Path, width: int, height: int, deg: int, bars: tuple[int, ...]):
    arr, bands = one_system_page(width=width, height=height, deg=deg, bars=bars)
    system = system_of(bands, tab_spacing=max(12, int(deg * 1.5)), page_width=width)
    system.measures = find_bars(arr, system, deg=float(deg))
    image = Image.fromarray(arr).convert("RGB")
    cfg = load_config("deepseek_flash")
    return plan(image, [system], tmp_path, cfg)


def test_small_system_is_upscaled_to_target(tmp_path: Path) -> None:
    """小系统必须上采样到 1.6 MP（P0 实测）；默认 1 小节/裁片（2026-10-23）。"""
    tasks = _tasks(tmp_path, width=1600, height=420, deg=12, bars=(60, 500, 940, 1380))

    assert len(tasks) == 3
    assert [box.index for task in tasks for box in task.measures] == [1, 2, 3]
    for task in tasks:
        crop = task.crop
        assert abs(crop.px / 1.6e6 - 1.0) <= 0.02
        assert Path(crop.path).exists()
    assert tasks[0].crop.has_clef is True


def test_wide_system_is_split_with_header_strip(tmp_path: Path) -> None:
    """默认 1 小节/裁片：每个小节一张，第二张起左边拼谱号条，并在提示里说明。"""
    tasks = _tasks(tmp_path, width=3000, height=900, deg=60, bars=(100, 800, 1500, 2200, 2900))

    assert len(tasks) == 4
    for task in tasks:
        assert abs(task.crop.px / 1.6e6 - 1.0) <= 0.05
    assert tasks[0].hints["hasStrip"] is False
    for task in tasks[1:]:
        assert task.hints["hasStrip"] is True
        assert task.hints["stripPx"] > 0
    # 拆分不能改变小节归属
    assert [box.index for task in tasks for box in task.measures] == [1, 2, 3, 4]


def test_crop_keeps_two_staff_spaces_above_and_one_below(tmp_path: Path) -> None:
    """RD-11：五线谱上沿外拓 2 格，TAB 下沿外拓 1 格（单位 deg）。"""
    arr, bands = one_system_page(width=900, height=560, deg=12, bars=(60, 400, 740))
    system = system_of(bands, tab_spacing=18, page_width=900)
    system.measures = find_bars(arr, system, deg=12.0)
    image = Image.fromarray(arr).convert("RGB")
    cfg = load_config("deepseek_flash")

    tasks = plan(image, [system], tmp_path, cfg)

    deg = (system.y1 - system.y0) / 4.0
    # RD-11 的固定外拓：五线谱 2 格、TAB 1 格。它们写死在代码里，不是配置参数。
    assert (_STAFF_PAD_DEG, _TAB_PAD_DEG) == (2.0, 1.0)
    pad_top = int(round(_STAFF_PAD_DEG * deg))
    pad_bottom = int(round(_TAB_PAD_DEG * deg))
    assert tasks
    left, top, right, bottom = tasks[0].crop.box
    assert top == max(0, int(round(system.y0)) - pad_top)
    assert bottom == min(image.size[1], int(round(system.tabY1)) + pad_bottom + 1)


def test_skip_measures_are_not_sent_and_runs_stay_contiguous(tmp_path: Path) -> None:
    """骨架阶段判出的多小节休止小节不送模型；跳过它后不能把两侧小节拼进同一张图。"""
    arr, bands = one_system_page(width=1600, height=700, deg=12, margin=160, bars=(60, 400, 740, 1080, 1420))
    system = system_of(bands, tab_spacing=18, page_width=1600)
    system.measures = find_bars(arr, system, deg=12.0)
    image = Image.fromarray(arr).convert("RGB")
    cfg = load_config("deepseek_flash")

    tasks = plan(image, [system], tmp_path, cfg, skip_measures={2})

    covered = [box.index for task in tasks for box in task.measures]
    assert 2 not in covered
    assert covered == [1, 3, 4]
    # 第 2 小节被跳过，所以 1 和 3 不能在同一张裁片里
    for task in tasks:
        indices = [box.index for box in task.measures]
        assert indices == list(range(indices[0], indices[0] + len(indices)))
