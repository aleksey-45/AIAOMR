"""事件流：事件对象、NDJSON 写出、human 渲染（无业务逻辑；规格 §10）。"""

from __future__ import annotations

from .emitter import Emitter, Sink, TeeStream, open_sink
from .model import EVENT_VERSION, LEVELS, STAGES, Event
from .render import HumanRenderer

__all__ = [
    "EVENT_VERSION",
    "STAGES",
    "LEVELS",
    "Event",
    "Emitter",
    "HumanRenderer",
    "Sink",
    "TeeStream",
    "open_sink",
]
