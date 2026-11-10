"""事件对象与常量：一条事件的数据形状、schema 版本、UTC 时间戳（规格 §10.3）。"""

from __future__ import annotations

import json
from dataclasses import dataclass, field
from datetime import datetime, timezone
from decimal import Decimal
from pathlib import Path
from typing import Any

#: 事件 schema 版本（§10.3）。破坏性变更必须升这个数。
EVENT_VERSION = 1

#: ``stage`` 的合法取值（§10.3；与 `cli/run.py::STAGES` 的阶段名一致）。
#: 这里只登记，不在写出时强制校验，免得 GUI 回放旧事件时崩溃。
STAGES = frozenset(
    {
        "input",
        "preprocess",
        "locate",
        "route",
        "skeleton",
        "read",
        "verify",
        "reread",  # 整合纠错的事件子阶段（由 cli/reread.py 发出）
        "assemble",
        "write",
        "audit",
        "run",
    }
)

#: ``level`` 的合法取值（§10.3）。
LEVELS = frozenset({"debug", "info", "warn", "error"})


def utc_now() -> str:
    """返回 UTC 时间戳，带三位毫秒，例如 ``2026-10-17T23:40:00.123Z``。"""

    return datetime.now(timezone.utc).isoformat(timespec="milliseconds").replace(
        "+00:00", "Z"
    )


def _json_default(value: Any) -> Any:
    """事件数据里偶尔会有 Decimal（钱）和 Path，转成 JSON 能表达的标量。"""

    if isinstance(value, Decimal):
        return float(value)
    if isinstance(value, Path):
        return str(value)
    raise TypeError(f"事件数据不能序列化为 JSON：{type(value).__name__}")


@dataclass(frozen=True)
class Event:
    """一条事件，字段顺序照 §10.3。"""

    v: int
    seq: int
    ts: str
    level: str
    stage: str
    event: str
    data: dict[str, Any] = field(default_factory=dict)

    def to_dict(self) -> dict[str, Any]:
        return {
            "v": self.v,
            "seq": self.seq,
            "ts": self.ts,
            "level": self.level,
            "stage": self.stage,
            "event": self.event,
            "data": self.data,
        }

    def to_json(self) -> str:
        """一行 JSON，不包含换行符；中文原样输出（ensure_ascii=False）。"""

        return json.dumps(
            self.to_dict(),
            ensure_ascii=False,
            separators=(",", ":"),
            default=_json_default,
        )
