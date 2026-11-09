"""pre-locate 画像与机械操作（I3）：不依赖 `PageSet` 的零成本画像 + deskew/lowres 计划。

定位前只有原图，还没有系统/小节；这里只回答两件事：
1. 这一页的倾斜角、分辨率、彩色比例、模糊、噪点是多少（全部来自现有 CV 函数）；
2. 要不要做机械纠正：`|skew| > 1.0°` → deskew，`MP < 1.6` → LANCZOS 上采样到 1.6MP。

倾斜角口径（与 `PageProfile.skew` 的区别要记住）：
- `principal_axis` 取的是 `abs()`，**没有方向**；倾斜页的 `line_runs` 又基本找不到横向线
  （逐行覆盖率不足），所以 `PageProfile` 的 `_skew_deg` 对倾斜页只能给 0。
- 这里改用"长条连通域碎片逐条 `cv2.fitLine` 取带符号角再取中位"：碎片短但多，中位角实测
  ±0.02°，足够把 2.5° 倾斜转回可定位（误差 >0.04° 时 locate 会掉到 0–1 系统）。
- 对外 `skew_deg` 用"**内容被旋转的角度**"口径（PIL `rotate` 正角=逆时针）：干净页 0，
  `rotate(+2.5°)` 后的页测出约 +2.5；纠正动作就是 `rotate(-skew)`。
"""

from __future__ import annotations

import math
from dataclasses import dataclass
from typing import Any, Sequence

import cv2
import numpy as np
from PIL import Image

from .locate.page import detection_gray
from .locate.preprocess import adaptive_cut, line_runs

#: 画像在长边压缩到这以内再算（全分辨率 detection_gray 在 34MP 页上要 4–7s；缩略图 <0.3s）。
PREPROFILE_MAX_EDGE = 1600
#: 长条碎片过滤：宽度占比、高宽比、面积/宽度比、最少像素点（倾斜页的线会被抗锯齿打碎）。
_LINE_MIN_WIDTH_RATIO = 0.02
_LINE_MAX_HEIGHT_RATIO = 0.35
_LINE_MIN_AREA_RATIO = 0.30
_LINE_MIN_POINTS = 30
#: 只认近水平长线（谱线/小节线/文字基线），超过 10° 的不参与中位数。
_SKEW_MAX_DEG = 10.0
#: 小于该值的估计当 0（干净页必须严格 no-op；像素级抖动不能触发旋转）。
_SKEW_DEADBAND_DEG = 0.20
#: 触发阈值（计划默认）：倾斜 >1.0° 才转；低分辨率 MP <1.6 才上采样。
DESKEW_TRIGGER_DEG = 1.0
DESKEW_MAX_ANGLE_DEG = 5.0
LOWRES_TRIGGER_MP = 1.6
LOWRES_TARGET_MP = 1.6
#: lowres 只对"整页级"图触发：高度 <800 px 的多半是单谱表条/裁片横条，放大不会让
#: locate 更好（裁片自带 `crop.target_mp_min` 上采样），还会改变 profile 尺寸口径。
_LOWRES_MIN_PAGE_HEIGHT = 800
#: 精化搜索：粗估角 ±0.12°、步长 0.01°（实测容差 ±0.04°，0.01 步长留足余量）。
_REFINE_SPAN_DEG = 0.12
_REFINE_STEP_DEG = 0.01
#: 预处理指纹版本：判断 `--resume` 缓存是否还能用时比这个值（口径变了就升版本）。
PREPROCESS_VERSION = "1"

OP_DESKEW = "normalize.deskew"
OP_LOWRES = "normalize.lowres"


@dataclass(frozen=True)
class PrePage:
    """单页 pre-locate 画像；全部数值只用于决策与审计，不参与识别。"""

    index: int
    width: int
    height: int
    megapixels: float
    skew_deg: float
    color_ratio: float
    blur: float
    noise: float


