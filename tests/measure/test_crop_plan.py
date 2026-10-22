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
    """小系统必须上采样到 1.6 MP（P0 实测）。"""
    tasks = _tasks(tmp_path, width=1600, height=420, deg=12, bars=(60, 500, 940, 1380))

    assert len(tasks) == 1
    crop = tasks[0].crop
    assert abs(crop.px / 1.6e6 - 1.0) <= 0.02
    assert crop.has_clef is True
    assert Path(crop.path).exists()


def test_wide_system_is_split_with_header_strip(tmp_path: Path) -> None:
    """超过 1.6 MP 的系统按小节边界拆开，第二张左边拼谱号条，并在提示里说明。"""
    tasks = _tasks(tmp_path, width=3000, height=900, deg=60, bars=(100, 800, 1500, 2200, 2900))

    assert len(tasks) == 2
    for task in tasks:
        assert abs(task.crop.px / 1.6e6 - 1.0) <= 0.05
    assert tasks[0].hints["hasStrip"] is False
    assert tasks[1].hints["hasStrip"] is True
    assert tasks[1].hints["stripPx"] > 0
    # 拆分不能改变小节归属
    assert [box.index for task in tasks for box in task.measures] == [1, 2, 3, 4]


def _add_multirest(
    arr: "np.ndarray",
    bands: tuple[int, int, int, int],
    x0: int,
    x1: int,
    deg: int = 12,
) -> None:
    """画一条多小节休止条（贯穿小节的粗横线）和它上方的大号计数数字。"""
    note_top = bands[0]
    mid = note_top + 2 * deg
    thickness = max(6, int(round(0.30 * deg)))
    arr[mid - thickness // 2 : mid + thickness // 2 + 1, x0:x1] = 0
    center = (x0 + x1) // 2
    arr[note_top - 7 * deg : note_top - 5 * deg, center - 12 : center + 12] = 0


def test_crop_keeps_multirest_count_number(tmp_path: Path) -> None:
    """多小节休止条上面的计数数字（"8"/"16"）必须进裁片，不能被 2 格外拓截掉。"""
    deg = 12
    arr, bands = one_system_page(
        width=1600, height=700, deg=deg, margin=160, bars=(60, 500, 940, 1380)
    )
    _add_multirest(arr, bands, x0=70, x1=490, deg=deg)
    system = system_of(bands, tab_spacing=18, page_width=1600)
    system.measures = find_bars(arr, system, deg=float(deg))
    image = Image.fromarray(arr).convert("RGB")

    tasks = plan(image, [system], tmp_path, load_config("deepseek_flash"))

    assert tasks
    top = tasks[0].crop.box[1]
    number_top = bands[0] - 7 * deg
    assert top <= number_top


def test_crop_without_multirest_keeps_two_space_pad(tmp_path: Path) -> None:
    """普通系统不能因为这条规则把外拓变大——仍然是 2 格。"""
    deg = 12
    arr, bands = one_system_page(
        width=1600, height=700, deg=deg, margin=160, bars=(60, 500, 940, 1380)
    )
    system = system_of(bands, tab_spacing=18, page_width=1600)
    system.measures = find_bars(arr, system, deg=float(deg))
    image = Image.fromarray(arr).convert("RGB")

    tasks = plan(image, [system], tmp_path, load_config("deepseek_flash"))

    assert tasks
    assert tasks[0].crop.box[1] == max(0, int(round(system.y0)) - int(round(2.0 * deg)))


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
