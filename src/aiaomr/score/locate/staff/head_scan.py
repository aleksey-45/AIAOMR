"""符头候选的模板扫描：ROI 切块、多模板滑动、形状/线间网格闸门与去重（R-12）。

搜索带仍是谱线上下各 2.5 格；带外的加线音符由"加线感知动态带"补扫：先检测谱线外的
短横加线，再只在每根加线附近的局部条带里用同一套模板/形状/网格/去重口径再扫一遍。
没有加线的系统行为与只有基础带时完全一致。
"""

from __future__ import annotations

from collections.abc import Sequence
from dataclasses import dataclass

import cv2
import numpy as np

from ....kernel.contracts import System
from .head_templates import (
    BAND_PAD_DEG,
    DEDUP_EPS_DEG,
    GRID_TOL_HALF,
    LEDGER_SCAN_PAD_X_DEG,
    LEDGER_SCAN_PAD_Y_DEG,
    NMS_DX_DEG,
    ONSET_STACK_DX_DEG,
    ONSET_STACK_DY_DEG,
    PATCH_INK_LEVEL,
    PATCH_MAX_INK,
    PATCH_MIN_INK,
    PATCH_MIN_SPAN,
)
from .lines import find_ledger_lines
from .raster import ink

#: 响应图像素数低于它的（加线带的小 ROI）走整图 dilate：稀疏路径的固定开销划不来。
_LOCAL_MAXIMA_SPARSE_MIN_PIXELS = 200_000


@dataclass
class Band:
    """一次模板扫描的区域（整条基础带，或一根加线附近的局部条带）。

    `x0`/`y0` 是这块 ROI 在整页图像里的左上角；`ink`/`dark` 是 ROI 内的墨迹强度与
    二值墨迹。`centre_y`/`pad_y` 只有加线条带才有：候选中心离线超过 `pad_y` 就弃。
    """

    x0: int
    y0: int
    ink: np.ndarray
    dark: np.ndarray
    centre_y: float | None = None
    pad_y: float = 0.0


@dataclass
class Candidate:
    """模板扫描报出来的一个候选（同一位置会有多个模板、多种尺寸）。"""

    x: float
    y: float
    template_width: int
    template_height: int
    filled: bool
    score: float
    band: int


@dataclass
class Accepted:
    """通过形状校验、进入去重阶段的一个位置。"""

    x: float
    y: float
    step: int
    score: float
    filled_score: float
    hollow_score: float
    band: int


def band_index(system: System, deg: float, shape: tuple[int, int]) -> tuple[int, int, int, int]:
    """搜索带的四个边界：y 为谱线上下各 2.5 格，x 为谱号区右界到最后一个 MeasureBox 右界。"""
    lines = [float(line) for line in system.staffLines]
    height, width = shape
    y0 = max(0, int(np.floor(lines[0] - BAND_PAD_DEG * deg)))
    y1 = min(height, int(np.ceil(lines[-1] + BAND_PAD_DEG * deg)) + 1)
    x0 = max(system.headerX1, min(box.x0 for box in system.measures))
    x1 = max(box.x1 for box in system.measures)
    x0 = max(0, int(np.floor(x0)))
    x1 = min(width, int(np.ceil(x1)) + 1)
    return y0, y1, x0, x1


def local_maxima(response: np.ndarray, window: int, floor: float) -> np.ndarray:
    """响应图里高于下限的局部极大（返回 (x, y, score) 三列，x/y 是模板左上角）。

    两条路径逐元素等价（窗口偏移同 cv2.dilate 默认锚点 `window // 2`；越界按 -inf，
    同 morphology 默认边界）：大响应图（基带）只对高于下限的少数像素求窗口最大值，
    小响应图（加线带）仍用整图 dilate——稀疏路径的固定开销在小图上划不来。
    """
    if response.size < _LOCAL_MAXIMA_SPARSE_MIN_PIXELS:
        return _local_maxima_dense(response, window, floor)
    return _local_maxima_sparse(response, window, floor)


def _local_maxima_dense(
    response: np.ndarray, window: int, floor: float
) -> np.ndarray:
    """整图 dilate + 全图 mask（旧实现；小 ROI 上更快）。"""
    kernel = np.ones((window, window), np.float32)
    dilated = cv2.dilate(response, kernel)
    mask = (response >= dilated - 1e-6) & (response >= floor)
    ys, xs = np.nonzero(mask)
    if len(xs) == 0:
        return np.empty((0, 3), np.float32)
    return np.column_stack((xs, ys, response[ys, xs])).astype(np.float32)


