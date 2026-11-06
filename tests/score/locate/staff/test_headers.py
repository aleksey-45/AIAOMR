"""谱号区右界（headerX1）：被窗口右缘截断的内容字形不许并进 header 串。

Клетка m7/m19 的反复记号 `|:` 与第一个八分音符只隔约 1.1 格：header 窗口（第一个真实
小节盒左端起 10.5 格）右缘正好切在首符头中间，截断块的右缘被当成 header 串右缘，
headerX1 越过首符头中心，符头搜索带左界（headerX1）把小节第一个符头整个漏掉。
"""

from __future__ import annotations

import numpy as np
import pytest

from aiaomr.kernel.contracts import MeasureBox, System
from aiaomr.score.locate.staff import headers

DEG = 40.0
LINES = [100.0, 140.0, 180.0, 220.0, 260.0]
BOX_X0 = 100.0
BOX_X1 = 2000.0


def _page(width: int = 2100, height: int = 400) -> np.ndarray:
    """白底 + 五条谱线（从系统边线 BOX_X0 画到盒右界附近）。"""
    arr = np.full((height, width), 255, dtype=np.uint8)
    for line in LINES:
        row = int(round(line))
        arr[row : row + 1, int(BOX_X0) : int(BOX_X1)] = 0
    return arr


def _block(arr: np.ndarray, x0: float, y0: float, x1: float, y1: float) -> None:
    """画一个实心矩形块当字形（坐标按 deg 换算，不写绝对像素魔数）。"""
    arr[int(round(y0)) : int(round(y1)), int(round(x0)) : int(round(x1))] = 0


def _system() -> System:
    return System(
        id=1,
        page=0,
        y0=LINES[0],
        y1=LINES[-1],
        staffLines=list(LINES),
        tabY0=0.0,
        tabY1=0.0,
        tabLines=[],
        measures=[MeasureBox(index=1, printed=None, x0=BOX_X0, x1=BOX_X1,
                             width=BOX_X1 - BOX_X0)],
        headerX0=BOX_X0,
        headerX1=BOX_X1,
    )


def test_clipped_content_block_does_not_define_header_right() -> None:
    """反复记号后的第一个内容字形被窗口切掉右半：headerX1 停在反复记号的右缘。"""
    arr = _page()
    x0 = BOX_X0
    # 谱号(1.0–2.0 格) + 调号(2.5–3.5) + 反复记号竖线(4.5–4.8) + 反复记号圆点(5.5–5.8)
    _block(arr, x0 + 1.0 * DEG, LINES[0], x0 + 2.0 * DEG, LINES[-1])
    _block(arr, x0 + 2.5 * DEG, LINES[0], x0 + 3.5 * DEG, LINES[-1])
    _block(arr, x0 + 4.5 * DEG, LINES[0], x0 + 4.8 * DEG, LINES[-1])
    repeat_right = x0 + 5.8 * DEG
    _block(arr, x0 + 5.5 * DEG, LINES[2], repeat_right, LINES[2] + 0.8 * DEG)
    # 第一个内容字形（符头）：距反复记号 1.0 格（≤1.1 格的并入阈值），右半被窗口(10.5 格)切掉
    content_left = x0 + 6.8 * DEG
    _block(arr, content_left, LINES[2], x0 + 20.0 * DEG, LINES[2] + 0.8 * DEG)

    system = _system()
    band = headers._band(system, DEG, arr.shape)
    assert band is not None
    clipped = [block for block in headers._glyph_blocks(arr, system, DEG, band)
               if block[1] >= band[3] - 1]
    assert clipped, "内容字形必须真的被窗口右缘截断，否则测不到本次回归"

    detected = headers.find_header_x1(arr, system, DEG)

    assert detected is not None
    assert detected < content_left, detected
    assert detected >= repeat_right
    assert detected <= repeat_right + headers._HEADER_END_PAD_DEG * DEG + 1.0


def test_complete_header_glyphs_keep_old_right_edge() -> None:
    """没有被窗口截断的 header 字形照旧连成一串：右缘 = 最后一个字形 + pad。"""
    arr = _page()
    x0 = BOX_X0
    _block(arr, x0 + 1.0 * DEG, LINES[0], x0 + 2.0 * DEG, LINES[-1])
    _block(arr, x0 + 2.5 * DEG, LINES[0], x0 + 3.5 * DEG, LINES[-1])
    _block(arr, x0 + 4.2 * DEG, LINES[2], x0 + 5.0 * DEG, LINES[2] + 0.8 * DEG)
    last_right = x0 + 5.0 * DEG - 1.0  # 矩形右端开区间，墨块最右列是 x1-1

    detected = headers.find_header_x1(arr, _system(), DEG)

    assert detected == pytest.approx(last_right + headers._HEADER_END_PAD_DEG * DEG)
