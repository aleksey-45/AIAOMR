"""事件落点：stdout 与 `events.ndjson` 双写，human 模式另渲染一行摘要（§10.2）。"""

from __future__ import annotations

import sys
from pathlib import Path

from ..events import Emitter, HumanRenderer


class _Tee:
    """同一份事件同时写字幕流和文件；两边都 flush。"""

    def __init__(self, *streams) -> None:
        self._streams = streams

    def write(self, text: str) -> int:
        for stream in self._streams:
            stream.write(text)
        return len(text)

    def flush(self) -> None:
        for stream in self._streams:
            stream.flush()


class Reporter:
    """事件写到 `events.ndjson`（永远）与 stdout（ndjson 模式）；human 模式另打摘要。"""

    def __init__(self, out_dir: Path, fmt: str) -> None:
        out_dir.mkdir(parents=True, exist_ok=True)
        self.path = out_dir / "events.ndjson"
        self._file = open(self.path, "w", encoding="utf-8", newline="\n")
        self._human = fmt == "human"
        stream = self._file if self._human else _Tee(sys.stdout, self._file)
        self.emitter = Emitter(stream)
        self.renderer = HumanRenderer() if self._human else None

    def emit(self, stage_name: str, event_name: str, level: str = "info", **data):
        record = self.emitter.emit(stage_name, event_name, level=level, **data)
        if self.renderer is not None:
            line = self.renderer.render(record)
            if line:
                print(line, flush=True)
        return record

    def close(self) -> None:
        self._file.flush()
        self._file.close()
