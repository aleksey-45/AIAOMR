"""事件写出：NDJSON 一行一条、写完立刻 flush；输出落点由 Sink 表示（规格 §10.2）。"""

from __future__ import annotations

import sys
import threading
from dataclasses import dataclass
from pathlib import Path
from typing import Any, TextIO

from .model import EVENT_VERSION, Event, utc_now

_FORMATS = ("auto", "ndjson", "human")


class Emitter:
    """把事件写成 NDJSON：一行一个，写完立刻 flush（§10.2、§10.3）。"""

    def __init__(self, stream: TextIO) -> None:
        self._stream = stream
        self._seq = 0
        self._lock = threading.Lock()

    @property
    def seq(self) -> int:
        """最后一条已写出事件的序号；还没写过时为 0。"""

        return self._seq

    def emit(self, stage_name: str, event_name: str, level: str = "info", **data: Any) -> Event:
        """写出一条事件。额外关键字参数全部进 ``data``。

        参数名刻意不叫 `stage`/`event`：`data` 里本来就有同名的业务字段
        （例如 `stage.started` 的 `data.stage`），重名会让调用方没法传。
        """

        with self._lock:
            self._seq += 1
            record = Event(
                v=EVENT_VERSION,
                seq=self._seq,
                ts=utc_now(),
                level=level,
                stage=stage_name,
                event=event_name,
                data=dict(data),
            )
            self._stream.write(record.to_json() + "\n")
            self._stream.flush()
            return record


@dataclass
class Sink:
    """事件的输出落点：一条文本流，加上解析后的格式。"""

    stream: TextIO
    fmt: str
    owns_stream: bool = False

    @property
    def is_human(self) -> bool:
        return self.fmt == "human"

    def write_line(self, line: str) -> None:
        """写一行并立刻 flush。行里不允许带换行符。"""

        if "\n" in line or "\r" in line:
            raise ValueError("事件行里不许带换行符")
        self.stream.write(line + "\n")
        self.stream.flush()

    def close(self) -> None:
        """只关闭自己打开的文件，不关 stdout。"""

        if self.owns_stream and not self.stream.closed:
            self.stream.close()

    def __enter__(self) -> Sink:
        return self

    def __exit__(self, *exc_info: Any) -> None:
        self.close()


class TeeStream:
    """把同一条事件流同时写到多个落点；每次 write/flush 都同步到全部落点。"""

    def __init__(self, *streams: TextIO) -> None:
        self._streams = streams

    def write(self, text: str) -> int:
        for stream in self._streams:
            stream.write(text)
        return len(text)

    def flush(self) -> None:
        for stream in self._streams:
            stream.flush()


def _is_tty(stream: TextIO) -> bool:
    try:
        return bool(stream.isatty())
    except (AttributeError, OSError, ValueError):
        return False


def resolve_format(fmt: str) -> str:
    """校验输出格式；``auto`` 按 stdout 是否 TTY 解析成 human/ndjson（§10.2）。"""

    if fmt not in _FORMATS:
        raise ValueError(f"未知的输出格式：{fmt!r}，只支持 {', '.join(_FORMATS)}")
    if fmt == "auto":
        return "human" if _is_tty(sys.stdout) else "ndjson"
    return fmt


def open_sink(path: str | Path | None = None, fmt: str = "auto") -> Sink:
    """按 §10.2 打开事件落点。

    - 给了 ``path``：写文件，格式一律是 ``ndjson``（文件里不许出现 human 行）；
    - 没给 ``path``：写 stdout，``auto`` 时 TTY 选 ``human``，否则选 ``ndjson``。

    产品路径（``cli/reporter.py``）也走这里开文件、解析格式，再用 ``TeeStream``
    把同一份事件同时写 stdout 与文件，避免第二套落点实现。
    """

    resolved = resolve_format(fmt)
    if path is not None:
        handle = open(path, "w", encoding="utf-8", newline="\n")  # noqa: SIM115 - Sink owns/close
        return Sink(stream=handle, fmt="ndjson", owns_stream=True)

    return Sink(stream=sys.stdout, fmt=resolved, owns_stream=False)
