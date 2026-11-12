"""合成页面：给定位层的测试用 numpy 现画，不依赖真实图片。"""

from __future__ import annotations

from collections.abc import Sequence

import numpy as np

#: 通用五线谱坐标：deg = 12 时线距 12 px（各谱表测试文件原先各写一份）。
STAFF_LINES = (100.0, 112.0, 124.0, 136.0, 148.0)
#: 通用小节盒：每盒 140 px 宽。
STAFF_BOXES = ((80.0, 220.0), (220.0, 360.0), (360.0, 500.0))


def page_with_systems(
    n_systems: int = 3,
    width: int = 1600,
    height: int = 1800,
    deg: int = 12,
    tab_spacing: int = 18,
    tab_gap_deg: float = 4.5,
    last_frac: float = 1.0,
    margin: int = 60,
    system_gap: int = 160,
    line_thickness: int = 1,
) -> np.ndarray:
    """画一张白底页面，每行系统 = 5 条谱线 + 4 条 TAB 线。

    `last_frac` < 0.5 用来模拟"最后一行只占页面三成多宽"的短末行。
    `line_thickness` 用来模拟真实刻谱的谱线厚度（打印出来的谱线通常是 2–3 px）。
    """
    arr = np.full((height, width), 255, dtype=np.uint8)
    y = margin
    for index in range(n_systems):
        is_last = index == n_systems - 1
        ink_width = int(round(width * last_frac)) if is_last else width - margin * 2
        x0 = margin
        for line in range(5):
            top = y + line * deg
            arr[top : top + line_thickness, x0 : x0 + ink_width] = 0
        tab_top = y + 4 * deg + int(round(tab_gap_deg * deg))
        for line in range(4):
            top = tab_top + line * tab_spacing
            arr[top : top + line_thickness, x0 : x0 + ink_width] = 0
        y = tab_top + 3 * tab_spacing + system_gap
    return arr


def tall_video_page(
    n_systems: int = 5, width: int = 1400, deg: int = 12
) -> tuple[np.ndarray, list[tuple[int, int]]]:
    """高合成页（class-5 拼页用）：逐系统不同的小节线相位与音符块，补丁可区分。

    返回 (灰度图, 每系统的 (上界, TAB 下界) 列表)。
    """
    height = 60 + n_systems * 320 + 200
    arr = page_with_systems(n_systems, width=width, height=height, deg=deg)
    bands: list[tuple[int, int]] = []
    y = 60
    for index in range(n_systems):
        tab_top = y + 4 * deg + 54
        tab_bottom = tab_top + 3 * 18
        bands.append((y, tab_bottom))
        for x in range(100 + (index * 23) % 80, width - 100, 200):
            arr[y : tab_bottom + 1, x] = 0
        for k in range(6):
            left = 150 + 200 * k + (index * 13) % 40
            top = y + int(1.2 * deg)
            arr[top : top + 8, left : left + 26] = 0
        y = tab_bottom + 160
    return arr, bands


def with_thick_band(arr: np.ndarray, y: int = 40, thickness: int = 40) -> np.ndarray:
    """在上方加一条贯穿页面的黑边（视频播放条、信纸阴影之类）。"""
    out = arr.copy()
    out[y : y + thickness, :] = 0
    return out


def one_system_page(
    width: int = 1600,
    height: int = 420,
    deg: int = 12,
    tab_spacing: int = 18,
    tab_gap_deg: float = 4.5,
    margin: int = 60,
    bars: tuple[int, ...] = (),
    clef_x: int | None = None,
) -> tuple[np.ndarray, tuple[int, int, int, int]]:
    """一页一个系统，带小节竖线；返回图和 (谱线上, 谱线下, TAB 上, TAB 下)。"""
    arr = page_with_systems(
        1,
        width=width,
        height=height,
        deg=deg,
        tab_spacing=tab_spacing,
        tab_gap_deg=tab_gap_deg,
        margin=margin,
    )
    note_top = margin
    note_bottom = margin + 4 * deg
    tab_top = note_bottom + int(round(tab_gap_deg * deg))
    tab_bottom = tab_top + 3 * tab_spacing
    for x in bars:
        arr[note_top : tab_bottom + 1, x] = 0
    if clef_x is not None:
        # 谱号只画在五线谱带里：它不该被当成小节线
        arr[note_top : note_bottom + 1, clef_x] = 0
    return arr, (note_top, note_bottom, tab_top, tab_bottom)