def _local_maxima_sparse(
    response: np.ndarray, window: int, floor: float
) -> np.ndarray:
    """只对高于下限的像素求窗口最大值（真实基带响应图里这类像素约 200/模板）。"""
    mask = cv2.threshold(response, floor, 255, cv2.THRESH_BINARY)[1]
    points = cv2.findNonZero(mask)
    if points is None:
        return np.empty((0, 3), np.float32)
    points = points.reshape(-1, 2)
    xs = points[:, 0].astype(np.intp)
    ys = points[:, 1].astype(np.intp)
    low = window // 2
    high = window - 1 - low
    height, width = response.shape
    values = response[ys, xs].astype(np.float32)
    best = np.empty(values.shape, np.float32)
    interior = (ys >= low) & (ys + high < height) & (xs >= low) & (xs + high < width)
    if interior.any():
        rows = ys[interior]
        cols = xs[interior]
        patch = np.empty((rows.size, window, window), np.float32)
        for dy in range(window):
            for dx in range(window):
                patch[:, dy, dx] = response[rows + dy - low, cols + dx - low]
        best[interior] = patch.max(axis=(1, 2))
    if (~interior).any():
        padded = np.pad(response, ((low, high), (low, high)),
                        mode="constant", constant_values=-np.inf)
        edge_rows = ys[~interior]
        edge_cols = xs[~interior]
        edge_best = np.full(edge_rows.shape, -np.inf, np.float32)
        for dy in range(window):
            for dx in range(window):
                np.maximum(edge_best, padded[edge_rows + dy, edge_cols + dx],
                           out=edge_best)
        best[~interior] = edge_best
    keep = values >= best - 1e-6
    if not keep.any():
        return np.empty((0, 3), np.float32)
    return np.column_stack((xs[keep], ys[keep], values[keep])).astype(np.float32)


def scan_band(
    scan_region: Band,
    templates: list[tuple[bool, np.ndarray, float]],
    window: int,
    band: int,
) -> list[Candidate]:
    """在一块 ROI 上跑全部模板，返回整页图像坐标下的候选。

    每个模板自带 NCC 下限（刻印空心字形是解析近似，单列一档）。加线条带额外按
    "候选中心离线不超过 `pad_y`"过滤：二次扫描只补加线附近的符头。
    """
    candidates: list[Candidate] = []
    for filled, template, floor in templates:
        template_height, template_width = template.shape
        if template_height >= scan_region.ink.shape[0] or template_width >= scan_region.ink.shape[1]:
            continue
        response = cv2.matchTemplate(scan_region.ink, template, cv2.TM_CCOEFF_NORMED)
        peaks = local_maxima(response, window, floor)
        if len(peaks) == 0:
            continue
        centres_x = peaks[:, 0] + (template_width - 1) / 2.0 + scan_region.x0
        centres_y = peaks[:, 1] + (template_height - 1) / 2.0 + scan_region.y0
        for index in range(len(peaks)):
            centre_y = float(centres_y[index])
            if (
                scan_region.centre_y is not None
                and abs(centre_y - scan_region.centre_y) > scan_region.pad_y
            ):
                continue
            candidates.append(
                Candidate(
                    x=float(centres_x[index]),
                    y=centre_y,
                    template_width=template_width,
                    template_height=template_height,
                    filled=filled,
                    score=float(peaks[index, 2]),
                    band=band,
                )
            )
    return candidates


def ledger_bands(
    arr: np.ndarray,
    system: System,
    deg: float,
    cut: float,
    x0: int,
    x1: int,
    max_template_height: int,
) -> list[Band]:
    """检测谱线外短横加线，为每根加线切一块局部扫描条带（R-12 加线感知动态带）。

    没有加线的系统返回空：调用方只有基础带，行为与旧实现完全一致。
    """
    tab_top = min(float(line) for line in system.tabLines) if system.tabLines else None
    ledger_lines = find_ledger_lines(
        arr,
        [float(line) for line in system.staffLines],
        deg,
        x0,
        x1,
        cut=cut,
        tab_top=tab_top,
    )
    if not ledger_lines:
        return []
    height, width = arr.shape
    # 条带 ROI 的 y 半高 = 候选中心允许的离线距离 + 最大模板半高（模板要完整放得进 ROI）。
    half_height = LEDGER_SCAN_PAD_Y_DEG * deg + max_template_height / 2.0
    pad_x = LEDGER_SCAN_PAD_X_DEG * deg
    bands: list[Band] = []
    for line in ledger_lines:
        left = max(0, int(np.floor(line.x0 - pad_x)))
        right = min(width, int(np.ceil(line.x1 + pad_x)) + 1)
        top = max(0, int(np.floor(line.y - half_height)))
        bottom = min(height, int(np.ceil(line.y + half_height)) + 1)
        if right <= left or bottom <= top:
            continue
        bands.append(
            Band(
                x0=left,
                y0=top,
                ink=ink(arr[top:bottom, left:right]),
                dark=arr[top:bottom, left:right] < cut,
                centre_y=line.y,
                pad_y=LEDGER_SCAN_PAD_Y_DEG * deg,
            )
        )
    return bands


