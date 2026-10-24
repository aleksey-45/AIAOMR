"""五线谱带里的临时记号字形：定位 + 分类（规格 §2.11 SP-05）。

只做几何与字形（SP-06）：

1. **定位**：沿用 SP-05 的窗口判据——符头外接框左边缘向左 0.0–1.3 格、y±0.75 格，
   窗口里的独立墨迹块要过尺寸/面积/中心对齐/不与符头重叠等判据才算"可能有临时记号"；
2. **分类**：把符头左侧一块画布（锚点 = 字形右边缘 x、音高 y）与解析几何模板做
   **掩码归一化互相关**（谱线行权重 0，见 `docs/template-matching.md` §7 的"忽略掩码"建议），
   模板由真图量出来的笔画几何生成（平面几何，不依赖任何字体文件）；
   再用**竖笔结构校验**分开"1 根竖笔的降号 / 2 根齐平的升号 / 2 根错位的还原号"。
   认不准一律 `unknown`，由调用方 abstain（SP-05/SP-08），这里**不输出**音高/调号语义。

所有尺寸/容差都以格（deg）表达（R-03），模板几何常量见 §5.2，数值来源见任务报告。
"""

from __future__ import annotations

from dataclasses import dataclass

import cv2
import numpy as np

from ....kernel.contracts import System
from ..preprocess import adaptive_cut
from .heads import NoteHead, find_noteheads

# ---- §5.2 临时记号窗口（SP-05，沿用 read.py 校准过的值）-----------------------------
# 以符头外接框左边缘为起点，向左 0.0–1.3 格（近端紧贴符头：GP8 导出的临时记号右缘离符头
# 外接框左缘只有约 0.0–0.2 格，留 0.2 格会把字形切在窗口右边界上而被"切了一半的邻音"守卫
# 丢掉；符头/符干自身的墨迹由"块不与任何符头外接框（外扩 0.1 格）重叠 + 不贴窗口左右边界"
# 两道守卫排除），远端 1.3 格包住整个升降号，纵向 ±0.75 格（真图降号字高约 2.4 格，纵向
# 窗口只覆盖与符头对齐的部分）。
_ACCIDENTAL_LEFT_NEAR_DEG = 0.0
_ACCIDENTAL_LEFT_FAR_DEG = 1.3
_ACCIDENTAL_DY_DEG = 0.75
# 墨迹块尺寸范围：临时记号的**碎片**（被谱线切开后）仍是窄高的独立墨迹。
_ACCIDENTAL_MIN_WIDTH_DEG = 0.15
_ACCIDENTAL_MAX_WIDTH_DEG = 1.2
_ACCIDENTAL_MIN_HEIGHT_DEG = 0.35
_ACCIDENTAL_MAX_HEIGHT_DEG = 1.6
# 墨迹块面积下限，单位是格²；一个升降号碎片在 deg=35.5 时远大于此值。
_ACCIDENTAL_MIN_AREA_DEG2 = 0.03
# 墨迹块中心与符头中心的 y 偏差上限。
_ACCIDENTAL_CENTER_DY_DEG = 0.45
# 与已检出符头外接框（外扩这么多格）重叠的墨迹块一定是音符本身，排除。
_ACCIDENTAL_HEAD_CLEARANCE_DEG = 0.1
# 判横线时每行左右各看 2 格：谱线/加线/横梁在这个跨度里是连续墨迹。
_ACCIDENTAL_LINE_SPAN_DEG = 2.0
# "墨迹"取窗口局部背景亮度的一半，且不比页面自适应阈值更松（纸色底纹不是墨迹）。
_ACCIDENTAL_CONTRAST = 0.5
# 窗口"背景亮度"取 90 分位：窗口只有 1.1×1.5 格、临时记号紧贴符头时，中位数会被墨迹拉黑。
_ACCIDENTAL_BACKGROUND_PERCENTILE = 90.0

