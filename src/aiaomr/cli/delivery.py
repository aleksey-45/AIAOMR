"""交付摘要：`run.finished.data.delivery` 的纯函数计算（spec §7 交付策略）。

默认交付成品：报警、可疑小节、审计告警只影响置信度与 warnings，不扣 delivered；
confidence 只描述"建议复检"的强度，不作为阻断条件（阈值等 T7 登记）。
"""

from __future__ import annotations

from typing import Any

#: 审计结果的权重：通过 = 1、无法验证 = 0.5、未通过 = 0。
_DELIVERY_AUDIT_WEIGHT = 0.50
#: 可疑小节比例的权重（比例 = 可疑数 / IR 小节数）。
_DELIVERY_SUSPICIOUS_WEIGHT = 0.30
#: 报警计数的权重（报警数 / `_DELIVERY_ALARM_FULL_COUNT` 的比例扣分）。
_DELIVERY_ALARM_WEIGHT = 0.20
#: 报警数到该值扣满报警项。
_DELIVERY_ALARM_FULL_COUNT = 20
#: 独立审计不可用（没装 node/alphaTab）时的中性分，不当作失败。
_DELIVERY_AUDIT_UNAVAILABLE = 0.50


def audit_factor(audit: dict[str, Any] | None) -> float:
    """审计结果 → 0..1 的因子：通过 1、无法验证 0.5、未通过 0。"""
    if not audit or not audit.get("available"):
        return _DELIVERY_AUDIT_UNAVAILABLE
    return 0.0 if audit.get("failed") else 1.0


def build_delivery(
    *,
    delivered: bool,
    audit: dict[str, Any] | None = None,
    suspicious: int = 0,
    measures: int = 0,
    alarms: int = 0,
    warnings: list[str] | tuple[str, ...] = (),
) -> dict[str, Any]:
    """按 spec §7 汇总交付摘要；未交付时置信度记 0（没有成品可谈置信度）。"""
    confidence = 0.0
    if delivered:
        suspicious_factor = 1.0 - min(1.0, suspicious / measures) if measures > 0 else 0.0
        alarm_factor = 1.0 - min(1.0, alarms / _DELIVERY_ALARM_FULL_COUNT)
        confidence = (
            _DELIVERY_AUDIT_WEIGHT * audit_factor(audit)
            + _DELIVERY_SUSPICIOUS_WEIGHT * suspicious_factor
            + _DELIVERY_ALARM_WEIGHT * alarm_factor
        )
        confidence = max(0.0, min(1.0, confidence))
    return {
        "delivered": bool(delivered),
        "confidence": round(confidence, 4),
        "warnings": list(warnings),
        "suspicious": int(suspicious),
    }


def undelivered(warnings: list[str] | tuple[str, ...] = ()) -> dict[str, Any]:
    """阻断/中断路径的保守摘要：没有成品、置信度 0。"""
    return build_delivery(delivered=False, warnings=warnings)


def _context_audit(ctx: Any) -> dict[str, Any] | None:
    """`RunContext` → 审计摘要；审计阶段没跑时返回 None（当"无法验证"）。"""
    available = getattr(ctx, "audit_available", None)
    audit = getattr(getattr(getattr(ctx, "ir", None), "build", None), "audit", None)
    if available is None or audit is None:
        return None
    return {"available": bool(available), "failed": bool(audit.failed)}


def from_context(
    ctx: Any,
    *,
    delivered: bool,
    warnings: list[str] | tuple[str, ...] = (),
) -> dict[str, Any]:
    """从 `RunContext` 取审计/可疑/报警数据并汇总；调用时机（跑完哪些阶段）由调用方决定。"""
    ir = getattr(ctx, "ir", None)
    geometry = getattr(ctx, "geometry_read", None)
    return build_delivery(
        delivered=delivered,
        audit=_context_audit(ctx),
        suspicious=int(getattr(geometry, "suspicious_count", 0) or 0),
        measures=len(ir.measures) if ir is not None else 0,
        alarms=len(getattr(ctx, "alarms", ()) or ()),
        warnings=warnings,
    )
