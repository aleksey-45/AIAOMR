"""符头模板：§5.2 固定常量、解析几何模板的生成（R-12）；模板不依赖任何字体文件与绝对
像素偏移，尺寸一律以格（deg）表达（SP-06）。
"""

from __future__ import annotations

from functools import lru_cache

import cv2
import numpy as np

# ---- §5.2 登记的固定常量（改这些先改规格）-------------------------------------
# 搜索带：五条谱线上下各 2.5 格（R-12，只限候选中心，模板窗口不按带边界裁剪）。
BAND_PAD_DEG = 2.5
# 模板生成：宽 0.5/0.55/0.6 × 2 格、高 0.4/0.45/0.5 × 2 格、四个倾角（R-12、§5.2）。
HEAD_WIDTH_SCALES = (0.5, 0.55, 0.6)
HEAD_HEIGHT_SCALES = (0.4, 0.45, 0.5)
HEAD_ANGLES_DEG = (-25.0, -15.0, -5.0, 0.0)
# 候选外接框尺寸范围：宽 0.7–1.6 格、高 0.5–1.6 格（§5.2）。
HEAD_MIN_WIDTH_DEG = 0.7
HEAD_MAX_WIDTH_DEG = 1.6
HEAD_MIN_HEIGHT_DEG = 0.5
HEAD_MAX_HEIGHT_DEG = 1.6
# 线/间位置容差：0.25 半格，半格 = deg/2（SP-02）。
GRID_TOL_HALF = 0.25
# 模板分下限 0.70，低于即弃（§5.2）。
NCC_MIN = 0.70
# x 方向去重间距 0.8 格（§5.2）。
NMS_DX_DEG = 0.8
# 窄窗二次扫描（R-20 缺口补扫）的 (x,y) 双条件去重：全局 x-NMS 会把同 x 上下叠置的
# （和弦/八度）当重复吃掉。只用于 `find_noteheads_in_window(stack_aware=True)`。
ONSET_STACK_DX_DEG = 0.4
ONSET_STACK_DY_DEG = 0.4
# R-20 补充 anchor 窗口的宽度例外：邻头贴连把量宽撑大时保留位置、宽度截回验收上界（最多 3.0 格）。
ONSET_MERGED_WIDTH_MAX_DEG = 3.0
# 加线感知动态带（R-12）：每根加线的局部条带 x ±1.0 格、候选中心 y ±0.8 格；ROI 另加模板半高。
LEDGER_SCAN_PAD_X_DEG = 1.0
LEDGER_SCAN_PAD_Y_DEG = 0.8
# 基础带与加线条带两批扫描结果按 (x, y) 合并的容差：只留浮点/取整余量。
DEDUP_EPS_DEG = 0.05

# ---- 实现用的形状常量（比例，不是像素偏移）：空心符头的环宽 = 真图描边约 4 px（deg=17 时 ≈0.24 格）。
HEAD_RING_DEG = 0.24
# 空心两族（gallery 刻印实测）：whole 宽 1.60–1.72 × 高 0.98–1.00、内孔 0.72×0.76；minim 宽
# 1.18–1.32 × 高 0.88–0.92、透镜孔 1.02×0.46。都是"外椭圆墨 − 内椭圆白"的整窗字形。
HOLLOW_WHOLE_SHAPES_DEG = ((1.60, 0.98), (1.72, 1.00))  # (宽, 高)
HOLLOW_WHOLE_HOLE_DEG = (0.72, 0.76)
HOLLOW_WHOLE_ANGLES_DEG = (-4.0, 0.0, 4.0)
HOLLOW_MINIM_SHAPES_DEG = ((1.26, 0.88), (1.32, 0.92))
HOLLOW_MINIM_HOLE_DEG = (1.02, 0.46)
HOLLOW_MINIM_ANGLES_DEG = (-32.0, -28.0, -24.0)
# 二分音符落在谱线/加线上时线从空心字形中间穿过；模板里也带上那条横线（线厚 0.06 格）。
HOLLOW_ONLINE_LINE_DEG = 0.06
# 空心模板分下限：透镜孔字形是解析近似（真图实测最高约 0.67）；实心与原空心环仍用 `NCC_MIN`。
HOLLOW_NCC_MIN = 0.65
# 空心候选测量窗 1.9 格、宽度验收上限 2.1 格：紧贴的附点/符干/临时记号会把量宽撑大（真图 ≈1.95 格）。
HOLLOW_MAX_WIDTH_DEG = 1.9
HOLLOW_ACCEPT_WIDTH_DEG = 2.1
# 实心/空心最高分差小于该比例判不准 → `filled=None`，位置照留（不猜）。
HEAD_FILL_MARGIN = 0.02
# 峰值的局部极大窗口：比相邻符头的最小间距小、比同一符头的模板抖动大。
HEAD_PEAK_WIN_DEG = 0.35
# 模板窗口内的形状校验：墨量占比太高是休止横条/粗横梁、太低是谱线/空白，外接框太扁太窄是符干/横梁。
PATCH_MIN_INK = 0.30
PATCH_MAX_INK = 0.88
PATCH_MIN_SPAN = 0.60
# 二值化"有墨"的灰度线：模板与符头都是深色，取墨迹强度的一半。
PATCH_INK_LEVEL = 0.5


