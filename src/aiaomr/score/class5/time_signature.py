"""class-5 视频尺度印刷拍号检测：每小节起点附近的堆叠数字对（分子/分母）。

判据（只用几何 + 已有拍号数字模板，不新增依赖）：
- 把系统带（含拍号在谱表线上方/中间的位置）抹掉谱线行后按列取墨迹 run；
- run 的宽度/高度落在拍号字形带（`skeleton_const.TIMESIG_*`）、且**上下两半都有墨**
  （`split`，拍号数字以中谱线为分界叠放）；
- 上下两半各自用 `skeleton_templates.TIMESIG_DIGITS` 模板分类，**两个数字都要识别**，
  才记为该小节印刷拍号；
- run 左缘必须贴着小节起点（`TIMESIG_BOX_OFFSET_MAX_DEG` 内），否则是梁/和弦等伪字形。

只返回**变化**：调用方给当前生效拍号，页内逐小节比较，只有不同才产出
`(box 序号, 分子, 分母)`（box 域，与读链的 `MeasureRead.index` 一致；到 IR 域的
映射由 `score/assemble/assemble.py` 负责）。class-3 不接线（调用方只对 class-5 页调用）。
"""

from __future__ import annotations

import numpy as np

from ...kernel.contracts import Page, PageSet
from ..locate import skeleton_const as _const
from ..locate import skeleton_printed as _printed
from ..locate import skeleton_templates as _templates

#: 视频尺度门控：只有 class-5 视频截图页（deg≤24）进入，class-3 deg≈35.5 不进入。
TIMESIG_VIDEO_DEG_MAX = 24.0
#: 系统带 y 向上下 pad（拍号数字比谱表略高/略低，沿用骨架头部的 0.7 格）。
TIMESIG_BAND_PAD_DEG = 0.7
#: 拍号 run 左缘距小节起点（box.x0）的最大偏移；更远的是小节内容/梁组，不是拍号。
TIMESIG_BOX_OFFSET_MIN_DEG = -0.2
TIMESIG_BOX_OFFSET_MAX_DEG = 2.0
#: 可用模板数字（GP8 导出图只标定过 2/4；其它分子/分母识别为 None 时不产出变化，
#: 保持读链默认 4/4 期望并如实在报告里说明需要扩模板）。
TIMESIG_DIGITS: tuple[str, ...] = ("2", "4")
#: 允许的拍号：分子 2/4、分母 4（与已标定模板一致；扩模板时同步扩这两个集合）。
TIMESIG_VALID_BEATS = (2, 4)
TIMESIG_VALID_BEAT_TYPES = (4,)


def _system_band(
    region: tuple[np.ndarray, float], system, deg: float
) -> tuple[np.ndarray, int, int, int]:
    """整系统一列墨迹带（抹谱线行）+ 中谱线所在行 + 页坐标原点。"""
    arr, cut = region
    left = min(float(box.x0) for box in system.measures)
    right = max(float(box.x1) for box in system.measures)
    mask, y0, x0 = _printed.band(
        arr, system.y0 - TIMESIG_BAND_PAD_DEG * deg, system.y1 + TIMESIG_BAND_PAD_DEG * deg,
        left, right, cut, system.staffLines,
    )
    middle = int(round(float(system.staffLines[2]))) - y0
    return mask, middle, y0, x0


def _classify_run(sub: np.ndarray, middle: int, deg: float) -> tuple[int, int] | None:
    """一段墨迹列 run → 拍号 `(分子, 分母)`；形状/上下分界/数字识别任一不过都返回 None。"""
    width = sub.shape[1]
    if not (_const.TIMESIG_RUN_MIN_W_DEG * deg <= width <= _const.TIMESIG_RUN_MAX_W_DEG * deg):
        return None
    rows = np.flatnonzero(sub.any(axis=1))
    if rows.size == 0 or int(rows[-1]) - int(rows[0]) + 1 < _const.TIMESIG_MIN_H_DEG * deg:
        return None
    if not (sub[:middle].sum() and sub[middle + 1:].sum()):
        return None
    top = _printed.trim(sub[:middle])
    bottom = _printed.trim(sub[middle + 1:])
    if top is None or bottom is None:
        return None
    beats = _printed.digit(top, _templates.TIMESIG_DIGITS, _const.TIMESIG_DIGIT_ACCEPT)
    beat_type = _printed.digit(bottom, _templates.TIMESIG_DIGITS, _const.TIMESIG_DIGIT_ACCEPT)
    if beats is None or beat_type is None:
        return None
    if int(beats) not in TIMESIG_VALID_BEATS or int(beat_type) not in TIMESIG_VALID_BEAT_TYPES:
        return None
    return int(beats), int(beat_type)


def _system_runs(
    region: tuple[np.ndarray, float], system, deg: float
) -> list[tuple[float, tuple[int, int]]]:
    """系统内所有"像拍号"的 run：`(页坐标左缘, (分子, 分母))`，按 x 升序。"""
    mask, middle, _y0, x0 = _system_band(region, system, deg)
    found = []
    for run in _printed.runs(mask):
        signature = _classify_run(mask[:, run[0]: run[1] + 1], middle, deg)
        if signature is not None:
            found.append((float(run[0] + x0), signature))
    found.sort()
    return found


def _box_signatures(
    runs: list[tuple[float, tuple[int, int]]], system, deg: float
) -> dict[int, tuple[int, int]]:
    """按小节起点归属拍号 run：每个 box 只收左缘落在 `box.x0` 附近的第一个 run。"""
    mapping: dict[int, tuple[int, int]] = {}
    for left, signature in runs:
        for box in system.measures:
            offset = left - float(box.x0)
            if (TIMESIG_BOX_OFFSET_MIN_DEG * deg <= offset
                    <= TIMESIG_BOX_OFFSET_MAX_DEG * deg):
                mapping.setdefault(int(box.index), signature)
                break
    return mapping


def detect_page_time_signatures(
    region: tuple[np.ndarray, float], page: Page, current: tuple[int, int] | None
) -> tuple[list[tuple[int, int, int]], tuple[int, int] | None]:
    """一页的拍号变化：`(box 序号, 分子, 分母)` 列表 + 页末生效拍号（供跨页续接）。"""
    if page.deg <= 0 or page.deg > TIMESIG_VIDEO_DEG_MAX:
        return [], current
    changes: list[tuple[int, int, int]] = []
    for system in page.systems:
        runs = _system_runs(region, system, page.deg)
        signatures = _box_signatures(runs, system, page.deg)
        for box in system.measures:
            signature = signatures.get(int(box.index))
            if signature is None or signature == current:
                continue
            changes.append((int(box.index), signature[0], signature[1]))
            current = signature
    return changes, current


def detect_time_signatures(
    pageset: PageSet, regions: dict[int, tuple[np.ndarray, float]],
    initial: tuple[int, int] | None,
) -> list[tuple[int, int, int]]:
    """整份 pageset 的拍号变化（box 域）；`initial` 是第 1 小节已生效的拍号。"""
    changes: list[tuple[int, int, int]] = []
    current = initial
    for page_number, page in enumerate(pageset.pages, start=1):
        region = regions.get(page_number)
        if region is None:
            continue
        page_changes, current = detect_page_time_signatures(region, page, current)
        changes.extend(page_changes)
    return changes
