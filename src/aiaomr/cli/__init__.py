"""命令行入口的公开面：参数解析、编排、事件落点（实现按关注点拆在同包各模块）。

`python -m aiaomr` 只用 `main`；测试直接 import `main` 与私有的 `_budget_measure_count`
（预算分母的红线行为），保留这两个名字是为了不把包结构泄漏给调用方。
"""

from __future__ import annotations

from .budget import budget_measure_count as _budget_measure_count
from .reporter import Reporter
from .run import STAGES, build_parser, main, run_command

__all__ = ["STAGES", "Reporter", "build_parser", "main", "run_command", "_budget_measure_count"]
