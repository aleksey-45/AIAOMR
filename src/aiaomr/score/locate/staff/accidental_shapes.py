"""临时记号的常量与模板几何：窗口/尺寸/竖笔判据、解析字形模板与掩码 NCC（R-13）。

所有尺寸/容差都以格（deg）表达（R-03），模板几何常量见 §5.2，数值来源见任务报告。
"""

from __future__ import annotations

import cv2
import numpy as np

# ---- §5.2 临时记号窗口（SP-05，沿用 read.py 校准过的值）-----------------------------
# 以符头外接框左边缘为起点向左 0.0–1.3 格：GP8 导出的记号右缘几乎贴着符头，近端留 0.2 格
# 会把字形切在窗口右边界；远端 1.3 格包住整个升降号，纵向 ±0.75 格只覆盖与符头对齐的部分。
ACCIDENTAL_LEFT_NEAR_DEG = 0.0
ACCIDENTAL_LEFT_FAR_DEG = 1.3
ACCIDENTAL_DY_DEG = 0.75
# 墨迹块尺寸范围：临时记号的**碎片**（被谱线切开后）仍是窄高的独立墨迹。
ACCIDENTAL_MIN_WIDTH_DEG = 0.15
ACCIDENTAL_MAX_WIDTH_DEG = 1.2
ACCIDENTAL_MIN_HEIGHT_DEG = 0.35
ACCIDENTAL_MAX_HEIGHT_DEG = 1.6
# 墨迹块面积下限（格²）；一个升降号碎片在 deg=35.5 时远大于此值。
ACCIDENTAL_MIN_AREA_DEG2 = 0.03
# 墨迹块中心与符头中心的 y 偏差上限。
ACCIDENTAL_CENTER_DY_DEG = 0.45
# 与已检出符头外接框（外扩这么多格）重叠的墨迹块一定是音符本身，排除。
ACCIDENTAL_HEAD_CLEARANCE_DEG = 0.1
# 判横线时每行左右各看 2 格：谱线/加线/横梁在这个跨度里是连续墨迹。
ACCIDENTAL_LINE_SPAN_DEG = 2.0
# "墨迹"取窗口局部背景亮度的一半，且不比页面自适应阈值更松（纸色底纹不是墨迹）。
ACCIDENTAL_CONTRAST = 0.5
# 窗口"背景亮度"取 90 分位：窗口只有 1.1×1.5 格，中位数会被紧贴的记号墨迹拉黑。
ACCIDENTAL_BACKGROUND_PERCENTILE = 90.0