# ---- 字形分类画布 -------------------------------------------------------------------
# 画布锚点 = (字形右边缘 x, 音高 y)。向左 1.55 格、向右 0.2 格（留一点余量），
# 向上 1.95 格、向下 1.6 格：真图实测降号从音高 y 向上 1.72 格、向下 0.70 格，
# 升号/还原号上下各约 1.4 格，画布要把三类都装下。
_GLYPH_PATCH_LEFT_DEG = 1.55
_GLYPH_PATCH_RIGHT_DEG = 0.20
_GLYPH_PATCH_UP_DEG = 1.95
_GLYPH_PATCH_DOWN_DEG = 1.60
# 谱线行按"忽略掩码"处理：±0.06 格内的行权重 0（真图谱线厚 2–3 px 加抗锯齿约 5 px，
# deg=17 时 0.06 格才 1 px，所以取"上下各 3 px 系"的量级；再宽会把竖笔切掉太多）。
_STAFF_LINE_IGNORE_DEG = 0.06
# 忽略带再各留 1 px，吸收行坐标取整误差。
_LINE_IGNORE_EXTRA_PX = 1
# 模板按 3 倍超采样再缩小，近似抗锯齿（真图线条不是硬边）。
_TEMPLATE_SUPERSAMPLE = 3
# 二值化"有墨"的灰度线：与 heads.py 的 `_PATCH_INK_LEVEL` 同一个口径（墨迹强度的一半）。
_INK_LEVEL = 0.5
# 多尺度/平移扫描：不同刻印的临时记号字高 2.4–3.0 格（NIGHT DANCER 2.45、Клетка 2.98，
# 六兆年升号 2.79），所以缩放要扫 ±16%；平移扫 ±0.2 格，吸收碎片外接框锚点误差。
_GLYPH_SCALES = (0.82, 0.92, 1.0, 1.08, 1.16)
_GLYPH_OFFSETS_DEG = (-0.20, -0.10, 0.0, 0.10, 0.20)
# 竖笔结构校验：以"画布里最长的一列墨量"为参照——一根"竖笔"= 墨量 ≥ 最长列 72% 的列。
# 用最长列而不是字高做参照，是因为字形紧贴邻字时"整块画布的墨迹行跨度"会被邻字撑大。
_TALL_STROKE_RATIO = 0.72
# 相邻几列算同一根竖笔（真图竖笔宽 4 px 上下，抗锯齿会让边缘列断开 1–2 列）。
_STROKE_COLUMN_MERGE_PX = 2
# 字形整体尺寸范围（格）：临时记号行/列跨度 2.2–3.2；宽度只对"有实质墨量的列"量，
# 避免把紧贴的左邻字形/符干算进字宽。
_GLYPH_MIN_HEIGHT_DEG = 2.0
_GLYPH_MAX_HEIGHT_DEG = 3.4
_GLYPH_MAX_WIDTH_DEG = 1.35
# "实质墨量列" = 列墨量 ≥ 最长列 35% 的列（升降号的横笔、弧肚右壁都够，邻字的碎边不够）。
_SUBSTANTIAL_COLUMN_FRAC = 0.35
# 单根竖笔的宽度范围（格）：真图 0.11–0.20。
_STROKE_MIN_WIDTH_DEG = 0.06
_STROKE_MAX_WIDTH_DEG = 0.40
# 竖笔中心相对锚点的 x 范围（格）：三类的竖笔都落在锚点左侧 0.2–1.0 格内。
_STROKE_X_MIN_DEG = -1.15
_STROKE_X_MAX_DEG = -0.05
# 两根竖笔"齐平"的容差（格）：真图升号上下端差 0.17–0.20，还原号差 0.56–0.62。
_STROKE_ALIGN_TOL_DEG = 0.30
# 两根竖笔"错位"（还原号）的上下端差下限（格）。
_STROKE_OFFSET_MIN_DEG = 0.40
# 模板分下限：降号模板（弧肚是解析近似）比升/还原号低一档，所以单独定。
_FLAT_NCC_MIN = 0.42
_SHARP_NCC_MIN = 0.55
_NATURAL_NCC_MIN = 0.55

