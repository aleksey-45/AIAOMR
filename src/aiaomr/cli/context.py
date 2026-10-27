"""一次运行的可变状态：阶段之间只通过这个上下文传数据。

拆包前这些变量都是 `run_command` 里的局部变量；拆包后放进 dataclass，让每个阶段函数
只依赖自己需要的字段，不再靠超长函数里的局部作用域互相耦合。
"""

from __future__ import annotations

import time
from dataclasses import dataclass, field
from decimal import Decimal
from pathlib import Path
from typing import Any

from ..kernel.config import Config

#: 成本预算的初始单位（元 / 8 小节，闲时价），由配置读入后灌进 `budget`。
ZERO_COST = Decimal("0.0000")


@dataclass
class RunContext:
    """一次 `run` 命令的上下文；字段注释只在语义不直观时写。"""

    args: Any
    cfg: Config
    song: str
    out_dir: Path
    reporter: Any
    budget: Decimal
    started: float
    stage_ms: dict[str, int] = field(default_factory=dict)
    pages: list[str] = field(default_factory=list)
    sha: str = ""
    pageset: Any = None
    images: list[Any] = field(default_factory=list)
    skeleton: Any = None
    tasks: list[Any] = field(default_factory=list)
    crop_images: dict[str, Any] = field(default_factory=dict)
    results: list[Any] = field(default_factory=list)
    reads: list[Any] = field(default_factory=list)
    alarms: list[Any] = field(default_factory=list)
    tab: Any = None
    tab_facts: Any = None
    tab_facts_reads: list[Any] = field(default_factory=list)
    geometry_read: Any = None
    read_mode: Any = None
    ir: Any = None
    provider: Any = None
    guard: Any = None
    gp5_path: Path | None = None
    total_measures: int = 0
    stopped: bool = False

    def stage_begin(self, name: str) -> float:
        """发 `stage.started` 事件并返回计时起点。"""
        self.reporter.emit("run", "stage.started", stage=name)
        return time.monotonic()

    def stage_end(self, name: str, start: float, **data: Any) -> None:
        """记耗时并发出 `stage.finished`。"""
        self.stage_ms[name] = int((time.monotonic() - start) * 1000)
        self.reporter.emit(
            "run", "stage.finished", stage=name, durationMs=self.stage_ms[name], **data
        )
