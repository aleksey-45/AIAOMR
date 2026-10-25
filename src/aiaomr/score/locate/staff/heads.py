"""五线谱带里的符头候选：多尺度/多角度解析椭圆模板的滑动归一化互相关（R-12）。

只做几何（SP-06）：输出位置、外接框尺寸、实心/空心、模板分，**不输出**音高/时值/谱号语义。
核心做法照 R-12：**模板扫描，不是"先分割再分类"**——把解析几何生成的椭圆/椭圆环在整条
谱带上滑动（`cv2.matchTemplate` + `TM_CCOEFF_NORMED`），直接从响应里取候选；候选再过
线/间网格、形状/尺寸与 x 方向去重三道闸。模板不依赖任何字体文件，阈值一律以格（deg）表达。

基础搜索带仍是谱线上下各 2.5 格；带外的加线音符靠"加线感知动态带"补：先检测谱线外的
短横加线（`lines.py::find_ledger_lines`），再只在每根加线附近的局部条带里用同一套模板/
形状校验/线间网格/去重口径再扫一遍。没有加线的系统行为与只有基础带时完全一致。
"""

from __future__ import annotations

from collections.abc import Sequence
from dataclasses import dataclass

import cv2
import numpy as np

from ....kernel.contracts import System
from ..preprocess import adaptive_cut
from .lines import find_ledger_lines

# ---- §5.2 登记的固定常量（改这些先改规格）-------------------------------------
# 搜索带：五条谱线上下各外拓 2.5 格（R-12）。
_BAND_PAD_DEG = 2.5
# 模板生成：宽 0.5/0.55/0.6 × 2 格、高 0.4/0.45/0.5 × 2 格、四个倾角（R-12、§5.2）。
_HEAD_WIDTH_SCALES = (0.5, 0.55, 0.6)
_HEAD_HEIGHT_SCALES = (0.4, 0.45, 0.5)
_HEAD_ANGLES_DEG = (-25.0, -15.0, -5.0, 0.0)
# 候选外接框尺寸范围：宽 0.7–1.6 格、高 0.5–1.6 格（§5.2）。
_HEAD_MIN_WIDTH_DEG = 0.7
_HEAD_MAX_WIDTH_DEG = 1.6
_HEAD_MIN_HEIGHT_DEG = 0.5
_HEAD_MAX_HEIGHT_DEG = 1.6
# 线/间位置容差：0.25 半格，半格 = deg/2（SP-02）。
_GRID_TOL_HALF = 0.25
# 模板分下限 0.70，低于即弃（§5.2；空心符头在 0.65 附近，见任务报告）。
_NCC_MIN = 0.70
# x 方向去重间距 0.8 格（§5.2）。
_NMS_DX_DEG = 0.8
# 窄窗二次扫描（R-20 缺口补扫）的 (x,y) 双条件去重：全局 x-NMS 会把同 x 上下叠置的
# 符头（和弦/八度）当成重复吃掉；窄窗内必须 |Δx| 与 |Δy| 都 ≤0.4 格才算同一位置。
# 只用于 `find_noteheads_in_window(stack_aware=True)`，基础带口径不动。
_ONSET_STACK_DX_DEG = 0.4
_ONSET_STACK_DY_DEG = 0.4
# R-20 补充 anchor 窗口里"邻头贴连"的宽度例外：密集 32 分音符处相邻符头互相贴连，
# `_measure_head` 量出的宽度被邻头撑大；允许超过常规验收上界（实心 1.6 / 空心 2.1 格）但
# 最多到 3.0 格：位置保留、宽度截到验收上界。只用于
# `find_noteheads_in_window(merged_aware=True)`；高度/NCC/形状/网格/实心空心/rest-first
# exclude 全部不变。
_ONSET_MERGED_WIDTH_MAX_DEG = 3.0
# 加线感知动态带（R-12）：每根加线只取 x 向 ±1.0 格、候选中心 y 向 ±0.8 格的局部条带
# 二次扫描（§5.2 待登记；条带的 ROI 另外加上模板半高，保证模板放得下）。
_LEDGER_SCAN_PAD_X_DEG = 1.0
_LEDGER_SCAN_PAD_Y_DEG = 0.8
# 基础带与加线条带两批扫描结果按 (x, y) 合并时判"同一位置"的容差：同一位置的候选
# 理论上坐标一致，只留浮点/取整余量；不改变 x 方向 NMS 的 0.8 格口径。
_DEDUP_EPS_DEG = 0.05

