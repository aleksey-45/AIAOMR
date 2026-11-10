"""class-5 播放器截图的输入净化：UI 掩码（只作"无证据"）+ 小节线闭合证据与消费（C1）。

红线：不改谱面像素、不生成式擦 UI；被不透明控件挡住的 TAB 段只用谱表段竖线推断小节线，
并留证据；判不出就不判。UI 掩码/闭合只有 `--class 5` 的 locate 路径消费。
"""

from __future__ import annotations

from dataclasses import dataclass, field
from typing import Any

import cv2
import numpy as np

from ...kernel.contracts import MeasureBox
from .preprocess import adaptive_cut

#: UI 彩色覆盖（黄高亮等）：通道极差与亮度下限；低于此的是谱面灰阶。
_UI_COLOR_SPREAD_MIN = 28
_UI_COLOR_VALUE_MIN = 110
#: 播放器标题条/状态条的连续深色行：整行深色占比与灰度上限。
_UI_DARK_ROW_RATIO = 0.85
_UI_DARK_ROW_MAX = 70
#: 播放头：整列近白占比 ≥0.45、列宽 ≤6 px（竖线；宽块不算）。
_UI_PLAYHEAD_MIN_COVER = 0.45
_UI_PLAYHEAD_MAX_WIDTH_PX = 6
#: 白色不透明控件（视频 UI 白块/水印）：近白、低彩度、成块；白底页没有"白控件"可言。
_WHITE_CTRL_MIN_VALUE = 250
_WHITE_CTRL_MAX_CHROMA = 16
_WHITE_CTRL_MIN_AREA_PX = 300
_WHITE_BACKDROP_MAX = 250
#: 小节线闭合：谱表段竖线覆盖/线宽、TAB 段可见上限、白控件证据覆盖下限。
_BARLINE_MIN_STAFF_COVER = 0.75
_BARLINE_MAX_THICKNESS_DEG = 0.40
_BARLINE_TAB_VISIBLE_MAX = 0.30
_BARLINE_WHITE_COVER_MIN = 0.45
#: 闭合闸：竖线墨迹必须贯穿整组谱表线（符干从第 2 条起会被拒）；白控件证据在 ±2 格内找；
#: 只把"系统右端"的闭合建成新小节框，且新框宽度至少 2 格（避免碎片假小节）。
_BARLINE_STAFF_RUN_MIN = 0.95
_BARLINE_WHITE_SEARCH_DEG = 2.00
_BARLINE_RIGHT_EDGE_TOL_DEG = 1.50
_BARLINE_MIN_NEW_MEASURE_DEG = 2.00


@dataclass(frozen=True)
class UiProfile:
    """一页/一帧的 UI 画像：`mask=True` 的像素只当"无证据"，不参与谱面判定。"""

    mask: np.ndarray
    overlays: tuple[dict[str, Any], ...] = field(default_factory=tuple)
    colored_ratio: float = 0.0
    dark_row_ratio: float = 0.0
    playhead_xs: tuple[int, ...] = ()

    def covers(self, region) -> float:
        """区域（行列切片）里掩码占比。"""
        return float(self.mask[region].mean()) if self.mask[region].size else 0.0


def _boxes(mask: np.ndarray, label: str, why: str) -> list[dict[str, Any]]:
    count, labels, stats, _centroids = cv2.connectedComponentsWithStats(
        mask.astype(np.uint8), connectivity=8)
    found: list[dict[str, Any]] = []
    for index in range(1, count):
        x, y, width, height, area = stats[index]
        if area <= 0:
            continue
        found.append({
            "label": label, "rect": [int(x), int(y), int(x + width - 1), int(y + height - 1)],
            "area": int(area), "why": why,
        })
    return found


def fix_task_deg(pageset, tasks) -> None:
    """class-5 裁片页是单系统条带，crop_plan 会把 crop 高度当 4 格（实测 59.8 倍）；
    用 pageset 的谱线间距校正裁片 deg，避免 onset 配对/贴梁容差被放大。"""
    systems = {(page_number, system.id): system
               for page_number, page in enumerate(pageset.pages, start=1)
               for system in page.systems}
    fallback = next(iter(systems.values()), None)
    for task in tasks:
        page = int(task.hints.get("page", 1))
        system = systems.get((page, int(task.hints.get("system", task.system))), fallback)
        if system is None:
            continue
        deg = (float(system.y1) - float(system.y0)) / 4.0
        if system.staffLines:
            deg = (float(system.staffLines[-1]) - float(system.staffLines[0])) / 4.0
        if deg > 0:
            task.crop.deg = deg


