"""route 阶段（T5）：定位后做 AI 路由决策，把 op 组合交给 read 阶段。

约束（Lead 2026-11-08 定）：
- class≠3 或没有画像 → 直接 `route.skipped`（reason=input_class_not_3/no_profile），不算调用。
- 干净短路 → `route.skipped`（reason=clean_short_circuit），0 调用。
- AI 提案 → `route.proposed`（data：inputClass/pages/ops/params/confidence/reasons/
  warnings/cached/calls/source/profile）；失败回落默认也发 `route.proposed`（source=fallback）。
- 整个阶段 catch-all：任何异常只回落默认 + warning，绝不阻断（预算阻断除外，那是全局红线）。
- 成本走 `CostGuard.charge`（预读阶段没有小节分母，只查单次调用上限）。
"""

from __future__ import annotations

from typing import Any

from ..score.ai_router import (
    SOURCE_AI,
    SOURCE_FALLBACK,
    SOURCE_PROGRAM,
    RouterResult,
    choose_ai_route,
    profile_is_clean,
)
from ..score.route import PageProfile, choose_route
from .control import Blocked, make_provider

STAGE = "route"


def _profile_of(ctx: Any) -> PageProfile | None:
    profile = getattr(ctx, "profile", None)
    return profile if isinstance(profile, PageProfile) else None


def _skip(ctx: Any, reasons: list[str]) -> None:
    """记录短路：不设 requested_ops（read 阶段用默认管线）。"""
    ctx.requested_ops = None
    ctx.route_result = None
    ctx.route_source = "skipped"
    profile = _profile_of(ctx)
    ctx.reporter.emit(
        STAGE, "route.skipped",
        reasons=reasons,
        inputClass=ctx.args.input_class,
        calls=0, cached=False,
        profile=profile.summary() if profile is not None else None,
    )


def _fallback(ctx: Any, reason: str) -> None:
    """阶段级异常兜底：默认路由 + warning（不阻断）。"""
    profile = _profile_of(ctx) or PageProfile()
    decision = choose_route(profile, ctx.args.input_class)
    ctx.requested_ops = None
    ctx.route_result = None
    ctx.route_source = SOURCE_FALLBACK
    ctx.reporter.emit(
        STAGE, "route.proposed",
        inputClass=ctx.args.input_class, pages=[], ops=list(decision.ops),
        params=dict(decision.params), confidence=0.0, reasons=[reason], warnings=[reason],
        cached=False, calls=0, source=SOURCE_FALLBACK, profile=profile.summary(),
    )


def _charge(ctx: Any, provider: Any, result: RouterResult) -> None:
    """路由调用计费（单次上限；预读阶段没有小节分母，不做累计闸）。"""
    guard = getattr(ctx, "guard", None)
    if guard is None or not result.usage or not hasattr(provider, "cost_cny"):
        return
    for usage in result.usage:
        code = guard.charge(
            ctx.reporter, ctx.out_dir, provider, usage,
            label="路由调用", stage=STAGE, cumulative_check=False,
        )
        if code is not None:
            raise Blocked(code)


def _run_route(ctx: Any, provider: Any) -> None:
    if ctx.args.input_class != 3:
        _skip(ctx, ["input_class_not_3"])
        return
    profile = _profile_of(ctx)
    if profile is None or profile.pages <= 0:
        _skip(ctx, ["no_profile"])
        return
    # T23c：干净页必须在 make_provider 之前短路，否则惰性 import 的 HTTP 栈会回填到 route。
    if profile_is_clean(profile, ctx.args.input_class)[0]:
        _skip(ctx, ["clean_short_circuit"])
        return
    if provider is None:
        provider = make_provider(ctx.args, ctx.out_dir)
    result = choose_ai_route(
        profile, ctx.args.input_class, provider, ctx.out_dir, ctx.sha)
    _charge(ctx, provider, result)
    if result.source == SOURCE_PROGRAM:
        _skip(ctx, ["clean_short_circuit"])
        return
    ctx.route_result = result
    ctx.route_source = result.source
    ctx.requested_ops = result.decision.ops if result.source == SOURCE_AI else None
    ctx.reporter.emit(
        STAGE, "route.proposed",
        inputClass=ctx.args.input_class, pages=list(result.pages),
        ops=list(result.decision.ops), params=dict(result.decision.params),
        confidence=result.decision.confidence, reasons=list(result.decision.reasons),
        warnings=list(result.warnings), cached=result.cached, calls=result.calls,
        source=result.source, profile=profile.summary(),
    )


def stage_route(ctx: Any, provider: Any = None) -> None:
    """route 阶段入口：兜底一切异常（`Blocked` 预算阻断除外）。"""
    start = ctx.stage_begin(STAGE)
    try:
        _run_route(ctx, provider)
    except Blocked:
        raise
    except Exception as exc:  # noqa: BLE001 - 路由是旁路，任何异常只回落默认不阻断
        _fallback(ctx, f"路由阶段异常（{type(exc).__name__}）：{exc}"[:300])
    result = getattr(ctx, "route_result", None)
    ctx.stage_end(
        STAGE,
        start,
        source=getattr(ctx, "route_source", "skipped"),
        calls=getattr(result, "calls", 0),
        cached=getattr(result, "cached", False),
    )