# ---- 实现用的形状常量（比例，不是像素偏移）------------------------------------
# 空心符头的环宽：真图描边约 4 px，deg = 17 时约 0.24 格。
_HEAD_RING_DEG = 0.24
# 空心字形两族（gallery 刻印实测，§5.2 待登记）：都是"外椭圆墨 − 内椭圆白"的整窗字形，
# 所以仍然走模板扫描（R-12 禁止先分割再分类）：
# - whole（全音符）：宽 1.66–1.72 格、高 0.98–1.01，内孔 0.72×0.76 格（环很薄、左右壁厚、
#   几乎不倾），是现有空心最大宽 1.2 格装不下的那种；
# - minim（二分音符）：宽 1.18–1.32 格、高 0.88–0.92，内孔 1.02×0.46 格、倾角 −32°..−24°
#   （透镜孔），环厚约 0.12 格。
_HOLLOW_WHOLE_SHAPES_DEG = ((1.60, 0.98), (1.72, 1.00))  # (宽, 高)
_HOLLOW_WHOLE_HOLE_DEG = (0.72, 0.76)
_HOLLOW_WHOLE_ANGLES_DEG = (-4.0, 0.0, 4.0)
_HOLLOW_MINIM_SHAPES_DEG = ((1.26, 0.88), (1.32, 0.92))
_HOLLOW_MINIM_HOLE_DEG = (1.02, 0.46)
_HOLLOW_MINIM_ANGLES_DEG = (-32.0, -28.0, -24.0)
# 二分音符落在谱线/加线上时，线从空心字形中间穿过（真图 bar 37 的附点二分音符就压在加线上）；
# 这种形态模板里要带上那条横线，否则整窗 NCC 被线拉低。线厚 0.06 格（600dpi 实测 2–3 px）。
_HOLLOW_ONLINE_LINE_DEG = 0.06
# 空心模板分下限：透镜孔字形是解析近似（真图实测最高约 0.67、实心符头只有 0.25），
# 单独一档；实心模板与原有空心环模板仍用 `_NCC_MIN`。
_HOLLOW_NCC_MIN = 0.65
# 空心候选的测量窗与"横线"判据用 1.9 格（whole 实测 1.66–1.72 格；实心仍是 1.6 格）。
_HOLLOW_MAX_WIDTH_DEG = 1.9
# 空心候选的宽度验收上限：2.1 格。真图里附点/符干/临时记号紧贴空心字形，_measure_head 量的
# 列跨度会把它们一起算进去（bar 37 的附点二分、bar 78 带升号的高音实测 69–70 px ≈ 1.95 格）。
_HOLLOW_ACCEPT_WIDTH_DEG = 2.1
# 实心/空心的最高分差小于这个比例时判不准：filled=None，位置照留（不猜）。
_HEAD_FILL_MARGIN = 0.02
# 峰值的局部极大窗口：比相邻符头的最小间距小、比同一符头的模板抖动大。
_HEAD_PEAK_WIN_DEG = 0.35
# 模板窗口内的形状校验（R-12 的"尺寸、形状校验"）：
# 墨量占比太高是休止横条/粗横梁，太低是谱线/空白；墨迹外接框太扁太窄是符干/横梁。
_PATCH_MIN_INK = 0.30
_PATCH_MAX_INK = 0.88
_PATCH_MIN_SPAN = 0.60
# 二值化"有墨"的灰度线：模板与符头都是深色，取墨迹强度的一半。
_PATCH_INK_LEVEL = 0.5


@dataclass(frozen=True)
class NoteHead:
    """一个符头候选：中心坐标与外接框尺寸（与传入 `arr` 同一坐标系，像素）。

    `filled` 为 True/False 表示实心/空心；两种模板的最高分分不开时为 None（位置照留）。
    `score` 是归一化互相关分。
    """

    x: float
    y: float
    width: float
    height: float
    filled: bool | None
    score: float


@dataclass
class _Band:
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
class _Candidate:
    """模板扫描报出来的一个候选（同一位置会有多个模板、多种尺寸）。"""

    x: float
    y: float
    template_width: int
    template_height: int
    filled: bool
    score: float
    band: int