KIND_SHARP = "sharp"
KIND_FLAT = "flat"
KIND_NATURAL = "natural"
KIND_UNKNOWN = "unknown"
_KINDS = (KIND_SHARP, KIND_FLAT, KIND_NATURAL)

# ---- 解析几何模板（单位：格，坐标相对锚点 = 字形右边缘 x / 音高 y）--------------------
# 降号：竖笔 + 弧肚（外椭圆填、内椭圆挖出白色钮孔）。数值是真图 4 个音符区降号的中位数
# （字宽 0.90、字高 2.45、竖笔宽 0.197、竖笔中心 -0.815、弧肚中心 -0.45）。
_FLAT_SHAPE = {
    "top": -1.72,
    "bottom": 0.70,
    "stem_x": -0.815,
    "stem_w": 0.20,
    "bowl_cx": -0.45,
    "bowl_cy": 0.05,
    "bowl_rx": 0.45,
    "bowl_ry": 0.65,
    "hole_cx": -0.50,
    "hole_cy": 0.05,
    "hole_rx": 0.225,
    "hole_ry": 0.425,
}
# 升号：两条平行竖笔 + 两条右上翘的横笔（真图 7 个样本一致：字宽 0.99–1.01、字高 2.79、
# 竖笔宽 0.113、两根竖笔中心 -0.75/-0.27、横笔从 -0.99 到 -0.03、斜率 0.35）。
_SHARP_SHAPE = {
    "bar_x": (-0.99, -0.03),
    "bar_ys": (-0.51, 0.47),
    "bar_slope": 0.35,
    "bar_t": 0.28,
    "strokes": (
        (-0.75, -1.23, 1.37, 0.113),
        (-0.27, -1.40, 1.17, 0.113),
    ),
}
# 还原号：两根上下错位的竖笔 + 两条右上翘的横笔（真图 2 个样本：字宽 0.68、字高 2.70、
# 竖笔宽 0.14、竖笔中心 -0.62/-0.08、上下错位 0.62 格）。
_NATURAL_SHAPE = {
    "bar_x": (-0.68, -0.03),
    "bar_ys": (-0.48, 0.45),
    "bar_slope": 0.35,
    "bar_t": 0.28,
    "strokes": (
        (-0.62, -1.35, 0.76, 0.14),
        (-0.08, -0.73, 1.32, 0.14),
    ),
}


@dataclass(frozen=True)
class AccidentalMark:
    """一个临时记号字形：中心、类别、模板分与外接框（与传入 `arr` 同一坐标系）。

    `kind` 只取 `sharp` / `flat` / `natural` / `unknown`；`unknown` 表示形状认不准，
    调用方必须 abstain，**不许**猜一个音高。`bbox` 是分类画布覆盖的字形区域。
    """

    x: float
    y: float
    kind: str
    score: float
    bbox: tuple[float, float, float, float]


def _clean_lines(row_dark: np.ndarray, max_run: int) -> np.ndarray:
    """把一行里长度超过 `max_run` 的连续墨迹抹掉（谱线、加线、横梁、休止横条）。

    只抹横线像素本身，同一行上窄的笔画（升降号的横杠、符干）保留。
    """
    cleaned = row_dark.copy()
    padded = np.concatenate(([False], row_dark, [False]))
    changes = np.diff(padded.astype(np.int8))
    starts = np.flatnonzero(changes == 1)
    ends = np.flatnonzero(changes == -1)
    for start, end in zip(starts, ends):
        if end - start > max_run:
            cleaned[start:end] = False
    return cleaned