def ui_profile(image) -> UiProfile:
    """从帧图检测 UI（色度/饱和度异常、深色条、播放头竖线、水印），产出只读掩码。"""
    arr = np.asarray(image.convert("RGB"), dtype=np.int16)
    height, width, _channels = arr.shape
    spread = arr.max(axis=2) - arr.min(axis=2)
    value = arr.max(axis=2)
    colored = (spread >= _UI_COLOR_SPREAD_MIN) & (value >= _UI_COLOR_VALUE_MIN)
    gray = np.asarray(image.convert("L"), dtype=np.uint8)
    dark_rows = gray.mean(axis=1) < _UI_DARK_ROW_MAX
    dark_row_mask = np.zeros_like(gray, dtype=bool)
    dark_row_mask[dark_rows, :] = True
    bright = arr.min(axis=2) >= 235
    column_cover = bright.mean(axis=0)
    playhead_columns = [int(x) for x in np.where(column_cover >= _UI_PLAYHEAD_MIN_COVER)[0]]
    playhead_mask = np.zeros_like(gray, dtype=bool)
    groups: list[list[int]] = []
    for x in playhead_columns:
        if groups and x - groups[-1][-1] <= 1:
            groups[-1].append(x)
        else:
            groups.append([x])
    playhead_xs: list[int] = []
    for group in groups:
        if len(group) > _UI_PLAYHEAD_MAX_WIDTH_PX:
            continue
        playhead_xs.extend(group)
        playhead_mask[:, group] = True
    mask = colored | dark_row_mask | playhead_mask
    overlays: list[dict[str, Any]] = []
    overlays.extend(_boxes(colored, "colored_overlay", "通道极差≥阈值的彩色高亮/水印"))
    overlays.extend(_boxes(dark_row_mask, "dark_bar", "整行深色占比≥阈值的标题/状态条"))
    overlays.extend(_boxes(playhead_mask, "playhead", "整列近白竖线"))
    return UiProfile(
        mask=mask, overlays=tuple(overlays),
        colored_ratio=float(colored.mean()),
        dark_row_ratio=float(dark_rows.mean()),
        playhead_xs=tuple(playhead_xs),
    )


def white_control_mask(image) -> np.ndarray:
    """白色不透明控件/水印：非白底页上的近白低彩度成块区域（只作"无证据"）。"""
    gray = np.asarray(image.convert("L"), dtype=np.uint8)
    white = np.zeros(gray.shape, dtype=bool)
    if float(np.median(gray)) >= _WHITE_BACKDROP_MAX:
        return white
    rgb = np.asarray(image.convert("RGB"), dtype=np.int16)
    bright = ((rgb.min(axis=2) >= _WHITE_CTRL_MIN_VALUE)
              & ((rgb.max(axis=2) - rgb.min(axis=2)) <= _WHITE_CTRL_MAX_CHROMA))
    count, labels, stats, _centroids = cv2.connectedComponentsWithStats(
        bright.astype(np.uint8), connectivity=8)
    for index in range(1, count):
        if stats[index, cv2.CC_STAT_AREA] >= _WHITE_CTRL_MIN_AREA_PX:
            white[labels == index] = True
    return white


def text_ui_mask(image) -> np.ndarray:
    """号链用的 UI 掩码：彩色且蓝通道不弱于红通道的像素（视频播放头等冷色覆盖）。

    黄高亮底衬下的暗色印刷墨迹会被染色成红通道更高（实测 R−B≈30），不能当"无证据"，
    否则被高亮盖住的号（打上花火 84/103/104）会连同底衬一起被剔掉。
    """
    rgb = np.asarray(image.convert("RGB"), dtype=np.int16)
    spread = rgb.max(axis=2) - rgb.min(axis=2)
    return (spread >= _UI_COLOR_SPREAD_MIN) & (rgb[..., 2] >= rgb[..., 0])


def _column_groups(columns: list[int]) -> list[list[int]]:
    groups: list[list[int]] = []
    for column in columns:
        if groups and column - groups[-1][-1] <= 1:
            groups[-1].append(column)
        else:
            groups.append([column])
    return groups


def _staff_ink_right(ink: np.ndarray, system: Any) -> int:
    """系统谱线行最右墨迹列（中位数）：右端小节线的扫描上界，不用 `measures[-1].x1`。"""
    rows = [int(round(float(line))) for line in system.staffLines or ()
            if 0 <= int(round(float(line))) < ink.shape[0]]
    lasts = [int(np.flatnonzero(ink[row])[-1]) for row in rows if ink[row].any()]
    if lasts:
        return int(np.median(lasts))
    if system.measures:
        return int(round(float(system.measures[-1].x1)))
    return ink.shape[1] - 1


def _staff_run_cover(ink: np.ndarray, system: Any, x: int) -> float:
    """竖线贯穿整组谱表线的程度：最长连续墨迹 run 占 `staffLines[0]..[-1]` 的比例。"""
    top = max(0, int(round(float(system.staffLines[0]))))
    bottom = min(ink.shape[0], int(round(float(system.staffLines[-1]))) + 1)
    column = ink[top:bottom, x]
    best = current = 0
    for value in column:
        current = current + 1 if value else 0
        best = max(best, current)
    return best / max(1, column.size)


