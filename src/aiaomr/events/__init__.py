"""事件流：事件对象、NDJSON 写出、human 渲染（无业务逻辑；规格 §10）。"""

from __future__ import annotations

from .emitter import Emitter, Sink, open_sink
from .model import EVENT_VERSION, LEVELS, STAGES, Event, utc_now
from .render import HumanRenderer

# `utc_now` 不在旧 `__all__` 里，但一直是模块级公开名，保留绑定以兼容外部调用方。
__all__ = ["EVENT_VERSION", "STAGES", "LEVELS", "Event", "Emitter", "HumanRenderer", "Sink", "open_sink"]