def _overlaps_any_head(
    component_x: float,
    component_y: float,
    component_w: float,
    component_h: float,
    heads: list[NoteHead],
    clearance: float,
) -> bool:
    """墨迹块与其它符头的外接框（外扩 clearance）是否重叠。"""
    for other in heads:
        if (
            component_x < other.x + other.width / 2.0 + clearance
            and component_x + component_w > other.x - other.width / 2.0 - clearance
            and component_y < other.y + other.height / 2.0 + clearance
            and component_y + component_h > other.y - other.height / 2.0 - clearance
        ):
            return True
    return False


def _window_fragments(
    arr: np.ndarray,
    head: NoteHead,
    heads: list[NoteHead],
    deg: float,
    page_cut: float,
) -> list[tuple[int, int, int, int]]:
    """符头左侧窗口里过 SP-05 判据的墨迹块（全局坐标的 (left, top, w, h)）。

    横线（谱线、加线、横梁、休止横条）先按"长横线像素"抹掉；剩下的墨迹做连通域，只认
    尺寸像升降号、纵向对齐符头、不贴窗口左边界、且不与任何已检出符头重叠的块。这样连音弧、
    符干、邻音、滑音斜线都不会被误当成临时记号。
    """
    left_edge = head.x - head.width / 2.0
    height, width = arr.shape
    x0 = max(0, int(np.floor(left_edge - _ACCIDENTAL_LEFT_FAR_DEG * deg)))
    x1 = min(width, int(np.ceil(left_edge - _ACCIDENTAL_LEFT_NEAR_DEG * deg)))
    y0 = max(0, int(np.floor(head.y - _ACCIDENTAL_DY_DEG * deg)))
    y1 = min(height, int(np.ceil(head.y + _ACCIDENTAL_DY_DEG * deg)))
    if x1 <= x0 or y1 <= y0:
        return []

    window = arr[y0:y1, x0:x1]
    if window.size == 0:
        return []

    # 扫描页的纸色底纹很亮但不是墨迹：取窗口局部背景亮度的一半作为"墨迹"阈值，
    # 同时不松于页面自适应阈值。用 90 分位而不是中位数当"背景亮度"：窗口里墨迹占比高时
    # （临时记号紧贴符头、窗口又只有 1.1×1.5 格）中位数会被墨迹拉黑，导致整个窗口判成"没墨"。
    background = float(np.percentile(window, _ACCIDENTAL_BACKGROUND_PERCENTILE))
    local_cut = min(page_cut, _ACCIDENTAL_CONTRAST * background)

    # 判断横线要看窗口左右各 2 格的跨度，所以先取一段更宽的图。
    span = int(round(_ACCIDENTAL_LINE_SPAN_DEG * deg))
    ext_x0 = max(0, x0 - span)
    ext_x1 = min(width, x1 + span)
    dark = arr[y0:y1, ext_x0:ext_x1] < local_cut
    max_run = _ACCIDENTAL_MAX_WIDTH_DEG * deg
    for row in range(dark.shape[0]):
        dark[row] = _clean_lines(dark[row], int(max_run))

    window_dark = dark[:, x0 - ext_x0 : x1 - ext_x0]
    if window_dark.size == 0:
        return []
    count, _labels, stats, centroids = cv2.connectedComponentsWithStats(
        window_dark.astype(np.uint8), connectivity=8
    )
    min_width = _ACCIDENTAL_MIN_WIDTH_DEG * deg
    max_width = _ACCIDENTAL_MAX_WIDTH_DEG * deg
    min_height = _ACCIDENTAL_MIN_HEIGHT_DEG * deg
    max_height = _ACCIDENTAL_MAX_HEIGHT_DEG * deg
    min_area = _ACCIDENTAL_MIN_AREA_DEG2 * deg * deg
    max_center_dy = _ACCIDENTAL_CENTER_DY_DEG * deg
    clearance = _ACCIDENTAL_HEAD_CLEARANCE_DEG * deg
    fragments: list[tuple[int, int, int, int]] = []
    for label in range(1, count):
        block_x, block_y, block_w, block_h, block_area = stats[label]
        if not (min_width <= block_w <= max_width):
            continue
        if not (min_height <= block_h <= max_height):
            continue
        if block_area < min_area:
            continue
        if block_x <= 0 or block_x + block_w >= window_dark.shape[1]:
            continue  # 贴窗口左右边界：是被切了一半的邻音/符干/连音弧
        if abs(centroids[label][1] + y0 - head.y) > max_center_dy:
            continue
        if _overlaps_any_head(
            float(block_x + x0),
            float(block_y + y0),
            float(block_w),
            float(block_h),
            heads,
            clearance,
        ):
            continue
        fragments.append(
            (int(block_x + x0), int(block_y + y0), int(block_w), int(block_h))
        )
    return fragments


