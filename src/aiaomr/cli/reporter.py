"""事件落点：stdout 与 `events.ndjson` 双写，human 模式另渲染一行摘要（§10.2）。"""

from __future__ import annotations

from pathlib import Path

from ..events import Emitter, HumanRenderer, TeeStream, open_sink


class Reporter:
    """事件写到 `events.ndjson`（永远）与 stdout（ndjson 模式）；human 模式另打摘要。"""

    def __init__(self, out_dir: Path, fmt: str) -> None:
        out_dir.mkdir(parents=True, exist_ok=True)
        self.path = out_dir / "events.ndjson"
        # 落点与格式判定只在 events/ 里实现一套：文件永远 NDJSON，stdout 交给 Sink 解析。
        self._out_sink = open_sink(None, fmt)  # 先解析格式：非法 fmt 不会留下打开的文件
        self._human = self._out_sink.is_human
        self._file_sink = open_sink(self.path, "ndjson")
        stream = self._file_sink.stream
        if not self._human:
            stream = TeeStream(self._out_sink.stream, self._file_sink.stream)
        self.emitter = Emitter(stream)
        self.renderer = HumanRenderer() if self._human else None

    def emit(self, stage_name: str, event_name: str, level: str = "info", **data):
        record = self.emitter.emit(stage_name, event_name, level=level, **data)
        if self.renderer is not None:
            line = self.renderer.render(record)
            if line:
                self._out_sink.write_line(line)
        return record

    def close(self) -> None:
        self._file_sink.close()
