"""程序路由：机械操作注册表、零成本页面画像与三态读数模式（计划 T1）。

判据与 `cli/stage_read.py::choose_read_mode` 等价；路由只做 op 组合选择，不发模型调用。
"""

from __future__ import annotations

import os
from collections.abc import Sequence
from concurrent.futures import ThreadPoolExecutor
from dataclasses import dataclass, replace
from typing import Any

import cv2
import numpy as np

from .locate.page import detection_gray
from .locate.preprocess import adaptive_cut, color_ratio, ink_extents, line_runs
from .locate.staff.shapes import principal_axis
from .preprofile import (
    OP_DESKEW,
    OP_LOWRES,
    PREPROCESS_VERSION,
    PreProfile,
    isolated_ratio,
    measure_preprofile,
    plan_preprocess,
)

#: 读数模式取值；与 `cli/stage_read.py` 的同名常量共用（score/ 不能 import cli/）。
MODE_GEOMETRY = "geometry"
MODE_HYBRID = "hybrid"
MODE_MODEL = "model"

#: 几何可疑比例超过该值整首退回模型逐小节读（RD-14；`cli/stage_read.py::MODEL_FALLBACK_RATIO` re-export）。
MODEL_FALLBACK_RATIO = 0.50

#: 请求的 op 组合缺前置、按 `OpSpec.fallback` 降级后的路由置信度（合法请求 1.0，彻底回落 0.0）。
_REQUESTED_FALLBACK_CONFIDENCE = 0.5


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
_CORE_IDS = frozenset(spec.op_id for spec in _CORE_OPS)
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
        """校验一组读管线 opId（闭集 + 前置），返回问题列表；空元组 = 全部合法。

        前置必须出现在依赖它的操作**之前**（顺序即执行顺序）；缺前置的 op 视为非法并给出
        明确 reason。pre-locate 操作（deskew/lowres）不属于读管线闭集，同样非法。
        """
        problems: list[str] = []
        provided: set[str] = set()
        for op_id in ops:
            try:
                spec = cls.resolve(op_id)
            except ValueError as exc:
                problems.append(str(exc))
                continue
            if spec.op_id not in _CORE_IDS:
                problems.append(f"机械操作 {op_id!r} 不属于读管线闭集")
                continue
            missing = [required for required in spec.requires if required not in provided]
            if missing:
                problems.append(
                    f"机械操作 {op_id!r} 缺少前置操作（必须更早出现）：{'、'.join(missing)}")
            provided.add(op_id)
        return tuple(problems)

    @classmethod
    def apply_fallbacks(cls, ops: Sequence[str]) -> tuple[tuple[str, ...], tuple[str, ...]]:
        """把前置完全不在组合里、且有 `OpSpec.fallback` 的 op 换成回退操作。

        返回 (新组合, 回退说明)。回退优先于补前置：声明了 `fallback` 的操作说明它缺证据时
        有明确的降级路径（例如 `read.model_all` → `read.tab_geometry`），不替它补前置。
        前置只是顺序不对的 op 不替换，交给 `complete` 按注册表顺序补全。
        """
        provided = set(ops)
        replaced: dict[str, str] = {}
        for op_id in dict.fromkeys(ops):
            try:
                spec = cls.resolve(op_id)
            except ValueError:
                continue
            if spec.op_id not in _CORE_IDS or spec.fallback is None:
                continue
            if all(required in provided for required in spec.requires):
                continue
            replaced[op_id] = spec.fallback
        if not replaced:
            return tuple(ops), ()
        chosen = {op for op in ops if op not in replaced} | set(replaced.values())
        ordered = tuple(spec.op_id for spec in _CORE_OPS if spec.op_id in chosen)
        notes = tuple(f"{source} 缺少前置，按回退改用 {target}"
                      for source, target in replaced.items())
        return ordered, notes

    @classmethod
    def complete(cls, ops: Sequence[str]) -> tuple[tuple[str, ...], tuple[str, ...]]:
        """按注册表顺序补齐缺失前置；返回 (补全后的组合, 新加上的 opId)。

        只补前置、不删请求里的任何 op；未登记或非读管线 op 原样返回（交给 `validate` 报）。
        补全后按注册表顺序重排去重，保证前置总在依赖它的操作之前。
        """
        requested = set(ops)
        chosen: set[str] = set()
        pending = list(dict.fromkeys(ops))
        while pending:
            op_id = pending.pop(0)
            if op_id in chosen:
                continue
            try:
                spec = cls.resolve(op_id)
            except ValueError:
                return tuple(ops), ()
            if spec.op_id not in _CORE_IDS:
                return tuple(ops), ()
            pending.extend(required for required in spec.requires if required not in chosen)
            chosen.add(op_id)
        ordered = tuple(spec.op_id for spec in _CORE_OPS if spec.op_id in chosen)
        added = tuple(op_id for op_id in ordered if op_id not in requested)
        return ordered, added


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

    def with_read_stats(self, suspicious: int, total: int) -> PageProfile:
        """补上读阶段的决策计数（几何可疑小节数 / 几何读数条数）。"""
        return replace(self, suspicious=suspicious, total=total)

    @classmethod
    def from_counts(cls, suspicious: int = 0, total: int = 0) -> PageProfile:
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
                facts: Sequence[Any] | None = None) -> PageProfile:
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
    """按输入类别与可疑比例选模式，并按 `requires/fallback` 执行 op 组合约束。

    请求的 op 组合先按 `fallback` 替换缺前置、有回退的操作，再按注册表顺序补齐前置；
    补全后仍非法（未知 opId、混入 pre-locate 操作）才回落默认路由并记 warning。
    默认合法组合的输出保持不变。
    """
    mode, reasons = _mode_for(profile, class_hint)
    if requested_ops is None:
        return RouteDecision(mode, default_ops(mode), {}, 1.0, reasons)
    ops, fallbacks = OperationRegistry.apply_fallbacks(requested_ops)
    ops, completed = OperationRegistry.complete(ops)
    problems = OperationRegistry.validate(ops)
    if problems:
        warnings = tuple(f"机械操作请求非法，回落默认路由：{problem}" for problem in problems)
        return RouteDecision(mode, default_ops(mode), {}, 0.0,
                             reasons + ("requested_ops_invalid",), warnings)
    notes = fallbacks
    codes: list[str] = []
    if fallbacks:
        codes.append("requested_ops_fallback")
    if completed:
        notes += (f"缺前置操作，按注册表顺序补全：{'、'.join(completed)}",)
        codes.append("requested_ops_completed")
    if not notes:
        return RouteDecision(mode, tuple(ops), {}, 1.0, reasons)
    confidence = _REQUESTED_FALLBACK_CONFIDENCE if fallbacks else 1.0
    return RouteDecision(mode, ops, {}, confidence, reasons + tuple(codes), notes)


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
        "noise": isolated_ratio(dark),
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