def _extract_patch(
    arr: np.ndarray,
    deg: float,
    anchor_x: float,
    anchor_y: float,
    staff_lines: list[float],
) -> tuple[np.ndarray, np.ndarray, int, int]:
    """取分类画布：墨迹强度 patch（0=白纸、1=纯黑）、权重（谱线行 0）与画布左上角坐标。"""
    width = int(round((_GLYPH_PATCH_LEFT_DEG + _GLYPH_PATCH_RIGHT_DEG) * deg))
    height = int(round((_GLYPH_PATCH_UP_DEG + _GLYPH_PATCH_DOWN_DEG) * deg))
    x0 = int(round(anchor_x - _GLYPH_PATCH_LEFT_DEG * deg))
    y0 = int(round(anchor_y - _GLYPH_PATCH_UP_DEG * deg))
    page_height, page_width = arr.shape
    patch = np.zeros((height, width), np.float32)
    sx0, sy0 = max(0, x0), max(0, y0)
    sx1, sy1 = min(page_width, x0 + width), min(page_height, y0 + height)
    if sx1 > sx0 and sy1 > sy0:
        sub = (255.0 - arr[sy0:sy1, sx0:sx1].astype(np.float32)) / 255.0
        patch[sy0 - y0 : sy1 - y0, sx0 - x0 : sx1 - x0] = sub
    weights = np.ones((height, width), np.float32)
    tol = int(np.ceil(_STAFF_LINE_IGNORE_DEG * deg)) + _LINE_IGNORE_EXTRA_PX
    for line in staff_lines:
        row = line - y0
        lo = max(0, int(np.floor(row)) - tol)
        hi = min(height, int(np.ceil(row)) + tol + 1)
        if hi > lo:
            weights[lo:hi, :] = 0.0
    return patch, weights, x0, y0


def _render_template(
    shape: dict, deg: float, scale: float, size: tuple[int, int]
) -> np.ndarray:
    """把解析几何字形画进与画布同尺寸的模板图（1 = 墨迹）。"""
    height, width = size
    supersample = _TEMPLATE_SUPERSAMPLE
    big = np.zeros((height * supersample, width * supersample), np.float32)
    anchor_col = width - int(round(_GLYPH_PATCH_RIGHT_DEG * deg))
    anchor_row = int(round(_GLYPH_PATCH_UP_DEG * deg))
    origin_x = anchor_col * supersample
    origin_y = anchor_row * supersample

    def px(dx_deg: float) -> int:
        return int(round(origin_x + dx_deg * deg * scale * supersample))

    def py(dy_deg: float) -> int:
        return int(round(origin_y + dy_deg * deg * scale * supersample))

    if "strokes" in shape:  # 升号 / 还原号
        for x_center, y_top, y_bottom, stroke_w in shape["strokes"]:
            half = stroke_w / 2.0
            cv2.rectangle(
                big, (px(x_center - half), py(y_top)),
                (px(x_center + half), py(y_bottom)), 1.0, -1,
            )
        x_left, x_right = shape["bar_x"]
        # 横笔右上翘：左端低、右端高（真图实测两端差 0.34 格 / 0.96 格宽）。
        half_rise = shape["bar_slope"] * (x_right - x_left) / 2.0
        thickness = max(1, int(round(shape["bar_t"] * deg * scale * supersample)))
        for y_center in shape["bar_ys"]:
            cv2.line(
                big,
                (px(x_left), py(y_center + half_rise)),
                (px(x_right), py(y_center - half_rise)),
                1.0,
                thickness,
                cv2.LINE_AA,
            )
    else:  # 降号
        stem_x = shape["stem_x"]
        half = shape["stem_w"] / 2.0
        cv2.rectangle(
            big,
            (px(stem_x - half), py(shape["top"])),
            (px(stem_x + half), py(shape["bottom"])),
            1.0, -1,
        )
        for cx_key, cy_key, rx_key, ry_key, value in (
            ("bowl_cx", "bowl_cy", "bowl_rx", "bowl_ry", 1.0),
            ("hole_cx", "hole_cy", "hole_rx", "hole_ry", 0.0),
        ):
            cv2.ellipse(
                big,
                (px(shape[cx_key]), py(shape[cy_key])),
                (
                    max(1, int(round(shape[rx_key] * deg * scale * supersample))),
                    max(1, int(round(shape[ry_key] * deg * scale * supersample))),
                ),
                0, 0, 360, value, -1, cv2.LINE_AA,
            )
    canvas = cv2.resize(big, (width, height), interpolation=cv2.INTER_AREA)
    return np.clip(canvas, 0.0, 1.0)