@dataclass
class _Accepted:
    """通过形状校验、进入去重阶段的一个位置。"""

    x: float
    y: float
    step: int
    score: float
    filled_score: float
    hollow_score: float
    band: int


def _ink(arr: np.ndarray) -> np.ndarray:
    """灰度 → 墨迹强度（0 = 白纸，1 = 纯黑）；不二值化，保留抗锯齿与灰谱线。"""
    return (255.0 - arr.astype(np.float32)) / 255.0


def _ellipse_template(
    width: float,
    height: float,
    angle: float,
    ring: float | None = None,
    hole: tuple[float, float] | None = None,
) -> np.ndarray:
    """解析几何生成模板：实心椭圆（`ring`/`hole` 都为空）、椭圆环（`ring` = 环宽，像素）
    或"实心椭圆挖椭圆孔"（`hole` = 内孔宽高，像素；空心字形 whole/minim 用这种）。

    `width`/`height` 是椭圆的长短轴；画布按旋转后的外接框取，保证椭圆不被裁掉。
    """
    theta = np.deg2rad(angle)
    cos, sin = float(np.cos(theta)), float(np.sin(theta))
    a, b = width / 2.0, height / 2.0
    bbox_w = 2.0 * np.sqrt((a * cos) ** 2 + (b * sin) ** 2)
    bbox_h = 2.0 * np.sqrt((a * sin) ** 2 + (b * cos) ** 2)
    canvas_w = max(3, int(np.ceil(bbox_w)) + 2)
    canvas_h = max(3, int(np.ceil(bbox_h)) + 2)
    canvas = np.zeros((canvas_h, canvas_w), np.float32)
    # OpenCV 的 ellipse 只收整数坐标；用 shift 做亚像素，避免 1 px 的量化抖动。
    shift = 4
    scale = 1 << shift
    center = (
        int(round((canvas_w - 1) / 2.0 * scale)),
        int(round((canvas_h - 1) / 2.0 * scale)),
    )
    axes = (max(scale, int(round(a * scale))), max(scale, int(round(b * scale))))
    cv2.ellipse(canvas, center, axes, angle, 0, 360, 1.0, -1, cv2.LINE_AA, shift)
    if ring is not None:
        inset = max(1, int(round(ring))) * scale
        inner = (max(scale, axes[0] - inset), max(scale, axes[1] - inset))
        cv2.ellipse(canvas, center, inner, angle, 0, 360, 0.0, -1, cv2.LINE_AA, shift)
    if hole is not None:
        hole_w, hole_h = hole
        inner = (
            max(scale, int(round(hole_w / 2.0 * scale))),
            max(scale, int(round(hole_h / 2.0 * scale))),
        )
        cv2.ellipse(canvas, center, inner, angle, 0, 360, 0.0, -1, cv2.LINE_AA, shift)
    return canvas


def _templates(deg: float) -> list[tuple[bool, np.ndarray, float]]:
    """全部模板：`(实心?, 模板, 该模板的 NCC 下限)`。

    - 实心：三个宽 × 三个高 × 四个倾角（原口径，不改）；
    - 空心：原有椭圆环（三个宽 × 三个高 × 四个倾角）+ 两族刻印字形（whole 宽薄环 /
      minim 透镜孔），后两族是解析近似、用单独一档分下限。
    """
    ring = _HEAD_RING_DEG * deg
    result: list[tuple[bool, np.ndarray, float]] = []
    for filled in (True, False):
        for width_scale in _HEAD_WIDTH_SCALES:
            for height_scale in _HEAD_HEIGHT_SCALES:
                width = width_scale * 2.0 * deg
                height = height_scale * 2.0 * deg
                for angle in _HEAD_ANGLES_DEG:
                    template = _ellipse_template(
                        width, height, angle, None if filled else ring
                    )
                    result.append((filled, template, _NCC_MIN))
    whole_hole = (_HOLLOW_WHOLE_HOLE_DEG[0] * deg, _HOLLOW_WHOLE_HOLE_DEG[1] * deg)
    for width_deg, height_deg in _HOLLOW_WHOLE_SHAPES_DEG:
        for angle in _HOLLOW_WHOLE_ANGLES_DEG:
            template = _ellipse_template(
                width_deg * deg, height_deg * deg, angle, hole=whole_hole
            )
            result.append((False, template, _HOLLOW_NCC_MIN))
    minim_hole = (_HOLLOW_MINIM_HOLE_DEG[0] * deg, _HOLLOW_MINIM_HOLE_DEG[1] * deg)
    line_rows = max(1, int(round(_HOLLOW_ONLINE_LINE_DEG * deg)))
    for width_deg, height_deg in _HOLLOW_MINIM_SHAPES_DEG:
        for angle in _HOLLOW_MINIM_ANGLES_DEG:
            template = _ellipse_template(
                width_deg * deg, height_deg * deg, angle, hole=minim_hole
            )
            result.append((False, template, _HOLLOW_NCC_MIN))
            # 落在谱线/加线上的二分音符：线从字形中间穿过，模板里也带上这条横线。
            on_line = template.copy()
            centre_row = int(round((on_line.shape[0] - 1) / 2.0))
            half = line_rows // 2
            on_line[max(0, centre_row - half) : centre_row - half + line_rows, :] = 1.0
            result.append((False, on_line, _HOLLOW_NCC_MIN))
    return result