@dataclass(frozen=True)
class PreProfile:
    """一叠（或一张）页的 pre-locate 画像；聚合口径与 `PageProfile` 同向。"""

    pages: tuple[PrePage, ...] = ()

    @property
    def width(self) -> int:
        """最大页宽（像素）。"""
        return max((page.width for page in self.pages), default=0)

    @property
    def height(self) -> int:
        """最大页高（像素）。"""
        return max((page.height for page in self.pages), default=0)

    @property
    def megapixels(self) -> float:
        """最大页的百万像素（低分辨率判定用最差页）。"""
        return max((page.megapixels for page in self.pages), default=0.0)

    @property
    def skew_deg(self) -> float:
        """页倾斜角中位数（内容旋转角口径；干净页 0）。"""
        if not self.pages:
            return 0.0
        return float(np.median([page.skew_deg for page in self.pages]))

    @property
    def color_ratio(self) -> float:
        """彩色覆盖比例均值。"""
        if not self.pages:
            return 0.0
        return float(np.mean([page.color_ratio for page in self.pages]))

    @property
    def blur(self) -> float:
        """清晰度（缩略图 Laplacian 方差）中位数；数值只用于相对比较。"""
        if not self.pages:
            return 0.0
        return float(np.median([page.blur for page in self.pages]))

    @property
    def noise(self) -> float:
        """孤立墨点比例均值。"""
        if not self.pages:
            return 0.0
        return float(np.mean([page.noise for page in self.pages]))

    def summary(self) -> dict[str, Any]:
        """事件用的扁平摘要；`pageSkews` 供 GUI 逐页显示。"""
        return {
            "pages": len(self.pages),
            "width": self.width,
            "height": self.height,
            "megapixels": round(self.megapixels, 4),
            "skewDeg": round(self.skew_deg, 4),
            "colorRatio": round(self.color_ratio, 4),
            "blur": round(self.blur, 2),
            "noise": round(self.noise, 6),
            "pageSkews": [round(page.skew_deg, 3) for page in self.pages],
        }


@dataclass(frozen=True)
class PreOp:
    """一条预处理操作：作用页、opId、参数（角度或目标 MP）。"""

    page: int
    op_id: str
    angle_deg: float | None = None
    target_mp: float | None = None


def _line_quality(gray: np.ndarray, angle_deg: float) -> tuple[int, int]:
    """把缩略灰图转 `angle_deg` 后数横向线 run：`(条数, 总跨度)`，越大越像"线被转正"。"""
    height, width = gray.shape
    matrix = cv2.getRotationMatrix2D((width / 2.0, height / 2.0), float(angle_deg), 1.0)
    rotated = cv2.warpAffine(gray, matrix, (width, height),
                             flags=cv2.INTER_LINEAR, borderValue=255)
    runs = line_runs(rotated, cut=adaptive_cut(rotated))
    return len(runs), sum(run.extent for run in runs)


def _refine_skew_deg(gray: np.ndarray, coarse_skew: float) -> float:
    """按"旋转后横向线检出质量"精化倾斜角（返回内容旋转角口径，与 coarse 同向）。

    粗估（碎片 fitLine 中位角）在真实退化页上可以差 0.05–0.1°，而 locate 的线检测要求
    残余倾斜约 ≤0.04°；这里在 `-coarse ± 0.12°` 内以 0.01° 步长搜索，取"检出线 run 最多、
    总跨度最长"的角度（实测真实退化页峰值正好在 -2.50°，恢复 7 系统）。
    """
    coarse_correction = -coarse_skew
    best_score: tuple[int, int] = (-1, -1)
    best_angles: list[float] = []
    steps = int(round(2 * _REFINE_SPAN_DEG / _REFINE_STEP_DEG))
    for step in range(steps + 1):
        correction = coarse_correction - _REFINE_SPAN_DEG + step * _REFINE_STEP_DEG
        score = _line_quality(gray, correction)
        if score > best_score:
            best_score, best_angles = score, [correction]
        elif score == best_score:
            best_angles.append(correction)
    if not best_angles:
        return coarse_skew
    return round(-float(np.mean(best_angles)), 3)