def _white_cover(white: np.ndarray, system: Any, x: int, deg: float) -> float:
    """TAB 带里、候选列 ± 搜索窗内的白控件覆盖（遮挡证据）。"""
    top = max(0, int(round(float(system.tabLines[0]))))
    bottom = min(white.shape[0], int(round(float(system.tabLines[-1]))) + 1)
    half = max(1, int(round(_BARLINE_WHITE_SEARCH_DEG * deg)))
    left = max(0, x - half)
    right = min(white.shape[1], x + half + 1)
    region = white[top:bottom, left:right]
    return float(region.mean()) if region.size else 0.0


def barline_closures(image, system: Any, white_mask: np.ndarray | None = None,
                     ink: np.ndarray | None = None) -> tuple[dict[str, Any], ...]:
    """小节线闭合证据：谱表段竖线贯穿、TAB 段被白控件遮挡时，记一条可闭合的竖线。

    只写证据（`x`/三段覆盖/`rightEdge`）；建不建格由 `close_measure_boxes` 决定。
    同一竖线只闭合一次；符干（从第 2 条谱线起）与半透明高亮都不算遮挡证据。
    """
    if not system.staffLines or not system.tabLines or not system.measures:
        return ()
    if ink is None:
        gray = np.asarray(image.convert("L"), dtype=np.uint8)
        ink = gray < adaptive_cut(gray)
    white = white_control_mask(image) if white_mask is None else white_mask
    line_rows = {int(round(float(line))) for line in system.staffLines}
    staff_rows = [row for row in range(int(system.staffLines[0]), int(system.staffLines[-1]) + 1)
                  if row not in line_rows]
    tab_rows = [row for row in range(int(system.tabLines[0]), int(system.tabLines[-1]) + 1)]
    if not staff_rows or not tab_rows:
        return ()
    deg = max(1.0, (float(system.y1) - float(system.y0)) / 4.0)
    right = _staff_ink_right(ink, system)
    x0 = max(0, int(round(float(system.measures[0].x0))))
    x1 = min(ink.shape[1], right + int(round(deg)))
    cover = ink[staff_rows, x0:x1].mean(axis=0)
    columns = [x0 + int(position) for position in np.flatnonzero(cover >= _BARLINE_MIN_STAFF_COVER)]
    closures: list[dict[str, Any]] = []
    for group in _column_groups(columns):
        if len(group) > _BARLINE_MAX_THICKNESS_DEG * deg:
            continue
        x = int(round(sum(group) / len(group)))
        staff_cover = float(ink[staff_rows, x].mean())
        tab_cover = float(ink[tab_rows, x].mean())
        if tab_cover > _BARLINE_TAB_VISIBLE_MAX:
            continue
        white_cover = _white_cover(white, system, x, deg)
        if white_cover < _BARLINE_WHITE_COVER_MIN:
            continue
        if _staff_run_cover(ink, system, x) < _BARLINE_STAFF_RUN_MIN:
            continue
        closures.append({
            "x": x, "staffCover": round(staff_cover, 3), "tabCover": round(tab_cover, 3),
            "whiteCover": round(white_cover, 3),
            "rightEdge": bool(right - x <= _BARLINE_RIGHT_EDGE_TOL_DEG * deg),
            "reason": "staff_only_barline",
        })
    return tuple(closures)


def close_measure_boxes(page, image) -> list[dict[str, Any]]:
    """把右端被白控件遮挡的闭合小节线转成新的 `MeasureBox`（`_assemble_pageset` 前调用）。

    只在"靠近系统右端、且与最后一个小节框之间至少 2 格"时建格；新框 `index=0`，
    由 `page._assemble_pageset` 统一重排全局编号。
    """
    gray = np.asarray(image.convert("L"), dtype=np.uint8)
    ink = gray < adaptive_cut(gray)
    white = white_control_mask(image)
    added: list[dict[str, Any]] = []
    for system in page.systems:
        if not system.measures or not system.staffLines or not system.tabLines:
            continue
        deg = max(1.0, (float(system.y1) - float(system.y0)) / 4.0)
        for closure in barline_closures(image, system, white, ink):
            left = float(system.measures[-1].x1)
            width = float(closure["x"]) - left
            if not closure["rightEdge"] or width < _BARLINE_MIN_NEW_MEASURE_DEG * deg:
                continue
            system.measures.append(MeasureBox(index=0, x0=left, x1=float(closure["x"]), width=width))
            added.append({"page": system.page, "system": system.id, "x0": left,
                          "x1": float(closure["x"]), "width": width})
    return added