def _band_index(system: System, deg: float, shape: tuple[int, int]) -> tuple[int, int, int, int]:
    """搜索带的四个边界：y 为谱线上下各 2.5 格，x 为谱号区右界到最后一个 MeasureBox 右界。"""
    lines = [float(line) for line in system.staffLines]
    height, width = shape
    y0 = max(0, int(np.floor(lines[0] - _BAND_PAD_DEG * deg)))
    y1 = min(height, int(np.ceil(lines[-1] + _BAND_PAD_DEG * deg)) + 1)
    x0 = max(system.headerX1, min(box.x0 for box in system.measures))
    x1 = max(box.x1 for box in system.measures)
    x0 = max(0, int(np.floor(x0)))
    x1 = min(width, int(np.ceil(x1)) + 1)
    return y0, y1, x0, x1


def _local_maxima(response: np.ndarray, window: int, floor: float) -> np.ndarray:
    """响应图里高于下限的局部极大（返回 (x, y, score) 三列，x/y 是模板左上角）。"""
    kernel = np.ones((window, window), np.float32)
    dilated = cv2.dilate(response, kernel)
    mask = (response >= dilated - 1e-6) & (response >= floor)
    ys, xs = np.nonzero(mask)
    if len(xs) == 0:
        return np.empty((0, 3), np.float32)
    return np.column_stack((xs, ys, response[ys, xs])).astype(np.float32)


def _scan_band(
    band: _Band,
    templates: list[tuple[bool, np.ndarray, float]],
    window: int,
    band_index: int,
) -> list[_Candidate]:
    """在一块 ROI 上跑全部模板，返回整页图像坐标下的候选。

    每个模板自带 NCC 下限（刻印空心字形是解析近似，单列一档）。加线条带额外按
    "候选中心离线不超过 `pad_y`"过滤：二次扫描只补加线附近的符头，不会因为条带
    ROI 比条带宽而把远处的内容扫进来。
    """
    candidates: list[_Candidate] = []
    for filled, template, floor in templates:
        template_height, template_width = template.shape
        if template_height >= band.ink.shape[0] or template_width >= band.ink.shape[1]:
            continue
        response = cv2.matchTemplate(band.ink, template, cv2.TM_CCOEFF_NORMED)
        peaks = _local_maxima(response, window, floor)
        if len(peaks) == 0:
            continue
        centres_x = peaks[:, 0] + (template_width - 1) / 2.0 + band.x0
        centres_y = peaks[:, 1] + (template_height - 1) / 2.0 + band.y0
        for index in range(len(peaks)):
            centre_y = float(centres_y[index])
            if band.centre_y is not None and abs(centre_y - band.centre_y) > band.pad_y:
                continue
            candidates.append(
                _Candidate(
                    x=float(centres_x[index]),
                    y=centre_y,
                    template_width=template_width,
                    template_height=template_height,
                    filled=filled,
                    score=float(peaks[index, 2]),
                    band=band_index,
                )
            )
    return candidates