def _masked_ncc(template: np.ndarray, patch: np.ndarray, weights: np.ndarray) -> float:
    """掩码归一化互相关：只在权重 > 0 的像素上算减均值相关系数。"""
    total = float(weights.sum())
    if total < 1e-9:
        return 0.0
    template_centered = template - float((template * weights).sum()) / total
    patch_centered = patch - float((patch * weights).sum()) / total
    weighted_template = template_centered * weights
    weighted_patch = patch_centered * weights
    denominator = float(
        np.sqrt((weighted_template * template_centered).sum()
                * (weighted_patch * patch_centered).sum())
    )
    if denominator < 1e-9:
        return 0.0
    return float((weighted_template * patch_centered).sum() / denominator)


def _template_scores(
    arr: np.ndarray, deg: float, anchor_x: float, anchor_y: float,
    staff_lines: list[float],
) -> tuple[dict[str, float], np.ndarray, np.ndarray, int, int]:
    """三类模板的最高掩码 NCC（多尺度 + 平移扫描），顺带交回最优锚点处的画布。"""
    width = int(round((_GLYPH_PATCH_LEFT_DEG + _GLYPH_PATCH_RIGHT_DEG) * deg))
    height = int(round((_GLYPH_PATCH_UP_DEG + _GLYPH_PATCH_DOWN_DEG) * deg))
    shapes = {KIND_FLAT: _FLAT_SHAPE, KIND_SHARP: _SHARP_SHAPE, KIND_NATURAL: _NATURAL_SHAPE}
    scores = {kind: -1.0 for kind in _KINDS}
    best_patch = np.zeros((height, width), np.float32)
    best_weights = np.ones((height, width), np.float32)
    best_origin = (0, 0)
    best_score = -1.0
    for scale in _GLYPH_SCALES:
        templates = {
            kind: _render_template(shape, deg, scale, (height, width))
            for kind, shape in shapes.items()
        }
        for dx_deg in _GLYPH_OFFSETS_DEG:
            for dy_deg in _GLYPH_OFFSETS_DEG:
                patch, weights, x0, y0 = _extract_patch(
                    arr, deg, anchor_x + dx_deg * deg, anchor_y + dy_deg * deg, staff_lines
                )
                for kind, template in templates.items():
                    score = _masked_ncc(template, patch, weights)
                    if score > scores[kind]:
                        scores[kind] = score
                    if score > best_score:
                        best_score = score
                        best_patch = patch
                        best_weights = weights
                        best_origin = (x0, y0)
    return scores, best_patch, best_weights, best_origin[0], best_origin[1]