# ---- 字形分类画布 -------------------------------------------------------------------
# 画布锚点 = (字形右边缘 x, 音高 y)：向左 1.55 格、向右 0.2 格、向上 1.95 格、向下 1.6 格；
# 真图降号从音高 y 向上 1.72 格、向下 0.70 格，升号/还原号上下各约 1.4 格。
GLYPH_PATCH_LEFT_DEG = 1.55
GLYPH_PATCH_RIGHT_DEG = 0.20
GLYPH_PATCH_UP_DEG = 1.95
GLYPH_PATCH_DOWN_DEG = 1.60
# 谱线行按"忽略掩码"处理：±0.06 格内的行权重 0（真图谱线加抗锯齿约 5 px，再宽会切掉竖笔）。
STAFF_LINE_IGNORE_DEG = 0.06
# 忽略带再各留 1 px，吸收行坐标取整误差。
LINE_IGNORE_EXTRA_PX = 1
# 模板按 3 倍超采样再缩小，近似抗锯齿（真图线条不是硬边）。
TEMPLATE_SUPERSAMPLE = 3
# 二值化"有墨"的灰度线：与 heads 的 `PATCH_INK_LEVEL` 同一口径。
INK_LEVEL = 0.5
# 多尺度/平移扫描：不同刻印的临时记号字高 2.4–3.0 格，所以缩放扫 ±16%、平移扫 ±0.2 格。
GLYPH_SCALES = (0.82, 0.92, 1.0, 1.08, 1.16)
GLYPH_OFFSETS_DEG = (-0.20, -0.10, 0.0, 0.10, 0.20)
# 竖笔结构校验：以"画布里最长的一列墨量"为参照——墨量 ≥ 最长列 72% 的列算一根竖笔
# （用最长列而不是字高做参照，是因为字形紧贴邻字时墨迹行跨度会被邻字撑大）。
TALL_STROKE_RATIO = 0.72
# 相邻几列算同一根竖笔（真图竖笔宽 4 px 上下，抗锯齿会让边缘列断开 1–2 列）。
STROKE_COLUMN_MERGE_PX = 2
# 字形整体尺寸范围（格）：临时记号行/列跨度 2.2–3.2；宽度只量"有实质墨量的列"。
GLYPH_MIN_HEIGHT_DEG = 2.0
GLYPH_MAX_HEIGHT_DEG = 3.4
GLYPH_MAX_WIDTH_DEG = 1.35
# "实质墨量列" = 列墨量 ≥ 最长列 35% 的列（邻字的碎边不够）。
SUBSTANTIAL_COLUMN_FRAC = 0.35
# 单根竖笔的宽度范围（格）：真图 0.11–0.20。
STROKE_MIN_WIDTH_DEG = 0.06
STROKE_MAX_WIDTH_DEG = 0.40
# 竖笔中心相对锚点的 x 范围（格）：三类的竖笔都落在锚点左侧 0.2–1.0 格内。
STROKE_X_MIN_DEG = -1.15
STROKE_X_MAX_DEG = -0.05
# 两根竖笔"齐平"的容差（格）：真图升号上下端差 0.17–0.20，还原号差 0.56–0.62。
STROKE_ALIGN_TOL_DEG = 0.30
# 两根竖笔"错位"（还原号）的上下端差下限（格）。
STROKE_OFFSET_MIN_DEG = 0.40
# 模板分下限：降号模板（弧肚是解析近似）比升/还原号低一档，所以单独定。
FLAT_NCC_MIN = 0.42
SHARP_NCC_MIN = 0.55
NATURAL_NCC_MIN = 0.55

KIND_SHARP = "sharp"
KIND_FLAT = "flat"
KIND_NATURAL = "natural"
KIND_UNKNOWN = "unknown"
KINDS = (KIND_SHARP, KIND_FLAT, KIND_NATURAL)

