"""class-5 播放器截图的输入净化：UI 掩码（只作"无证据"）+ 小节线闭合证据（C1）。

红线：不改谱面像素、不生成式擦 UI；被不透明控件挡住的 TAB 段只用谱表段竖线推断小节线，
并留证据；判不出就不判。UI 掩码不进入 class-3 路径（`stage_locate` 只在 class 5 调用）。
"""

from __future__ import annotations

from dataclasses import dataclass, field
from typing import Any

import cv2
import numpy as np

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
#: 小节线闭合：谱表段竖线墨迹占比、最大线宽（格）、TAB 段可见上限、UI 掩码在 TAB 段占比。
_BARLINE_MIN_STAFF_COVER = 0.75
_BARLINE_MAX_THICKNESS_DEG = 0.40
_BARLINE_TAB_VISIBLE_MAX = 0.30
_BARLINE_MASK_COVER_MIN = 0.45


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


def _column_groups(columns: list[int]) -> list[list[int]]:
    groups: list[list[int]] = []
    for column in columns:
        if groups and column - groups[-1][-1] <= 1:
            groups[-1].append(column)
        else:
            groups.append([column])
    return groups


def barline_closures(image, system: Any, mask: np.ndarray) -> tuple[dict[str, Any], ...]:
    """小节线闭合：谱表段竖线可见、TAB 段被 UI 掩码遮挡时，允许用谱表段闭合一条小节线。

    返回每条被闭合的竖线证据（x、谱表/TAB 覆盖、掩码占比）；同一竖线只闭合一次。
    """
    if not system.staffLines or not system.tabLines:
        return ()
    gray = np.asarray(image.convert("L"), dtype=np.uint8)
    cut = adaptive_cut(gray)
    ink = gray < cut
    line_rows = {int(round(float(line))) for line in system.staffLines}
    staff_rows = [row for row in range(int(system.staffLines[0]), int(system.staffLines[-1]) + 1)
                  if row not in line_rows]
    tab_rows = [row for row in range(int(system.tabLines[0]), int(system.tabLines[-1]) + 1)]
    if not staff_rows or not tab_rows:
        return ()
    x0 = max(0, int(round(float(system.measures[0].x0))))
    x1 = min(gray.shape[1], int(round(float(system.measures[-1].x1))))
    deg = max(1.0, (float(system.y1) - float(system.y0)) / 4.0)
    columns: list[int] = []
    for x in range(x0, x1):
        cover = float(ink[staff_rows, x].mean())
        if cover >= _BARLINE_MIN_STAFF_COVER:
            columns.append(x)
    closures: list[dict[str, Any]] = []
    for group in _column_groups(columns):
        if len(group) > _BARLINE_MAX_THICKNESS_DEG * deg:
            continue
        x = int(round(sum(group) / len(group)))
        staff_cover = float(ink[staff_rows, x].mean())
        tab_cover = float(ink[tab_rows, x].mean())
        if tab_cover > _BARLINE_TAB_VISIBLE_MAX:
            continue
        masked = float(mask[np.ix_(tab_rows, group)].mean()) if mask.any() else 0.0
        if masked < _BARLINE_MASK_COVER_MIN:
            continue
        closures.append({
            "x": x, "staffCover": round(staff_cover, 3),
            "tabCover": round(tab_cover, 3), "masked": round(masked, 3),
            "reason": "staff_only_barline",
        })
    return tuple(closures)
