"""一次运行的可变状态：阶段之间只通过这个上下文传数据。

拆包前这些变量都是 `run_command` 里的局部变量；拆包后放进 dataclass，让每个阶段函数
只依赖自己需要的字段，不再靠超长函数里的局部作用域互相耦合。跨阶段传递的状态必须
登记为字段；只写不读的字段已删除（预算分母由 `CostGuard` 自己持有）。
"""

from __future__ import annotations

import time
from dataclasses import dataclass, field
from pathlib import Path
from typing import Any

from ..kernel.config import Config


@dataclass
class RunContext:
    """一次 `run` 命令的上下文；字段注释只在语义不直观时写。"""

    args: Any
    cfg: Config
    song: str
    out_dir: Path
    reporter: Any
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
    tab_facts: Any = None
    tab_facts_reads: list[Any] = field(default_factory=list)
    geometry_read: Any = None
    read_mode: Any = None
    ir: Any = None
    provider: Any = None
    guard: Any = None
    gp5_path: Path | None = None
    stopped: bool = False
    audit_failed: bool = False
    # 跨阶段状态：原先靠动态属性传递，现登记为字段（默认值 = 旧 getattr 兜底）。
    profile: Any = None
    preloaded_images: list[Any] | None = None
    printed_chain: Any = None
    numbering_grid: list[dict[str, Any]] = field(default_factory=list)
    requested_ops: tuple[str, ...] | None = None
    route_result: Any = None
    route_source: str = "skipped"
    audit_available: bool | None = None
    unreadable_measures: frozenset[int] | set[int] = frozenset()
    class5_alignment: Any = None
    # P1 结构关系图：只有 class-5 read 阶段接线时非 None；class-3 恒 None（不写新字段）。
    structure_graphs: list[Any] | None = None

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