def _run_skew_deg(gray: np.ndarray, cut: float) -> float | None:
    """干净页主路径：按 `line_runs` 检出的横向线逐条 fitLine 取带符号中位角。

    干净页的谱线/TAB 线逐行覆盖率足够 → 每一条线都有自己的 run；倾斜页 coverage 掉到
    阈值以下 → 返回 None 交给碎片估计。这条路径保证干净页 skew 严格 0（no-op 前提）。
    """
    runs = line_runs(gray, cut=cut)
    if len(runs) < 2:
        return None
    height = gray.shape[0]
    dark = gray < cut
    angles: list[float] = []
    for run in runs:
        top = max(0, int(run.top))
        bottom = min(height - 1, int(run.bottom))
        ys, xs = np.nonzero(dark[top:bottom + 1])
        if xs.size < 10:
            continue
        points = np.column_stack([xs, ys + top]).astype(np.float32)
        vx, vy, _x0, _y0 = (
            float(value) for value in cv2.fitLine(points, cv2.DIST_L2, 0, 0.01, 0.01).ravel()
        )
        if vx < 0:
            vx, vy = -vx, -vy
        line_deg = float(np.degrees(np.arctan2(vy, vx)))
        if abs(line_deg) <= _SKEW_MAX_DEG:
            angles.append(line_deg)
    if not angles:
        return None
    skew = -float(np.median(angles))
    if abs(skew) < _SKEW_DEADBAND_DEG:
        return 0.0
    return round(skew, 3)


def _fragment_skew(gray: np.ndarray) -> tuple[float, int, float]:
    """长条连通域碎片逐条 fitLine 的带符号中位角：返回 (skew, 碎片数, MAD°)。

    倾斜页的线被抗锯齿打碎、`line_runs` 检不出；这里按"碎片短但多"的中位角估计。
    只有 ≥2 条碎片且 MAD ≤2° 才可信（碎片太少/太散时返回 0，不猜）。
    """
    height, width = gray.shape
    scale = min(1.0, PREPROFILE_MAX_EDGE / float(max(height, width)))
    if scale < 1.0:
        small = cv2.resize(gray, (max(1, round(width * scale)), max(1, round(height * scale))),
                           interpolation=cv2.INTER_AREA)
    else:
        small = gray
    ink = (small < adaptive_cut(small)).astype(np.uint8)
    count, labels, stats, _centroids = cv2.connectedComponentsWithStats(ink, connectivity=8)
    image_width = small.shape[1]
    entries: list[tuple[float, int, int]] = []
    for index in range(1, count):
        _left, _top, comp_width, comp_height, area = stats[index]
        if comp_width < max(20.0, _LINE_MIN_WIDTH_RATIO * image_width):
            continue
        if comp_height > _LINE_MAX_HEIGHT_RATIO * comp_width:
            continue
        if area < _LINE_MIN_AREA_RATIO * comp_width:
            continue
        ys, xs = np.nonzero(labels == index)
        if xs.size < _LINE_MIN_POINTS:
            continue
        points = np.column_stack([xs, ys]).astype(np.float32)
        vx, vy, _x0, _y0 = (
            float(value) for value in cv2.fitLine(points, cv2.DIST_L2, 0, 0.01, 0.01).ravel()
        )
        if vx < 0:
            vx, vy = -vx, -vy
        line_deg = float(np.degrees(np.arctan2(vy, vx)))
        if abs(line_deg) <= _SKEW_MAX_DEG:
            entries.append((line_deg, int(comp_width), int(comp_height)))
    if not entries:
        return 0.0, 0, 0.0
    if len(entries) == 1:
        angle, comp_width, comp_height = entries[0]
        if comp_width < 0.30 * image_width or comp_height > 0.20 * comp_width:
            return 0.0, 1, 0.0
        skew = -angle
        return (0.0, 1, 0.0) if abs(skew) < _SKEW_DEADBAND_DEG else (round(skew, 3), 1, 0.0)
    angles = [entry[0] for entry in entries]
    median = float(np.median(angles))
    mad = float(np.median([abs(angle - median) for angle in angles]))
    if mad > 2.0:
        return 0.0, len(angles), mad
    skew = -median
    if abs(skew) < _SKEW_DEADBAND_DEG:
        return 0.0, len(angles), mad
    return round(skew, 3), len(angles), mad


def _fragment_skew_deg(gray: np.ndarray) -> float:
    """兼容旧签名：只返回碎片估计的倾斜角。"""
    return _fragment_skew(gray)[0]


def _isolated_ratio(dark: np.ndarray) -> float:
    """噪点：四周都没有墨迹的孤立墨点占全部墨迹比例（与 PageProfile 同口径）。"""
    total = int(dark.sum())
    if total == 0:
        return 0.0
    near = np.zeros_like(dark)
    near[1:, :] |= dark[:-1, :]
    near[:-1, :] |= dark[1:, :]
    near[:, 1:] |= dark[:, :-1]
    near[:, :-1] |= dark[:, 1:]
    return float((dark & ~near).sum()) / total


