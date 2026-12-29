"""评估结果的公共词表与构造：状态、指标记录和多集 P/R/F1。"""
from __future__ import annotations

from collections import Counter
from typing import Any

STATUS_PASS = "pass"
STATUS_FAIL = "fail"
STATUS_PENDING = "pending"
STATUS_RECORD = "record"   # 非门指标（gate=false）：只记录，不进 pass/fail 汇总
STATUS_NA = "N/A"   # 无样本/0-0 分母：不写 1.0、不计 pass/fail


def metric(status: str, *, gate: bool = False, actual: Any = None, expected: Any = None,
           detail: str = "", value: Any = None, observed: str | None = None) -> dict[str, Any]:
    """构造一个层的指标记录，供各层 evaluator 共用。"""
    payload: dict[str, Any] = {"status": status, "gate": gate, "detail": detail}
    if observed is not None:
        payload["observed"] = observed
    if actual is not None or expected is not None:
        payload["actual"] = actual
        payload["expected"] = expected
    if value is not None:
        payload["value"] = value
    return payload


def prf_multiset(expected: Counter, actual: Counter) -> tuple[float, int, int, int]:
    """多重集 P/R/F1：tp=sum(min(count))。"""
    tp = sum(min(count, actual[key]) for key, count in expected.items())
    fn = sum(expected.values()) - tp
    fp = sum(actual.values()) - tp
    precision = tp / (tp + fp) if (tp + fp) else 1.0
    recall = tp / (tp + fn) if (tp + fn) else 1.0
    denominator = precision + recall
    f1 = (2 * precision * recall / denominator) if denominator else 0.0
    return f1, tp, fp, fn


__all__ = [
    "STATUS_FAIL", "STATUS_NA", "STATUS_PASS", "STATUS_PENDING", "STATUS_RECORD",
    "metric", "prf_multiset",
]
