"""成本闸与成本账本：预算单位只有一个（元 / 8 小节，闲时价，四位小数），比较一律换算成闲时价（§7）。
"""

from __future__ import annotations

from dataclasses import dataclass, field
from decimal import ROUND_HALF_UP, Decimal
from pathlib import Path
from typing import Any

from .control import budget_block
from .reporter import Reporter

#: 记账精度：人民币四位小数（§12）。
_CNY_QUANT = Decimal("0.0001")
#: 零成本（stub 无 `cost_cny` 时账本仍是四位小数的 0）。
_ZERO_CNY = Decimal("0.0000")


def money_text(value: Any) -> str:
    """金额 → 四位小数字符串（事件与 metrics.json 的统一写法）。"""
    return f"{Decimal(value).quantize(_CNY_QUANT, rounding=ROUND_HALF_UP):.4f}"


def per8_text(value: Any, measures: int) -> str | None:
    """金额 × 8 / 小节数 → 四位小数字符串；没有小节（还没装配 IR）时返回 None。"""
    if measures <= 0:
        return None
    per8 = Decimal(value) * 8 / Decimal(int(measures))
    return f"{per8.quantize(_CNY_QUANT, rounding=ROUND_HALF_UP):.4f}"


def cost_ledger(guard: Any, measures: int) -> dict[str, Any]:
    """成本账本 → 事件/JSON 字段：谷价 `cny`、峰价 `cnyActual`、每 8 小节 `cnyPer8`。"""
    cny = getattr(guard, "cumulative", _ZERO_CNY) if guard is not None else _ZERO_CNY
    actual = getattr(guard, "cumulative_actual", cny) if guard is not None else _ZERO_CNY
    return {
        "cny": money_text(cny),
        "cnyPer8": per8_text(cny, measures),
        "cnyActual": money_text(actual),
    }


def _actual_cost(provider, usage, valley: Decimal) -> Decimal:
    """峰价口径的成本；provider 不支持 `peak` 参数时回退谷价。"""
    try:
        return provider.cost_cny(usage, peak=True)
    except TypeError:
        return valley


def budget_measure_count(tasks, skeleton) -> int:
    """预算分母（规范 V-09）：IR 小节数 = 显示小节 + 多小节休止展开后的条数。

    多小节休止的显示小节被 skip 出 tasks，只数 `task.measures` 会把分母算小、
    让宽谱面 + 多休止的曲子提前撞预算闸。
    """
    expanded_rest = sum(int(section.count) for section in skeleton.multiRest)
    return sum(len(task.measures) for task in tasks) + expanded_rest


@dataclass
class CostGuard:
    """累计成本与单次/累计两道闸；`cumulative` 跨阶段累加（骨架 → 读小节 → 复读）。

    `cumulative` 是谷价口径（预算比较口径）；`cumulative_actual` 是峰价口径的实际花费，
    只用于上报（provider 不支持峰价时与 `cumulative` 相等）。
    """

    budget: Decimal
    total_measures: int = 0
    cumulative: Decimal = field(default_factory=lambda: Decimal("0.0000"))
    cumulative_actual: Decimal = field(default_factory=lambda: Decimal("0.0000"))

    def charge(
        self,
        reporter: Reporter,
        out_dir: Path,
        provider,
        usage,
        *,
        label: str,
        stage: str = "read",
        cumulative_check: bool = True,
    ) -> int | None:
        """记一次调用的成本；超预算返回阻断退出码（阻断消息文案固定，供事件/日志比对）。"""
        call_cost = provider.cost_cny(usage)
        call_actual = _actual_cost(provider, usage, call_cost)
        if call_cost > self.budget:
            return budget_block(
                reporter,
                out_dir,
                f"{label}成本 {call_cost} 超过每 8 小节预算 {self.budget}",
                stage=stage,
            )
        self.cumulative += call_cost
        self.cumulative_actual += call_actual
        if cumulative_check:
            allowed = self.budget * Decimal(max(1, (self.total_measures + 7) // 8))
            if self.cumulative > allowed:
                return budget_block(
                    reporter,
                    out_dir,
                    f"累计成本 {self.cumulative} 超过派生上限 {allowed}",
                    stage=stage,
                )
        return None