def _clusters(indices: list[int]) -> list[list[int]]:
    """把相邻（间隔 ≤ `_STROKE_COLUMN_MERGE_PX` 列）的列号分成一簇。"""
    if not indices:
        return []
    groups = [[indices[0]]]
    for value in indices[1:]:
        if value - groups[-1][-1] <= _STROKE_COLUMN_MERGE_PX:
            groups[-1].append(value)
        else:
            groups.append([value])
    return groups


def _vertical_strokes(
    patch: np.ndarray, weights: np.ndarray, deg: float,
    anchor_x: float, anchor_y: float, origin_x: int, origin_y: int,
) -> tuple[list[dict], float, float]:
    """量画布里的竖笔结构与字形尺寸（全部折成格，相对锚点）。

    返回 (竖笔列表, 字形高, 字形宽)；竖笔每项是 {"x", "width", "top", "bottom"}（相对锚点）。
    """
    ink = (patch > _INK_LEVEL) & (weights > 0)
    rows, cols = ink.shape
    if not ink.any():
        return [], 0.0, 0.0
    column_counts = ink.sum(axis=0)
    tallest = float(column_counts.max())
    if tallest <= 0.0:
        return [], 0.0, 0.0
    # 字宽只量"有实质墨量的列"：紧贴的左邻字形只有一点碎边进来，不该把字宽撑到画布宽。
    substantial = np.nonzero(column_counts >= _SUBSTANTIAL_COLUMN_FRAC * tallest)[0]
    glyph_width = float(substantial[-1] - substantial[0] + 1) if len(substantial) else 0.0
    tall = [
        column for column in range(cols)
        if column_counts[column] >= _TALL_STROKE_RATIO * tallest
    ]
    anchor_col = anchor_x - origin_x
    anchor_row = anchor_y - origin_y
    strokes: list[dict] = []
    for group in _clusters(tall):
        sub = ink[:, group]
        sub_rows = np.nonzero(sub.any(axis=1))[0]
        width_deg = (group[-1] - group[0] + 1) / deg
        if not (_STROKE_MIN_WIDTH_DEG <= width_deg <= _STROKE_MAX_WIDTH_DEG):
            continue
        center_deg = (sum(group) / len(group) - anchor_col) / deg
        if not (_STROKE_X_MIN_DEG <= center_deg <= _STROKE_X_MAX_DEG):
            continue
        strokes.append(
            {
                "x": center_deg,
                "width": width_deg,
                "top": (sub_rows.min() - anchor_row) / deg,
                "bottom": (sub_rows.max() - anchor_row) / deg,
            }
        )
    if not strokes:
        return [], 0.0, glyph_width / deg
    # 字形高度只量竖笔覆盖的行：紧贴的邻字会把"整块画布的墨迹行跨度"撑大，不能直接用。
    glyph_height = max(stroke["bottom"] for stroke in strokes) - min(
        stroke["top"] for stroke in strokes
    )
    return strokes, glyph_height, glyph_width / deg