# ---- 解析几何模板（单位：格，坐标相对锚点 = 字形右边缘 x / 音高 y）--------------------
# 降号：竖笔 + 弧肚（外椭圆填、内椭圆挖出白色钮孔）。数值是真图 4 个音符区降号的中位数。
FLAT_SHAPE = {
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
# 升号：两条平行竖笔 + 两条右上翘的横笔（真图 7 个样本一致：字高 2.79、竖笔宽 0.113）。
SHARP_SHAPE = {
    "bar_x": (-0.99, -0.03),
    "bar_ys": (-0.51, 0.47),
    "bar_slope": 0.35,
    "bar_t": 0.28,
    "strokes": (
        (-0.75, -1.23, 1.37, 0.113),
        (-0.27, -1.40, 1.17, 0.113),
    ),
}
# 还原号：两根上下错位的竖笔 + 两条右上翘的横笔（真图 2 个样本：字高 2.70、错位 0.62 格）。
NATURAL_SHAPE = {
    "bar_x": (-0.68, -0.03),
    "bar_ys": (-0.48, 0.45),
    "bar_slope": 0.35,
    "bar_t": 0.28,
    "strokes": (
        (-0.62, -1.35, 0.76, 0.14),
        (-0.08, -0.73, 1.32, 0.14),
    ),
}


def extract_patch(
    arr: np.ndarray,
    deg: float,
    anchor_x: float,
    anchor_y: float,
    staff_lines: list[float],
) -> tuple[np.ndarray, np.ndarray, int, int]:
    """取分类画布：墨迹强度 patch（0=白纸、1=纯黑）、权重（谱线行 0）与画布左上角坐标。"""
    width = int(round((GLYPH_PATCH_LEFT_DEG + GLYPH_PATCH_RIGHT_DEG) * deg))
    height = int(round((GLYPH_PATCH_UP_DEG + GLYPH_PATCH_DOWN_DEG) * deg))
    x0 = int(round(anchor_x - GLYPH_PATCH_LEFT_DEG * deg))
    y0 = int(round(anchor_y - GLYPH_PATCH_UP_DEG * deg))
    page_height, page_width = arr.shape
    patch = np.zeros((height, width), np.float32)
    sx0, sy0 = max(0, x0), max(0, y0)
    sx1, sy1 = min(page_width, x0 + width), min(page_height, y0 + height)
    if sx1 > sx0 and sy1 > sy0:
        sub = (255.0 - arr[sy0:sy1, sx0:sx1].astype(np.float32)) / 255.0
        patch[sy0 - y0 : sy1 - y0, sx0 - x0 : sx1 - x0] = sub
    weights = np.ones((height, width), np.float32)
    tol = int(np.ceil(STAFF_LINE_IGNORE_DEG * deg)) + LINE_IGNORE_EXTRA_PX
    for line in staff_lines:
        row = line - y0
        lo = max(0, int(np.floor(row)) - tol)
        hi = min(height, int(np.ceil(row)) + tol + 1)
        if hi > lo:
            weights[lo:hi, :] = 0.0
    return patch, weights, x0, y0


def render_template(
    shape: dict, deg: float, scale: float, size: tuple[int, int]
) -> np.ndarray:
    """把解析几何字形画进与画布同尺寸的模板图（1 = 墨迹）。"""
    height, width = size
    supersample = TEMPLATE_SUPERSAMPLE
    big = np.zeros((height * supersample, width * supersample), np.float32)
    anchor_col = width - int(round(GLYPH_PATCH_RIGHT_DEG * deg))
    anchor_row = int(round(GLYPH_PATCH_UP_DEG * deg))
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


def masked_ncc(template: np.ndarray, patch: np.ndarray, weights: np.ndarray) -> float:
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


def template_scores(
    arr: np.ndarray, deg: float, anchor_x: float, anchor_y: float,
    staff_lines: list[float],
) -> tuple[dict[str, float], np.ndarray, np.ndarray, int, int]:
    """三类模板的最高掩码 NCC（多尺度 + 平移扫描），顺带交回最优锚点处的画布。"""
    width = int(round((GLYPH_PATCH_LEFT_DEG + GLYPH_PATCH_RIGHT_DEG) * deg))
    height = int(round((GLYPH_PATCH_UP_DEG + GLYPH_PATCH_DOWN_DEG) * deg))
    shapes = {KIND_FLAT: FLAT_SHAPE, KIND_SHARP: SHARP_SHAPE, KIND_NATURAL: NATURAL_SHAPE}
    scores = {kind: -1.0 for kind in KINDS}
    best_patch = np.zeros((height, width), np.float32)
    best_weights = np.ones((height, width), np.float32)
    best_origin = (0, 0)
    best_score = -1.0
    for scale in GLYPH_SCALES:
        rendered = {
            kind: render_template(shape, deg, scale, (height, width))
            for kind, shape in shapes.items()
        }
        for dx_deg in GLYPH_OFFSETS_DEG:
            for dy_deg in GLYPH_OFFSETS_DEG:
                patch, weights, x0, y0 = extract_patch(
                    arr, deg, anchor_x + dx_deg * deg, anchor_y + dy_deg * deg, staff_lines
                )
                for kind, template in rendered.items():
                    score = masked_ncc(template, patch, weights)
                    if score > scores[kind]:
                        scores[kind] = score
                    if score > best_score:
                        best_score = score
                        best_patch = patch
                        best_weights = weights
                        best_origin = (x0, y0)
    return scores, best_patch, best_weights, best_origin[0], best_origin[1]


def clusters(indices: list[int]) -> list[list[int]]:
    """把相邻（间隔 ≤ `STROKE_COLUMN_MERGE_PX` 列）的列号分成一簇。"""
    if not indices:
        return []
    groups = [[indices[0]]]
    for value in indices[1:]:
        if value - groups[-1][-1] <= STROKE_COLUMN_MERGE_PX:
            groups[-1].append(value)
        else:
            groups.append([value])
    return groups


def vertical_strokes(
    patch: np.ndarray, weights: np.ndarray, deg: float,
    anchor_x: float, anchor_y: float, origin_x: int, origin_y: int,
) -> tuple[list[dict], float, float]:
    """量画布里的竖笔结构与字形尺寸（全部折成格，相对锚点）。

    返回 (竖笔列表, 字形高, 字形宽)；竖笔每项是 {"x", "width", "top", "bottom"}（相对锚点）。
    """
    ink = (patch > INK_LEVEL) & (weights > 0)
    _rows, cols = ink.shape
    if not ink.any():
        return [], 0.0, 0.0
    column_counts = ink.sum(axis=0)
    tallest = float(column_counts.max())
    if tallest <= 0.0:
        return [], 0.0, 0.0
    # 字宽只量"有实质墨量的列"：紧贴的左邻字形只有一点碎边进来，不该把字宽撑到画布宽。
    substantial = np.nonzero(column_counts >= SUBSTANTIAL_COLUMN_FRAC * tallest)[0]
    glyph_width = float(substantial[-1] - substantial[0] + 1) if len(substantial) else 0.0
    tall = [
        column for column in range(cols)
        if column_counts[column] >= TALL_STROKE_RATIO * tallest
    ]
    anchor_col = anchor_x - origin_x
    anchor_row = anchor_y - origin_y
    strokes: list[dict] = []
    for group in clusters(tall):
        sub = ink[:, group]
        sub_rows = np.nonzero(sub.any(axis=1))[0]
        width_deg = (group[-1] - group[0] + 1) / deg
        if not (STROKE_MIN_WIDTH_DEG <= width_deg <= STROKE_MAX_WIDTH_DEG):
            continue
        center_deg = (sum(group) / len(group) - anchor_col) / deg
        if not (STROKE_X_MIN_DEG <= center_deg <= STROKE_X_MAX_DEG):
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
    scores, patch, weights, origin_x, origin_y = template_scores(
        arr, deg, anchor_x, anchor_y, staff_lines
    )
    strokes, glyph_height, glyph_width = vertical_strokes(
        patch, weights, deg, anchor_x, anchor_y, origin_x, origin_y
    )
    best_kind = max(scores, key=lambda kind: scores[kind])
    best_score = scores[best_kind]

    if not (GLYPH_MIN_HEIGHT_DEG <= glyph_height <= GLYPH_MAX_HEIGHT_DEG):
        return KIND_UNKNOWN, best_score
    if glyph_width > GLYPH_MAX_WIDTH_DEG:
        return KIND_UNKNOWN, best_score

    if len(strokes) == 1:
        # 一根竖笔 = 降号（真图降号只有一根全高竖笔，弧肚的右壁墨量不到字高的 55%）。
        if scores[KIND_FLAT] >= FLAT_NCC_MIN:
            return KIND_FLAT, scores[KIND_FLAT]
        return KIND_UNKNOWN, best_score

    if len(strokes) == 2:
        first, second = sorted(strokes, key=lambda stroke: stroke["x"])
        top_offset = abs(first["top"] - second["top"])
        bottom_offset = abs(first["bottom"] - second["bottom"])
        if top_offset <= STROKE_ALIGN_TOL_DEG and bottom_offset <= STROKE_ALIGN_TOL_DEG:
            # 两根竖笔齐平 = 升号。
            if scores[KIND_SHARP] >= SHARP_NCC_MIN:
                return KIND_SHARP, scores[KIND_SHARP]
            return KIND_UNKNOWN, best_score
        if max(top_offset, bottom_offset) >= STROKE_OFFSET_MIN_DEG:
            # 两根竖笔上下错位 = 还原号。
            if scores[KIND_NATURAL] >= NATURAL_NCC_MIN:
                return KIND_NATURAL, scores[KIND_NATURAL]
            return KIND_UNKNOWN, best_score
        return KIND_UNKNOWN, best_score

    return KIND_UNKNOWN, best_score
