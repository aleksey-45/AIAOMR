"""程序路由：机械操作注册表、零成本页面画像与三态读数模式（计划 T1）。

判据与 `cli/stage_read.py::choose_read_mode` 等价；路由只做 op 组合选择，不发模型调用。
"""

from __future__ import annotations

import os
from concurrent.futures import ThreadPoolExecutor
from dataclasses import dataclass, replace
from typing import Any, Sequence

import cv2
import numpy as np

from .locate.page import detection_gray
from .locate.preprocess import adaptive_cut, color_ratio, ink_extents, line_runs
from .locate.staff.shapes import principal_axis
from .preprofile import (
    DESKEW_MAX_ANGLE_DEG,
    DESKEW_TRIGGER_DEG,
    LOWRES_TARGET_MP,
    LOWRES_TRIGGER_MP,
    OP_DESKEW,
    OP_LOWRES,
    PREPROCESS_VERSION,
    PreOp,
    PrePage,
    PreProfile,
    apply_plan,
    measure_preprofile,
    plan_preprocess,
)

#: 读数模式取值；与 `cli/stage_read.py` 的同名常量共用（score/ 不能 import cli/）。
MODE_GEOMETRY = "geometry"
MODE_HYBRID = "hybrid"
MODE_MODEL = "model"

#: 几何可疑比例超过该值整首退回模型逐小节读（RD-14；`cli/stage_read.py::MODEL_FALLBACK_RATIO` re-export）。
MODEL_FALLBACK_RATIO = 0.50


@dataclass(frozen=True)
class OpSpec:
    """一个机械操作：opId、参数 schema、前置操作、回退默认（`None` = 无回退操作）。"""

    op_id: str
    params: dict[str, type]
    requires: tuple[str, ...] = ()
    fallback: str | None = None


_CORE_OPS: tuple[OpSpec, ...] = (
    OpSpec("normalize.detection_gray", {}),
    OpSpec("normalize.adaptive_cut", {}, ("normalize.detection_gray",)),
    OpSpec("locate.systems", {}, ("normalize.adaptive_cut",)),
    OpSpec("locate.measures", {}, ("locate.systems",)),
    OpSpec("locate.headers", {}, ("locate.measures",)),
    OpSpec("read.rhythm_geometry", {}, ("locate.systems",)),
    OpSpec("read.tab_geometry", {}, ("read.rhythm_geometry",)),
    OpSpec("read.model_review", {"maxConcurrency": int}, ("read.tab_geometry",)),
    OpSpec("read.model_all", {}, ("read.tab_geometry",), fallback="read.tab_geometry"),
    OpSpec("reject.unreadable_input", {}),
    OpSpec("reject.budget", {}),
)

#: I3 pre-locate 机械操作：**不属于**读管线 opId 闭集（route AI 不能选它们），
#: 由 `cli/preprocess.py` 按 PreProfile 条件触发；单独登记便于审计/扩展。
_PREPROCESS_OPS: tuple[OpSpec, ...] = (
    OpSpec(OP_DESKEW, {"angleDeg": float}),
    OpSpec(OP_LOWRES, {"targetMp": float}),
)

_GEOMETRY_OPS = tuple(spec.op_id for spec in _CORE_OPS[:7])
_DEFAULT_OPS: dict[str, tuple[str, ...]] = {
    MODE_GEOMETRY: _GEOMETRY_OPS,
    MODE_HYBRID: _GEOMETRY_OPS + ("read.model_review",),
    MODE_MODEL: _GEOMETRY_OPS + ("read.model_all",),
}


class OperationRegistry:
    """闭集操作注册表：未知 opId 一律非法；默认路由按前置条件排序。"""

    @classmethod
    def all(cls) -> tuple[OpSpec, ...]:
        """全部已登记操作，顺序即默认管线的执行顺序。"""
        return _CORE_OPS

    @classmethod
    def preprocess_ops(cls) -> tuple[OpSpec, ...]:
        """pre-locate 机械操作（deskew/lowres）；不是读管线闭集的一部分。"""
        return _PREPROCESS_OPS

    @classmethod
    def resolve(cls, op_id: str) -> OpSpec:
        """按 opId 取登记项；未登记直接抛 `ValueError`（非法 opId）。"""
        for spec in (*_CORE_OPS, *_PREPROCESS_OPS):
            if spec.op_id == op_id:
                return spec
        raise ValueError(f"未登记的机械操作 opId：{op_id!r}")

    @classmethod
    def validate(cls, ops: Sequence[str]) -> tuple[str, ...]:
        """校验一组 opId，返回问题列表；空元组 = 全部合法。"""
        problems: list[str] = []
        for op_id in ops:
            try:
                cls.resolve(op_id)
            except ValueError as exc:
                problems.append(str(exc))
        return tuple(problems)