def _ledger_bands(
    arr: np.ndarray,
    system: System,
    deg: float,
    cut: float,
    x0: int,
    x1: int,
    max_template_height: int,
) -> list[_Band]:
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
    half_height = _LEDGER_SCAN_PAD_Y_DEG * deg + max_template_height / 2.0
    pad_x = _LEDGER_SCAN_PAD_X_DEG * deg
    bands: list[_Band] = []
    for line in ledger_lines:
        left = max(0, int(np.floor(line.x0 - pad_x)))
        right = min(width, int(np.ceil(line.x1 + pad_x)) + 1)
        top = max(0, int(np.floor(line.y - half_height)))
        bottom = min(height, int(np.ceil(line.y + half_height)) + 1)
        if right <= left or bottom <= top:
            continue
        bands.append(
            _Band(
                x0=left,
                y0=top,
                ink=_ink(arr[top:bottom, left:right]),
                dark=arr[top:bottom, left:right] < cut,
                centre_y=line.y,
                pad_y=_LEDGER_SCAN_PAD_Y_DEG * deg,
            )
        )
    return bands


def _patch_shape_ok(
    ink: np.ndarray, x0: int, y0: int, width: int, height: int
) -> bool:
    """模板窗口内的形状校验：墨量占比与外接框占比都要落在符头该有的区间里。"""
    if x0 < 0 or y0 < 0 or y0 + height > ink.shape[0] or x0 + width > ink.shape[1]:
        return False
    patch = ink[y0 : y0 + height, x0 : x0 + width] > _PATCH_INK_LEVEL
    if patch.size == 0:
        return False
    ink_fraction = float(patch.mean())
    if not (_PATCH_MIN_INK <= ink_fraction <= _PATCH_MAX_INK):
        return False
    height_fraction = float(patch.any(axis=1).mean())
    width_fraction = float(patch.any(axis=0).mean())
    return height_fraction >= _PATCH_MIN_SPAN and width_fraction >= _PATCH_MIN_SPAN


def _grid_step(y: float, bottom: float, deg: float) -> int | None:
    """最近的线/间位置（步数，最下线为 0）；偏差 > 0.25 半格返回 None（SP-02）。"""
    half = deg / 2.0
    steps = (bottom - y) / half
    nearest = int(steps + 0.5) if steps >= 0 else -int(-steps + 0.5)
    if abs(steps - nearest) > _GRID_TOL_HALF:
        return None
    return nearest