def measure_preprofile(images: Sequence[Image.Image]) -> PreProfile:
    """逐页量 pre-locate 画像（缩略图口径；确定性、无模型、无 IO）。"""
    pages: list[PrePage] = []
    for index, image in enumerate(images):
        width, height = image.size
        scale = min(1.0, PREPROFILE_MAX_EDGE / float(max(width, height)))
        # 已是 RGB 就不做整页 convert("RGB") 拷贝（34.8MP ≈ 40ms/页）；非 RGB 仍统一转换，
        # 像素与旧路径逐字节相同（convert("RGB") 对 RGB 图只是拷贝）。
        source = image if image.mode == "RGB" else image.convert("RGB")
        if scale < 1.0:
            small_image = source.resize(
                (max(1, round(width * scale)), max(1, round(height * scale))),
                Image.BILINEAR)
        else:
            small_image = source
        gray = detection_gray(small_image)
        cut = adaptive_cut(gray)
        dark = gray < cut
        rgb = np.asarray(small_image)
        # uint8 上 max-min 与 ptp 逐元素等价（差值 ≤255 不会溢出），但比 np.ptp 快得多；
        # 布尔结果与浮点均值都与旧写法逐位相同（T23b，等价门用 ND golden 钉住）。
        chroma_gt = (rgb.max(axis=2) - rgb.min(axis=2)) > 40
        run_skew = _run_skew_deg(gray, cut)
        skew = run_skew if run_skew is not None else _fragment_skew_deg(gray)
        if DESKEW_TRIGGER_DEG < abs(skew) <= DESKEW_MAX_ANGLE_DEG:
            # 只有确实要旋转的页才付精化成本；干净页保持纯碎片估计（严格 0 → no-op）。
            skew = _refine_skew_deg(gray, skew)
        pages.append(PrePage(
            index=index,
            width=int(width),
            height=int(height),
            megapixels=width * height / 1e6,
            skew_deg=skew,
            color_ratio=float((chroma_gt & (gray != 255)).mean()),
            blur=float(cv2.Laplacian(gray.astype(np.float32), cv2.CV_32F).var()),
            noise=_isolated_ratio(dark),
        ))
    return PreProfile(pages=tuple(pages))


def plan_preprocess(profile: PreProfile) -> tuple[PreOp, ...]:
    """按画像给每页排机械操作；干净页返回空元组（严格 no-op）。"""
    ops: list[PreOp] = []
    for page in profile.pages:
        if page.megapixels < LOWRES_TRIGGER_MP and page.height >= _LOWRES_MIN_PAGE_HEIGHT:
            ops.append(PreOp(page=page.index, op_id=OP_LOWRES, target_mp=LOWRES_TARGET_MP))
        if DESKEW_TRIGGER_DEG < abs(page.skew_deg) <= DESKEW_MAX_ANGLE_DEG:
            ops.append(PreOp(page=page.index, op_id=OP_DESKEW,
                             angle_deg=round(-page.skew_deg, 2)))
    return tuple(ops)


def _upscale(image: Image.Image, target_mp: float) -> Image.Image:
    width, height = image.size
    megapixels = width * height / 1e6
    if megapixels >= target_mp:
        return image
    factor = math.sqrt(target_mp / megapixels)
    return image.convert("RGB").resize(
        (max(1, math.ceil(width * factor)), max(1, math.ceil(height * factor))),
        Image.LANCZOS)


def _deskew(image: Image.Image, angle_deg: float) -> Image.Image:
    return image.convert("RGB").rotate(
        float(angle_deg), resample=Image.BICUBIC, expand=True, fillcolor="white")


def apply_plan(images: Sequence[Image.Image], ops: Sequence[PreOp]) -> list[Image.Image]:
    """执行预处理计划（纯函数：返回新列表，不改入参）；同页多操作按计划顺序叠加。"""
    result = [image.convert("RGB") if image.mode != "RGB" else image for image in images]
    for op in ops:
        image = result[op.page]
        if op.op_id == OP_LOWRES and op.target_mp is not None:
            result[op.page] = _upscale(image, op.target_mp)
        elif op.op_id == OP_DESKEW and op.angle_deg is not None:
            result[op.page] = _deskew(image, op.angle_deg)
        else:  # 未知 opId 不猜，保持原图
            continue
    return result
