"""AI 路由决策（L3，计划 T5）：零成本画像先判干净，干净短路 0 调用；否则问 L2 并回落默认。

职责：
- 干净判据只用 `PageProfile` 的零成本特征（阈值见 `CLEAN_*` 常量，实测来源写进 T5 报告）；
  干净 → 直接返回程序默认路由，不创建任何模型调用（`source="program"`）。
- 不干净 → 用 `OperationRegistry` 的权威闭集调 L2（`measure/route.py`）；成功则把 AI 的
  op 组合交给 `choose_route(requested_ops=...)` 做合法性/默认回落，`source="ai"`。
- L2 抛 `RouteError`（HTTP/schema/闭集越界）→ 回落到程序默认路由 + warning，`source="fallback"`。
  **不**阻断、不写 IR、不发事件：事件（`route.proposed`/`route.skipped`）与预算记账在
  `cli/route.py`；最终读数模式由 read 阶段用 `with_read_stats` 后的画像重算（T1）。
"""

from __future__ import annotations

from dataclasses import dataclass, field
from typing import Any

from ..measure.route import RouteError
from ..measure.route import route as _call_route
from .route import OperationRegistry, PageProfile, RouteDecision, choose_route

SOURCE_PROGRAM = "program"
SOURCE_AI = "ai"
SOURCE_FALLBACK = "fallback"

#: 干净短路判据（草案；实测干净页 MP 34.8/71.8、colorRatio ≤0.0007、noise ≈1e-4、
#: 线组置信度 ≥0.95；退化页 tilt/low_res 线组置信度 0、color_bars 0.0205、
#: player_ui 0.0044、scan_noise 0.18）。T7 统一登记，不在 T5 改 detectors.md。
CLEAN_MP_MIN = 1.6
CLEAN_MP_MAX = 200.0
CLEAN_SKEW_MAX_DEG = 1.0
CLEAN_COLOR_MAX = 0.003
CLEAN_NOISE_MAX = 0.05
CLEAN_LINE_CONFIDENCE_MIN = 0.5


@dataclass(frozen=True)
class RouterResult:
    """一次路由决策的结果：决定、来源、调用次数、是否命中缓存、告警、AI 原始页提案。"""

    decision: RouteDecision
    source: str
    calls: int
    cached: bool
    warnings: tuple[str, ...]
    clean_reasons: tuple[str, ...]
    pages: tuple[dict[str, Any], ...] = ()
    usage: tuple[dict[str, Any], ...] = field(default_factory=tuple)


def allowed_ops() -> tuple[str, ...]:
    """权威 opId 闭集（单一来源：T1 的 `OperationRegistry`）。"""
    return tuple(spec.op_id for spec in OperationRegistry.all())


def profile_is_clean(
    profile: PageProfile, class_hint: int
) -> tuple[bool, tuple[str, ...]]:
    """零成本判"干净"：全部满足才算干净；返回 (是否干净, 不干净的原因码)。"""
    reasons: list[str] = []
    if class_hint != 3:
        reasons.append("input_class_not_3")
    if profile.pages <= 0:
        reasons.append("no_pages")
    if not CLEAN_MP_MIN <= profile.megapixels <= CLEAN_MP_MAX:
        reasons.append("resolution_out_of_range")
    if abs(profile.skew_deg) > CLEAN_SKEW_MAX_DEG:
        reasons.append("skew_too_large")
    if profile.color_ratio > CLEAN_COLOR_MAX:
        reasons.append("color_coverage")
    if profile.noise > CLEAN_NOISE_MAX:
        reasons.append("noise_too_high")
    if profile.staff_line_confidence < CLEAN_LINE_CONFIDENCE_MIN:
        reasons.append("staff_line_low_confidence")
    if profile.tab_line_confidence < CLEAN_LINE_CONFIDENCE_MIN:
        reasons.append("tab_line_low_confidence")
    return (not reasons, tuple(reasons))


def _requested_ops(proposal: Any) -> tuple[str, ...]:
    """把 AI 逐页 op 集合按注册表顺序合并成整首请求（去重；整首只有一个读数模式）。"""
    requested = {op for page in proposal.pages for op in page.ops}
    return tuple(op_id for op_id in allowed_ops() if op_id in requested)


def _merge_reasons(decision: RouteDecision, proposal: Any) -> RouteDecision:
    """把 AI 的 reasons 合进最终决定（去重保序），confidence 用 AI 各页最小值。"""
    reasons = tuple(dict.fromkeys(
        [*decision.reasons, *(reason for page in proposal.pages for reason in page.reasons)]
    ))
    confidence = min(page.confidence for page in proposal.pages)
    return RouteDecision(
        mode=decision.mode, ops=decision.ops, params=decision.params,
        confidence=confidence, reasons=reasons, warnings=decision.warnings,
    )


def choose_ai_route(
    profile: PageProfile,
    class_hint: int,
    provider,
    out_dir,
    input_sha256: str,
    *,
    force: bool = False,
) -> RouterResult:
    """干净短路或问 L2；失败回落程序默认路由（不阻断、不发事件）。"""
    clean, clean_reasons = profile_is_clean(profile, class_hint)
    default = choose_route(profile, class_hint)
    if clean:
        return RouterResult(default, SOURCE_PROGRAM, 0, False, (), clean_reasons)
    try:
        outcome = _call_route(
            profile.summary(), provider, out_dir, input_sha256,
            allowed_ops=allowed_ops(), input_class=class_hint, force=force,
        )
    except RouteError as exc:
        warnings = (f"AI 路由失败（{exc.code.value}），回落默认管线：{exc.message[:200]}",)
        return RouterResult(default, SOURCE_FALLBACK, exc.attempts, False, warnings,
                            clean_reasons, usage=exc.usage)
    except ValueError as exc:  # 配置错误（如 allowed_ops 为空）：不换管线，回落默认
        warnings = (f"AI 路由不可用（{exc}），回落默认管线",)
        return RouterResult(default, SOURCE_FALLBACK, 0, False, warnings, clean_reasons)
    proposal = outcome.decision
    decision = choose_route(profile, class_hint, requested_ops=_requested_ops(proposal))
    decision = _merge_reasons(decision, proposal)
    pages = tuple(page.model_dump(mode="json") for page in proposal.pages)
    return RouterResult(
        decision=decision, source=SOURCE_AI, calls=outcome.attempts, cached=outcome.cached,
        warnings=tuple(decision.warnings), clean_reasons=clean_reasons,
        pages=pages, usage=outcome.usage,
    )
