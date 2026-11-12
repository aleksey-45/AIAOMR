"""共享假件：假 Reporter 与 CLI 阶段上下文工厂。

各测试文件原先各写一份 `_Reporter`/`_Ctx`（事件记法还不一致：有的存 `(args, kwargs)`、
有的存 `(stage, event, data)`）。这里统一成 `(stage, event, data)` 三元组，断言用的
`named()` 取事件名。`make_ctx` 只补 CLI 阶段真正会读的字段，其余字段由调用方按需传。
"""

from __future__ import annotations

import time
from pathlib import Path
from types import SimpleNamespace
from typing import Any

DEFAULT_ARGS = {
    "resume": False,
    "input_class": 3,
    "until": "locate",
    "force": [],
    "provider": "stub",
    "api_key": None,
}


class FakeReporter:
    """收集事件的假 Reporter：`events` 为 `(stage, event, data)` 三元组。

    `emit` 收全部关键字（含 `level`）原样存进 data，与各文件旧的 `_Reporter(*args, **kwargs)` 一致。
    """

    def __init__(self) -> None:
        self.events: list[tuple[str, str, dict]] = []

    def emit(self, *args: Any, **data: Any) -> None:
        self.events.append((args[0], args[1], data))

    def named(self, event_name: str) -> list[dict]:
        """按事件名取 data 列表（忽略阶段名）。"""
        return [data for _stage, event, data in self.events if event == event_name]


def make_ctx(**fields: Any) -> SimpleNamespace:
    """造一个 CLI 阶段上下文；`args` 传 dict 时合并进默认参数。

    默认带 `stage_begin`/`stage_end`（记录 `stage_ms` 与 `stage_events`，并发一条事件）：
    这样各阶段文件的假上下文不再各写一份 8 行计时骨架。
    """
    args = dict(DEFAULT_ARGS)
    extra_args = fields.pop("args", None)
    if extra_args is not None:
        args.update(dict(extra_args) if isinstance(extra_args, dict) else vars(extra_args))
    ctx = SimpleNamespace(
        args=SimpleNamespace(**args),
        out_dir=None,
        pages=[],
        images=[],
        pageset=None,
        skeleton=None,
        profile=None,
        printed_chain=None,
        numbering_grid=None,
        sha="",
        stopped=False,
        stage_ms={},
        stage_events=[],
        reporter=FakeReporter(),
        guard=None,
    )
    for name, value in fields.items():
        setattr(ctx, name, value)

    def stage_begin(name: str) -> float:
        ctx.reporter.emit("run", "stage.started", stage=name)
        ctx.stage_events.append(("begin", name))
        return time.monotonic()

    def stage_end(name: str, start: float, **data: Any) -> None:
        ctx.stage_ms[name] = int((time.monotonic() - start) * 1000)
        ctx.reporter.emit("run", "stage.finished", stage=name, **data)
        ctx.stage_events.append(("end", name, data))

    ctx.stage_begin = stage_begin
    ctx.stage_end = stage_end
    return ctx


def save_png(tmp_path, array, name: str = "page.png") -> str:
    """把灰度数组存成 RGB PNG，返回路径字符串（合成页测试通用）。"""
    from PIL import Image

    path = Path(tmp_path) / name
    Image.fromarray(array).convert("RGB").save(path)
    return str(path)


def write_page(tmp_path, name: str = "page.png") -> Path:
    """写一张 1600×420 的合成单系统页（3 个小节线）并返回路径。"""
    from PIL import Image

    from tests.fixtures.pages import one_system_page

    arr, _bands = one_system_page(width=1600, height=420, deg=12, bars=(60, 500, 940))
    path = Path(tmp_path) / name
    Image.fromarray(arr).convert("RGB").save(path)
    return path