def default_ops(mode: str) -> tuple[str, ...]:
    """某个读数模式的默认 op 组合（= 当前默认管线）。"""
    return _DEFAULT_OPS[mode]


@dataclass(frozen=True)
class PageProfile:
    """一页（一叠）图的零成本画像：质量轴 + 读数决策计数，全部来自现有 CV 指标。"""

    pages: int = 0
    width: int = 0
    height: int = 0
    megapixels: float = 0.0
    skew_deg: float = 0.0
    color_ratio: float = 0.0
    blur: float = 0.0
    noise: float = 0.0
    staff_line_confidence: float = 0.0
    tab_line_confidence: float = 0.0
    suspicious: int = 0
    total: int = 0

    def with_read_stats(self, suspicious: int, total: int) -> "PageProfile":
        """补上读阶段的决策计数（几何可疑小节数 / 几何读数条数）。"""
        return replace(self, suspicious=suspicious, total=total)

    @classmethod
    def from_counts(cls, suspicious: int = 0, total: int = 0) -> "PageProfile":
        """没有像素画像时只用决策计数（CLI 兼容层与单测用）。"""
        return cls(suspicious=suspicious, total=total)

    def summary(self) -> dict[str, Any]:
        """事件用的扁平摘要（小、平、可直接进 JSON）。"""
        return {
            "pages": self.pages,
            "width": self.width,
            "height": self.height,
            "megapixels": round(self.megapixels, 4),
            "skewDeg": round(self.skew_deg, 4),
            "colorRatio": round(self.color_ratio, 4),
            "blur": round(self.blur, 2),
            "noise": round(self.noise, 6),
            "staffLineConfidence": round(self.staff_line_confidence, 4),
            "tabLineConfidence": round(self.tab_line_confidence, 4),
            "suspicious": self.suspicious,
            "total": self.total,
        }

    @classmethod
    def measure(cls, pageset: Any, images: Sequence[Any],
                facts: Sequence[Any] | None = None) -> "PageProfile":
        """从 `PageSet` + 已解码的 PIL 图量画像；缺页/缺图时返回空画像。

        `facts` 是定位阶段已算好的整页事实（按页序）；某页没有事实（`--resume` 读回、
        旧调用、长度不足）就按旧路径重算，结果与全重算逐字段一致。
        逐页指标互相独立，按页并行（与定位层同口径）；聚合顺序与页序一致，结果可复现。
        """
        pairs = list(zip(pageset.pages, images))
        if not pairs:
            return cls()
        provided = list(facts) if facts is not None else []
        provided.extend([None] * (len(pairs) - len(provided)))
        workers = min(len(pairs), os.cpu_count() or 1)
        with ThreadPoolExecutor(max_workers=workers) as pool:
            per_page = list(pool.map(
                lambda job: _measure_page(*job[0], facts=job[1]), zip(pairs, provided)
            ))
        return cls(
            pages=len(per_page),
            width=max(item["width"] for item in per_page),
            height=max(item["height"] for item in per_page),
            megapixels=max(item["megapixels"] for item in per_page),
            skew_deg=float(np.median([item["skew"] for item in per_page])),
            color_ratio=float(np.mean([item["color"] for item in per_page])),
            blur=float(np.median([item["blur"] for item in per_page])),
            noise=float(np.mean([item["noise"] for item in per_page])),
            staff_line_confidence=float(
                np.mean([item["staff"] for item in per_page])),
            tab_line_confidence=float(np.mean([item["tab"] for item in per_page])),
        )


@dataclass(frozen=True)
class RouteDecision:
    """一次路由决定：模式 + op 组合 + 参数 + 置信度 + 理由/告警。"""

    mode: str
    ops: tuple[str, ...]
    params: dict[str, Any]
    confidence: float
    reasons: tuple[str, ...]
    warnings: tuple[str, ...] = ()

    def payload(self, profile: PageProfile) -> dict[str, Any]:
        """`route.decided` 事件的 data（ops/params/confidence/reasons/profile）。"""
        return {
            "mode": self.mode,
            "ops": list(self.ops),
            "params": dict(self.params),
            "confidence": round(self.confidence, 4),
            "reasons": list(self.reasons),
            "warnings": list(self.warnings),
            "profile": profile.summary(),
        }