def add_repeat_sign(
    arr: np.ndarray,
    bands: tuple[int, int, int, int],
    lines: tuple[int, ...],
    dots_side: str = "right",
    deg: int = 12,
) -> None:
    """在系统上画一个反复记号：若干条竖线 + 两个圆点。

    `lines` 是竖线的 x（通常 2 条 = `|:` 或 `:|`，4 条 = `:|:`）；
    `dots_side` 决定圆点画在线的哪一侧（`right` / `left` / `both`），圆点落在第 2、3 间。
    """
    note_top, _note_bottom, _tab_top, tab_bottom = bands
    for x in lines:
        arr[note_top : tab_bottom + 1, x] = 0
    rows = [note_top + int(round(1.5 * deg)), note_top + int(round(2.5 * deg))]
    sides = ("left", "right") if dots_side == "both" else (dots_side,)
    for side in sides:
        x_dot = lines[-1] + 6 if side == "right" else lines[0] - 6
        for row in rows:
            arr[row - 1 : row + 2, x_dot - 1 : x_dot + 2] = 0


def draw_notehead(
    arr: np.ndarray,
    cx: float,
    cy: float,
    deg: float,
    filled: bool = True,
    width_deg: float = 1.2,
    height_deg: float = 0.95,
    angle_deg: float = -20.0,
    ring_deg: float = 0.24,
    shift: int = 4,
) -> None:
    """在灰度图上画一个解析椭圆符头（实心 / 空心）。

    只给五线谱符头模板扫描（规格 §2.1 R-12）的合成图测试用：样本与模板都由解析几何
    生成，不依赖任何字体文件。`cx`/`cy` 是符头中心，`width_deg`/`height_deg` 是外接框
    宽高（单位是格 deg，默认按真图实测的约 1.2 格宽、0.95 格高）。空心符头用"填外椭圆、
    再挖内椭圆"画，`ring_deg` 是环宽（真图上约 8 px，合 0.24 格）。
    """
    import cv2

    scale = 1 << shift
    center = (int(round(cx * scale)), int(round(cy * scale)))
    axes = (
        max(1, int(round(width_deg * deg / 2.0 * scale))),
        max(1, int(round(height_deg * deg / 2.0 * scale))),
    )
    cv2.ellipse(arr, center, axes, angle_deg, 0, 360, 0, -1, cv2.LINE_AA, shift)
    if filled:
        return
    inset = max(1, int(round(ring_deg * deg * scale)))
    inner = (max(1, axes[0] - inset), max(1, axes[1] - inset))
    cv2.ellipse(arr, center, inner, angle_deg, 0, 360, 255, -1, cv2.LINE_AA, shift)


def staff_page(
    width: int = 520,
    height: int = 300,
    *,
    lines: Sequence[float] = STAFF_LINES,
    thickness: int = 1,
    x_range: tuple[int, int] | None = None,
) -> np.ndarray:
    """白底 + 若干条谱线；`x_range` 给定则只画这一段（默认整页）。"""
    arr = np.full((height, width), 255, dtype=np.uint8)
    x0, x1 = x_range if x_range is not None else (0, width)
    left, right = int(round(x0)), int(round(x1))
    for line in lines:
        row = int(round(line))
        arr[row : row + thickness, left:right] = 0
    return arr