def patch_shape_ok(
    ink_patch: np.ndarray, x0: int, y0: int, width: int, height: int
) -> bool:
    """模板窗口内的形状校验：墨量占比与外接框占比都要落在符头该有的区间里。"""
    if x0 < 0 or y0 < 0 or y0 + height > ink_patch.shape[0] or x0 + width > ink_patch.shape[1]:
        return False
    patch = ink_patch[y0 : y0 + height, x0 : x0 + width] > PATCH_INK_LEVEL
    if patch.size == 0:
        return False
    ink_fraction = float(patch.mean())
    if not (PATCH_MIN_INK <= ink_fraction <= PATCH_MAX_INK):
        return False
    height_fraction = float(patch.any(axis=1).mean())
    width_fraction = float(patch.any(axis=0).mean())
    return height_fraction >= PATCH_MIN_SPAN and width_fraction >= PATCH_MIN_SPAN


def grid_step(y: float, bottom: float, deg: float) -> int | None:
    """最近的线/间位置（步数，最下线为 0）；偏差 > 0.25 半格返回 None（SP-02）。"""
    half = deg / 2.0
    steps = (bottom - y) / half
    nearest = int(steps + 0.5) if steps >= 0 else -int(-steps + 0.5)
    if abs(steps - nearest) > GRID_TOL_HALF:
        return None
    return nearest


def accept_candidates(
    candidates: Sequence[Candidate],
    bands: Sequence[Band],
    bottom: float,
    deg: float,
    stack_aware: bool = False,
) -> list[Accepted]:
    """候选 → 形状校验 → 线/间网格 → 去重，返回通过全部闸门的位置。

    同一批候选（基础带自己，或全部加线条带一起）走同一套 NMS 口径；
    基础带与加线条带是两批、分别过闸，之后按 (x, y) 合并。
    `stack_aware=True` 时去重改 (x,y) 双条件（同 x 但纵向错开 >0.4 格不算重复，
    和弦/八度不被吃掉）；全局 `find_noteheads` 与窄窗二次扫描都传它。
    `stack_aware=False` 保留旧的 0.8 格 x 去重口径（仅兼容旧调用/对照测试）。
    """
    accepted: list[Accepted] = []
    for candidate in sorted(candidates, key=lambda item: -item.score):
        region = bands[candidate.band]
        patch_x = int(round(candidate.x - (candidate.template_width - 1) / 2.0)) - region.x0
        patch_y = int(round(candidate.y - (candidate.template_height - 1) / 2.0)) - region.y0
        if not patch_shape_ok(
            region.ink, patch_x, patch_y, candidate.template_width, candidate.template_height
        ):
            continue
        duplicate = None
        for entry in accepted:
            if stack_aware:
                if (
                    abs(entry.x - candidate.x) <= ONSET_STACK_DX_DEG * deg
                    and abs(entry.y - candidate.y) <= ONSET_STACK_DY_DEG * deg
                ):
                    duplicate = entry
                    break
            elif abs(entry.x - candidate.x) <= NMS_DX_DEG * deg:
                duplicate = entry
                break
        if duplicate is not None:
            if candidate.filled:
                duplicate.filled_score = max(duplicate.filled_score, candidate.score)
            else:
                duplicate.hollow_score = max(duplicate.hollow_score, candidate.score)
            continue
        step = grid_step(candidate.y, bottom, deg)
        if step is None:
            continue
        accepted.append(
            Accepted(
                x=candidate.x,
                y=candidate.y,
                step=step,
                score=candidate.score,
                filled_score=candidate.score if candidate.filled else 0.0,
                hollow_score=0.0 if candidate.filled else candidate.score,
                band=candidate.band,
            )
        )
    return accepted


def merge_ledger_heads(
    accepted: list[Accepted], extra: Sequence[Accepted], deg: float
) -> None:
    """把加线条带的扫描结果并进基础带结果（R-12）。

    两次扫描的同一位置候选按 (x, y) 去重并取最高分；x 方向 NMS 的口径不变，所以同 x
    不同 y 的叠置（和弦、加线高音）各自保留，不会被基础带的候选吃掉。
    """
    for entry in extra:
        duplicate = next(
            (
                base
                for base in accepted
                if abs(base.x - entry.x) <= DEDUP_EPS_DEG * deg
                and abs(base.y - entry.y) <= DEDUP_EPS_DEG * deg
            ),
            None,
        )
        if duplicate is None:
            accepted.append(entry)
            continue
        duplicate.filled_score = max(duplicate.filled_score, entry.filled_score)
        duplicate.hollow_score = max(duplicate.hollow_score, entry.hollow_score)