def _mode_for(profile: PageProfile, class_hint: int) -> tuple[str, tuple[str, ...]]:
    """复刻旧 `choose_read_mode` 的三态判据，返回 (模式, 理由码)。"""
    if class_hint != 3:
        return MODE_MODEL, ("input_class_not_3",)
    if profile.total <= 0:
        return MODE_MODEL, ("no_measures",)
    if profile.suspicious / profile.total > MODEL_FALLBACK_RATIO:
        return MODE_MODEL, ("suspicious_ratio_above_fallback",)
    if profile.suspicious == 0:
        return MODE_GEOMETRY, ("clean_geometry",)
    return MODE_HYBRID, ("suspicious_measures_need_review",)


def choose_route(
    profile: PageProfile,
    class_hint: int,
    requested_ops: Sequence[str] | None = None,
) -> RouteDecision:
    """按输入类别与可疑比例选模式；请求了非法 opId 时回落默认路由并记 warning。"""
    mode, reasons = _mode_for(profile, class_hint)
    if requested_ops is not None:
        problems = OperationRegistry.validate(requested_ops)
        if problems:
            warnings = tuple(f"机械操作请求非法，回落默认路由：{problem}" for problem in problems)
            return RouteDecision(mode, default_ops(mode), {}, 0.0,
                                 reasons + ("requested_ops_invalid",), warnings)
        return RouteDecision(mode, tuple(requested_ops), {}, 1.0, reasons)
    return RouteDecision(mode, default_ops(mode), {}, 1.0, reasons)


def _measure_page(page: Any, image: Any, facts: Any = None) -> dict[str, Any]:
    """单页画像：有定位阶段事实时只读复用，缺省按旧路径重算整页扫描。"""
    if facts is None:
        arr = detection_gray(image)
        cut = adaptive_cut(arr)
        dark = arr < cut
        runs = line_runs(arr, cut=cut)
        extents = ink_extents(arr, cut=cut)
        color = color_ratio(image, arr)
    else:
        arr, dark, runs, extents = facts.arr, facts.dark, facts.runs, facts.extents
        color = facts.color
    counts = dark.sum(axis=1)
    by_row = {run.row: run for run in runs}
    staff_rows = [int(round(y)) for system in page.systems for y in system.staffLines]
    tab_rows = [int(round(y)) for system in page.systems for y in system.tabLines]
    return {
        "width": int(page.width),
        "height": int(page.height),
        "megapixels": page.width * page.height / 1e6,
        "skew": _skew_deg(dark, runs),
        "color": color,
        "blur": float(cv2.Laplacian(arr, cv2.CV_64F).var()),
        "noise": _isolated_ratio(dark),
        "staff": _line_confidence(by_row, counts, extents, staff_rows),
        "tab": _line_confidence(by_row, counts, extents, tab_rows),
    }


def _skew_deg(dark: np.ndarray, runs: Sequence[Any]) -> float:
    """倾斜：对每条横向墨线的墨迹做主轴线拟合，取主轴角中位数（度）。"""
    angles: list[float] = []
    height = dark.shape[0]
    for run in runs:
        top = max(0, int(run.top))
        bottom = min(height - 1, int(run.bottom))
        ys, xs = np.nonzero(dark[top:bottom + 1])
        if xs.size < 2:
            continue
        angle, _residual, _length = principal_axis(xs, ys + top)
        angles.append(angle)
    return float(np.median(angles)) if angles else 0.0


def _isolated_ratio(dark: np.ndarray) -> float:
    """噪点：四周都没有墨迹的孤立墨点占全部墨迹的比例。"""
    total = int(dark.sum())
    if total == 0:
        return 0.0
    near = np.zeros_like(dark)
    near[1:, :] |= dark[:-1, :]
    near[:-1, :] |= dark[1:, :]
    near[:, 1:] |= dark[:, :-1]
    near[:, :-1] |= dark[:, 1:]
    return float((dark & ~near).sum()) / total


def _line_confidence(
    by_row: dict[int, Any],
    counts: np.ndarray,
    extents: list[int],
    rows: Sequence[int],
) -> float:
    """线组置信度：已配对线行在该行的墨迹覆盖率均值；找不到线行记 0。"""
    values: list[float] = []
    for row in rows:
        run = by_row.get(row)
        if run is None or extents[row] <= 0:
            continue
        values.append(min(1.0, float(counts[row]) / float(extents[row])))
    return float(np.mean(values)) if values else 0.0