def staff_system(
    *,
    lines: Sequence[float] = STAFF_LINES,
    boxes: Sequence[tuple[float, float]] = STAFF_BOXES,
    system_id: int = 1,
    page: int = 0,
    first_index: int = 1,
    header_x0: float = 0.0,
    header_x1: float = 80.0,
    tab_y0: float = 0.0,
    tab_y1: float = 0.0,
    tab_lines: Sequence[float] = (),
):
    """按谱线/小节盒造一个 `System`；`y0`/`y1` 取首末两条谱线。"""
    from aiaomr.kernel.contracts import MeasureBox, System

    line_list = [float(line) for line in lines]
    measure_boxes = [
        MeasureBox(index=first_index + offset, printed=None, x0=float(x0), x1=float(x1),
                   width=float(x1 - x0))
        for offset, (x0, x1) in enumerate(boxes)
    ]
    return System(
        id=system_id,
        page=page,
        y0=line_list[0],
        y1=line_list[-1],
        staffLines=line_list,
        tabY0=tab_y0,
        tabY1=tab_y1,
        tabLines=[float(line) for line in tab_lines],
        measures=measure_boxes,
        headerX0=header_x0,
        headerX1=header_x1,
    )


def paint_block(arr: np.ndarray, x0: float, y0: float, x1: float, y1: float) -> None:
    """画一个实心矩形块当字形（坐标由调用方按 deg 换算，不写绝对像素魔数）。"""
    arr[int(round(y0)) : int(round(y1)), int(round(x0)) : int(round(x1))] = 0


def draw_stem(arr: np.ndarray, x: int, top: int, bottom: int, thickness: int = 2) -> None:
    """画一根竖直符干：从 `top` 到 `bottom`、宽 `thickness` 像素。"""
    arr[top:bottom, x : x + thickness] = 0


def system_of(
    bands: tuple[int, int, int, int],
    tab_spacing: int,
    system_id: int = 1,
    page_width: int = 1600,
):
    """按合成页面的四个 y 坐标造一个 `System`。"""
    from aiaomr.kernel.contracts import System

    note_top, note_bottom, tab_top, tab_bottom = bands
    tab_lines = [float(tab_top + k * tab_spacing) for k in range(4)]
    staff_lines = [float(note_top + k * (note_bottom - note_top) / 4.0) for k in range(5)]
    return System(
        id=system_id,
        page=0,
        y0=float(note_top),
        y1=float(note_bottom),
        staffLines=staff_lines,
        tabY0=float(tab_top),
        tabY1=float(tab_bottom),
        tabLines=tab_lines,
        measures=[],
        headerX0=0.0,
        headerX1=float(page_width),
    )

def paint_tab_digit(
    arr: np.ndarray,
    row: float,
    center_x: int,
    text: str,
    spacing: float,
    *,
    thickness: int = 2,
) -> tuple[int, int, int, int]:
    """在 TAB 弦线上画一个字形（数字或闷音 X），返回 bbox。

    先抹开数字处的弦线再写（实图里数字处的线本来就是断的），字形高度按 0.72 弦距
    缩放，保证落在 digits.py / glyphs.py 的尺寸范围内。测试专用，不进产品。
    """
    import cv2

    target_height = max(6, int(round(0.72 * spacing)))
    base_height = cv2.getTextSize(text, cv2.FONT_HERSHEY_SIMPLEX, 1.0, thickness)[0][1]
    scale = target_height / base_height if base_height else 0.6
    (width, height), _baseline = cv2.getTextSize(text, cv2.FONT_HERSHEY_SIMPLEX, scale, thickness)
    left = int(round(center_x - width / 2))
    top = int(round(row - height / 2))
    row_int = int(round(row))
    arr[max(0, row_int - 1) : row_int + 2, max(0, left - 3) : left + width + 3] = 255
    cv2.putText(arr, text, (left, top + height), cv2.FONT_HERSHEY_SIMPLEX, scale, 0,
                thickness, cv2.LINE_AA)
    return (left, left + width - 1, top, top + height - 1)