def ellipse_template(
    width: float,
    height: float,
    angle: float,
    ring: float | None = None,
    hole: tuple[float, float] | None = None,
) -> np.ndarray:
    """解析几何生成模板：实心椭圆、椭圆环（`ring` = 环宽）或"实心椭圆挖椭圆孔"；
    `width`/`height` 是长短轴，画布按旋转后外接框取，保证椭圆不被裁掉。"""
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


@lru_cache(maxsize=8)
def templates(deg: float) -> list[tuple[bool, np.ndarray, float]]:
    """全部模板：`(实心?, 模板, 该模板的 NCC 下限)`。

    实心走原口径；空心 = 椭圆环 + 两族刻印字形（whole 宽薄环 / minim 透镜孔），
    后两族是解析近似、用单独一档分下限。"""
    ring = HEAD_RING_DEG * deg
    result: list[tuple[bool, np.ndarray, float]] = []
    for filled in (True, False):
        for width_scale in HEAD_WIDTH_SCALES:
            for height_scale in HEAD_HEIGHT_SCALES:
                width = width_scale * 2.0 * deg
                height = height_scale * 2.0 * deg
                for angle in HEAD_ANGLES_DEG:
                    template = ellipse_template(
                        width, height, angle, None if filled else ring
                    )
                    result.append((filled, template, NCC_MIN))
    whole_hole = (HOLLOW_WHOLE_HOLE_DEG[0] * deg, HOLLOW_WHOLE_HOLE_DEG[1] * deg)
    for width_deg, height_deg in HOLLOW_WHOLE_SHAPES_DEG:
        for angle in HOLLOW_WHOLE_ANGLES_DEG:
            template = ellipse_template(
                width_deg * deg, height_deg * deg, angle, hole=whole_hole
            )
            result.append((False, template, HOLLOW_NCC_MIN))
    minim_hole = (HOLLOW_MINIM_HOLE_DEG[0] * deg, HOLLOW_MINIM_HOLE_DEG[1] * deg)
    line_rows = max(1, int(round(HOLLOW_ONLINE_LINE_DEG * deg)))
    for width_deg, height_deg in HOLLOW_MINIM_SHAPES_DEG:
        for angle in HOLLOW_MINIM_ANGLES_DEG:
            template = ellipse_template(
                width_deg * deg, height_deg * deg, angle, hole=minim_hole
            )
            result.append((False, template, HOLLOW_NCC_MIN))
            # 落在谱线/加线上的二分音符：线从字形中间穿过，模板里也带上这条横线。
            on_line = template.copy()
            centre_row = int(round((on_line.shape[0] - 1) / 2.0))
            half = line_rows // 2
            on_line[max(0, centre_row - half) : centre_row - half + line_rows, :] = 1.0
            result.append((False, on_line, HOLLOW_NCC_MIN))
    return result

#: T29 裁剪表：54=全实心(0–35)+全空心(72–89)；ND golden 等价（22/19 子集会改 Candidate 中心）。
SCAN_TEMPLATE_INDICES = tuple(range(0, 36)) + tuple(range(72, 90))


def templates_for_scan(deg: float) -> list[tuple[bool, np.ndarray, float]]:
    """base band 扫描用的确定性子集（54 个，表见 `SCAN_TEMPLATE_INDICES`）；全表仍 90 个。"""
    all_templates = templates(deg)
    return [all_templates[index] for index in SCAN_TEMPLATE_INDICES]