def classify_glyph(
    arr: np.ndarray,
    deg: float,
    anchor_x: float,
    anchor_y: float,
    staff_lines: list[float],
) -> tuple[str, float]:
    """把符头左侧一块画布判成 sharp/flat/natural/unknown（公开给测试与审核工具用）。

    `anchor_x` 是字形右边缘 x、`anchor_y` 是音高 y（与传入 `arr` 同一坐标系），
    `staff_lines` 是五条谱线的 y（用来做谱线忽略掩码）。返回 (类别, 模板分)；
    认不准时返回 (`unknown`, 最高模板分)，调用方必须 abstain。
    """
    scores, patch, weights, origin_x, origin_y = _template_scores(
        arr, deg, anchor_x, anchor_y, staff_lines
    )
    strokes, glyph_height, glyph_width = _vertical_strokes(
        patch, weights, deg, anchor_x, anchor_y, origin_x, origin_y
    )
    best_kind = max(scores, key=lambda kind: scores[kind])
    best_score = scores[best_kind]

    if not (_GLYPH_MIN_HEIGHT_DEG <= glyph_height <= _GLYPH_MAX_HEIGHT_DEG):
        return KIND_UNKNOWN, best_score
    if glyph_width > _GLYPH_MAX_WIDTH_DEG:
        return KIND_UNKNOWN, best_score

    if len(strokes) == 1:
        # 一根竖笔 = 降号（真图降号只有一根全高竖笔，弧肚的右壁墨量不到字高的 55%）。
        if scores[KIND_FLAT] >= _FLAT_NCC_MIN:
            return KIND_FLAT, scores[KIND_FLAT]
        return KIND_UNKNOWN, best_score

    if len(strokes) == 2:
        first, second = sorted(strokes, key=lambda stroke: stroke["x"])
        top_offset = abs(first["top"] - second["top"])
        bottom_offset = abs(first["bottom"] - second["bottom"])
        if top_offset <= _STROKE_ALIGN_TOL_DEG and bottom_offset <= _STROKE_ALIGN_TOL_DEG:
            # 两根竖笔齐平 = 升号。
            if scores[KIND_SHARP] >= _SHARP_NCC_MIN:
                return KIND_SHARP, scores[KIND_SHARP]
            return KIND_UNKNOWN, best_score
        if max(top_offset, bottom_offset) >= _STROKE_OFFSET_MIN_DEG:
            # 两根竖笔上下错位 = 还原号。
            if scores[KIND_NATURAL] >= _NATURAL_NCC_MIN:
                return KIND_NATURAL, scores[KIND_NATURAL]
            return KIND_UNKNOWN, best_score
        return KIND_UNKNOWN, best_score

    return KIND_UNKNOWN, best_score


def find_accidentals_for_heads(
    arr: np.ndarray,
    system: System,
    deg: float,
    heads: list[NoteHead],
) -> list[AccidentalMark]:
    """对已经检出的符头做临时记号定位 + 分类（`read.py` 复用同一批符头，避免重复扫描）。

    只对"窗口里出现过像临时记号的墨迹块"的符头交一个 `AccidentalMark`；`kind` 认不准时
    是 `unknown`。返回按 x 升序。
    """
    staff_lines = [float(line) for line in system.staffLines]
    page_cut = adaptive_cut(arr)
    marks: list[AccidentalMark] = []
    for head in heads:
        fragments = _window_fragments(arr, head, heads, deg, page_cut)
        if not fragments:
            continue
        anchor_x = float(max(left + width for left, _top, width, _height in fragments))
        anchor_y = float(head.y)
        kind, score = classify_glyph(arr, deg, anchor_x, anchor_y, staff_lines)
        bbox = (
            anchor_x - _GLYPH_PATCH_LEFT_DEG * deg,
            anchor_y - _GLYPH_PATCH_UP_DEG * deg,
            anchor_x + _GLYPH_PATCH_RIGHT_DEG * deg,
            anchor_y + _GLYPH_PATCH_DOWN_DEG * deg,
        )
        marks.append(
            AccidentalMark(
                x=(bbox[0] + bbox[2]) / 2.0,
                y=anchor_y,
                kind=kind,
                score=score,
                bbox=bbox,
            )
        )
    marks.sort(key=lambda mark: mark.x)
    return marks


def find_accidentals(arr: np.ndarray, system: System, deg: float) -> list[AccidentalMark]:
    """找这个系统里所有临时记号字形（规格 §2.11 SP-05 的新口径：识别并分类）。

    只报"落在某个符头左侧临时记号窗口里"的字形；`kind == "unknown"` 表示形状认不准，
    调用方必须 abstain。**不输出**音高/调号语义（SP-06）。
    """
    heads = find_noteheads(arr, system, deg)
    return find_accidentals_for_heads(arr, system, deg, heads)