def _accept_candidates(
    candidates: Sequence[_Candidate],
    bands: Sequence[_Band],
    bottom: float,
    deg: float,
    stack_aware: bool = False,
) -> list[_Accepted]:
    """候选 → 形状校验 → 线/间网格 → 去重，返回通过全部闸门的位置。

    同一批候选（基础带自己，或全部加线条带一起）走同一套 NMS 口径（0.8 格 x 去重）；
    基础带与加线条带是两批、分别过闸，之后按 (x, y) 合并。
    `stack_aware=True` 时只用于窄窗二次扫描：去重改 (x,y) 双条件，同 x 上下叠置
    （和弦/八度）不会被 x-NMS 吃掉。全局 `find_noteheads` 不传这个开关。
    """
    accepted: list[_Accepted] = []
    for candidate in sorted(candidates, key=lambda item: -item.score):
        band = bands[candidate.band]
        patch_x = int(round(candidate.x - (candidate.template_width - 1) / 2.0)) - band.x0
        patch_y = int(round(candidate.y - (candidate.template_height - 1) / 2.0)) - band.y0
        if not _patch_shape_ok(
            band.ink, patch_x, patch_y, candidate.template_width, candidate.template_height
        ):
            continue
        duplicate = None
        for entry in accepted:
            if stack_aware:
                if (
                    abs(entry.x - candidate.x) <= _ONSET_STACK_DX_DEG * deg
                    and abs(entry.y - candidate.y) <= _ONSET_STACK_DY_DEG * deg
                ):
                    duplicate = entry
                    break
            elif abs(entry.x - candidate.x) <= _NMS_DX_DEG * deg:
                duplicate = entry
                break
        if duplicate is not None:
            if candidate.filled:
                duplicate.filled_score = max(duplicate.filled_score, candidate.score)
            else:
                duplicate.hollow_score = max(duplicate.hollow_score, candidate.score)
            continue
        step = _grid_step(candidate.y, bottom, deg)
        if step is None:
            continue
        accepted.append(
            _Accepted(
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


def _merge_ledger_heads(accepted: list[_Accepted], extra: Sequence[_Accepted], deg: float) -> None:
    """把加线条带的扫描结果并进基础带结果（R-12）。

    两次扫描的同一位置候选按 (x, y) 去重并取最高分；x 方向 NMS 的口径不变，所以同 x
    不同 y 的叠置（和弦、加线高音）各自保留，不会被基础带的候选吃掉。
    """
    for entry in extra:
        duplicate = next(
            (
                base
                for base in accepted
                if abs(base.x - entry.x) <= _DEDUP_EPS_DEG * deg
                and abs(base.y - entry.y) <= _DEDUP_EPS_DEG * deg
            ),
            None,
        )
        if duplicate is None:
            accepted.append(entry)
            continue
        duplicate.filled_score = max(duplicate.filled_score, entry.filled_score)
        duplicate.hollow_score = max(duplicate.hollow_score, entry.hollow_score)


def _longest_run(mask: np.ndarray) -> int:
    """一行布尔掩码里最长连续 True 的长度。"""
    best = current = 0
    for value in mask:
        if value:
            current += 1
            best = max(best, current)
        else:
            current = 0
    return best


def _measure_head(
    dark: np.ndarray,
    x: float,
    y: float,
    deg: float,
    max_width_deg: float = _HEAD_MAX_WIDTH_DEG,
) -> tuple[float, float]:
    """量符头外接框（像素，`x`/`y` 是 `dark` 坐标）：返回 (宽, 高)，量不出来给 (0, 0)。

    横向：在符头高度窗口里，取"中心列所在的那段连续有墨迹的列"的跨度；
    纵向：在中心列带里取有墨迹行的跨度。判定"这一行是横线"的规则：该行在一个
    宽跨度的连续墨迹比符头最大宽度还长（谱线、加线、横梁、休止横条都会这样）。
    `max_width_deg` 按候选的实心/空心类别取：空心字形（whole 1.66–1.72 格）比实心宽。
    """
    height, width = dark.shape
    max_width = max_width_deg * deg
    max_height = _HEAD_MAX_HEIGHT_DEG * deg
    half_w = max_width / 2.0
    half_h = max_height / 2.0
    x_lo = max(0, int(np.floor(x - half_w)))
    x_hi = min(width, int(np.ceil(x + half_w)) + 1)
    y_lo = max(0, int(np.floor(y - half_h)))
    y_hi = min(height, int(np.ceil(y + half_h)) + 1)
    if x_hi <= x_lo or y_hi <= y_lo:
        return 0.0, 0.0

    # 哪些行是"横线"：在左右各一个最大符头宽的跨度里，连续墨迹比最大符头宽还长。
    span = int(round(max_width))
    line_rows: set[int] = set()
    for row in range(y_lo, y_hi):
        lo = max(0, x_lo - span)
        hi = min(width, x_hi + span)
        if _longest_run(dark[row, lo:hi]) > max_width:
            line_rows.add(row)

    # 横向：只看符头高度的窗口，列上有墨迹就算；取中心列所在的连续列段。
    centre_col = min(max(int(round(x)), x_lo), x_hi - 1)
    columns = np.zeros(x_hi - x_lo, dtype=bool)
    for column in range(x_lo, x_hi):
        for row in range(y_lo, y_hi):
            if row not in line_rows and dark[row, column]:
                columns[column - x_lo] = True
                break
    if not columns[centre_col - x_lo]:
        head_width = 0.0
    else:
        index = centre_col - x_lo
        left = right = index
        while left > 0 and columns[left - 1]:
            left -= 1
        while right + 1 < len(columns) and columns[right + 1]:
            right += 1
        head_width = float(right - left + 1)

    # 纵向：只看中心窄列带（避开符干），有墨迹的行都算；取首末行的跨度。
    centre_half = _HEAD_MIN_WIDTH_DEG * deg / 2.0
    col_lo = max(0, int(np.floor(x - centre_half)))
    col_hi = min(width, int(np.ceil(x + centre_half)) + 1)
    ink_rows = [
        row
        for row in range(y_lo, y_hi)
        if row not in line_rows and bool(dark[row, col_lo:col_hi].any())
    ]
    head_height = float(ink_rows[-1] - ink_rows[0] + 1) if ink_rows else 0.0
    return head_width, head_height


def _heads_from_accepted(
    accepted: Sequence[_Accepted],
    bands: Sequence[_Band],
    deg: float,
    exclude: Sequence[tuple[float, float, float, float]] = (),
    merged_aware: bool = False,
) -> list[NoteHead]:
    """通过闸门的候选 → `NoteHead`（量外接框、判实心/空心、rest-first 排除），按 x 升序。

    `merged_aware=True` 只放宽"宽度上界"这一道：相邻符头贴连把 `_measure_head` 的宽度撑大时，
    只要 ≤`_ONSET_MERGED_WIDTH_MAX_DEG` 就保留位置、宽度截到验收上界；高度/NCC/形状/网格/
    实心空心/exclude 闸门全部不变。只供 R-20 补充 anchor 窗口用（默认 False，全局路径不变）。
    """
    heads: list[NoteHead] = []
    for entry in accepted:
        if exclude and any(
            left <= entry.x <= right and top <= entry.y <= bottom
            for left, top, right, bottom in exclude
        ):
            # rest-first：非 unknown 休止区域已占用，不再从这里出符头。
            continue
        band = bands[entry.band]
        # 用两类模板分先判"空心倾向"，决定量外接框时的最大宽度与验收带：空心排版字形
        # 比实心宽（whole 实测 1.66–1.72 格），实心验收带保持原样，不因放宽误检实心。
        hollow_like = entry.hollow_score > entry.filled_score
        max_width_deg = _HOLLOW_MAX_WIDTH_DEG if hollow_like else _HEAD_MAX_WIDTH_DEG
        accept_width_deg = _HOLLOW_ACCEPT_WIDTH_DEG if hollow_like else _HEAD_MAX_WIDTH_DEG
        head_width, head_height = _measure_head(
            band.dark, entry.x - band.x0, entry.y - band.y0, deg, max_width_deg
        )
        if not (
            _HEAD_MIN_HEIGHT_DEG * deg <= head_height <= _HEAD_MAX_HEIGHT_DEG * deg
            and _HEAD_MIN_WIDTH_DEG * deg <= head_width
        ):
            continue
        if head_width > accept_width_deg * deg:
            if not merged_aware or head_width > _ONSET_MERGED_WIDTH_MAX_DEG * deg:
                continue
            # 邻头贴连：模板峰 + 形状 + 网格都过的真头，只把量到的宽度截到验收上界。
            head_width = accept_width_deg * deg
        best = max(entry.filled_score, entry.hollow_score)
        if abs(entry.filled_score - entry.hollow_score) < _HEAD_FILL_MARGIN * best:
            filled: bool | None = None
        else:
            filled = entry.filled_score > entry.hollow_score
        heads.append(
            NoteHead(
                x=entry.x,
                y=entry.y,
                width=head_width,
                height=head_height,
                filled=filled,
                score=float(best),
            )
        )
    heads.sort(key=lambda head: head.x)
    return heads


def find_noteheads(
    arr: np.ndarray,
    system: System,
    deg: float,
    exclude: Sequence[tuple[float, float, float, float]] = (),
) -> list[NoteHead]:
    """在五线谱带里找符头候选，按 x 升序返回（R-12）。

    `arr` 是灰度图，`system` 的 `staffLines`/`headerX1`/`measures` 用来定搜索带与网格，
    `deg` 是谱线间距。`exclude` 是图像坐标的 bbox 列表 `(x0, y0, x1, y1)`：候选中心落在
    任一 bbox 内就丢弃——rest-first 下高置信休止区域（bar/rect_sits/rect_hangs）不再产出
    符头（默认空，保持兼容）。判不准的候选（形状不像符头、落不进线/间网格、尺寸超范围）
    直接丢弃，不猜；实心/空心分不开时保留位置并标 `filled=None`。

    基础带仍是谱线上下各 2.5 格；带外音符靠加线感知动态带补：检测到谱线外短横加线时，
    只在每根加线附近的局部条带里用同一套模板/形状校验/网格/去重口径再扫一遍。没有加线
    的系统只跑基础带，结果与旧实现逐字节一致。
    """
    if not system.measures or deg <= 0:
        return []
    staff_lines = [float(line) for line in system.staffLines]
    if len(staff_lines) < 2:
        return []
    bottom = staff_lines[-1]

    y0, y1, x0, x1 = _band_index(system, deg, arr.shape)
    if y1 <= y0 or x1 <= x0:
        return []
    cut = adaptive_cut(arr)
    templates = _templates(deg)
    window = max(1, int(round(_HEAD_PEAK_WIN_DEG * deg)))

    # 第一块永远是基础带；有加线时才追加局部条带（R-12 动态带）。
    base_band = _Band(
        x0=x0, y0=y0, ink=_ink(arr[y0:y1, x0:x1]), dark=arr[y0:y1, x0:x1] < cut
    )
    ledger_bands = _ledger_bands(
        arr,
        system,
        deg,
        cut,
        x0,
        x1,
        max(template.shape[0] for _filled, template, _floor in templates),
    )
    bands = [base_band] + ledger_bands

    # 基础带照旧走三步闸门（形状 → 网格 → x 方向去重）；加线条带是另一批候选，也走同一套
    # 闸门，最后与基础带结果按 (x, y) 合并。没有加线时加线批为空，结果与旧实现完全一致。
    accepted = _accept_candidates(
        _scan_band(base_band, templates, window, 0), bands, bottom, deg
    )
    if ledger_bands:
        ledger_candidates: list[_Candidate] = []
        for band_index in range(1, len(bands)):
            ledger_candidates.extend(
                _scan_band(bands[band_index], templates, window, band_index)
            )
        if ledger_candidates:
            _merge_ledger_heads(
                accepted, _accept_candidates(ledger_candidates, bands, bottom, deg), deg
            )

    return _heads_from_accepted(accepted, bands, deg, exclude)


def find_noteheads_in_window(
    arr: np.ndarray,
    system: System,
    deg: float,
    x0: float,
    x1: float,
    y0: float,
    y1: float,
    exclude: Sequence[tuple[float, float, float, float]] = (),
    stack_aware: bool = True,
    merged_aware: bool = False,
) -> list[NoteHead]:
    """在给定窗口里二次扫描符头候选（R-20 缺口窄窗补扫），按 x 升序返回。

    `x0..x1`/`y0..y1` 是**候选中心**允许的页面坐标窗口；ROI 会按最大模板半宽/半高外扩，
    保证模板完整放得进 ROI——但候选中心落在窗口外的一律丢弃，不把窗口外内容扫进来。
    `stack_aware=True` 时去重改 (x,y) 双条件（同 x 上下叠置的和弦/八度不会被 x-NMS 吃掉）；
    `False` 时沿用全局 0.8 格 x 口径。`exclude` 与 `find_noteheads` 同义（rest-first 屏蔽）。
    `merged_aware=True` 只用于 R-20 补充 anchor 窗口：邻头贴连把量宽撑大时允许宽度到
    3.0 格（位置保留、宽度截到验收上界），其余闸门不变。
    只返回候选，不写回 `system`；模板/形状/线间网格/实心空心判定与基础带完全相同。
    """
    staff_lines = [float(line) for line in system.staffLines]
    if not system.measures or deg <= 0 or len(staff_lines) < 2:
        return []
    height, width = arr.shape
    templates = _templates(deg)
    max_template_w = max(template.shape[1] for _filled, template, _floor in templates)
    max_template_h = max(template.shape[0] for _filled, template, _floor in templates)
    wx0, wx1 = sorted((float(x0), float(x1)))
    wy0, wy1 = sorted((float(y0), float(y1)))
    left = max(0, int(np.floor(wx0)) - max_template_w // 2 - 1)
    right = min(width, int(np.ceil(wx1)) + max_template_w // 2 + 2)
    top = max(0, int(np.floor(wy0)) - max_template_h // 2 - 1)
    bottom_roi = min(height, int(np.ceil(wy1)) + max_template_h // 2 + 2)
    if right <= left or bottom_roi <= top:
        return []
    cut = adaptive_cut(arr)
    band = _Band(
        x0=left,
        y0=top,
        ink=_ink(arr[top:bottom_roi, left:right]),
        dark=arr[top:bottom_roi, left:right] < cut,
    )
    window = max(1, int(round(_HEAD_PEAK_WIN_DEG * deg)))
    accepted = _accept_candidates(
        _scan_band(band, templates, window, 0), [band], staff_lines[-1], deg,
        stack_aware=stack_aware,
    )
    inside = [
        entry for entry in accepted
        if wx0 <= entry.x <= wx1 and wy0 <= entry.y <= wy1
    ]
    return _heads_from_accepted(inside, [band], deg, exclude, merged_aware=merged_aware)
