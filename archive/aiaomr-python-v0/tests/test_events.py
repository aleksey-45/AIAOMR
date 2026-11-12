"""事件流的单元测试。

覆盖规格 §10.2（两条流）、§10.3（事件通用结构）、§10.5（progress 不节流）、
§10.6（human 模式的样子）以及 §8 的 events.ndjson 落盘要求。
"""

from __future__ import annotations

import io
import json
import re
from datetime import datetime, timezone

import pytest

from aiaomr.events import Emitter, Event, HumanRenderer, open_sink

TIMESTAMP_RE = re.compile(r"^\d{4}-\d{2}-\d{2}T\d{2}:\d{2}:\d{2}\.\d{3}Z$")


def _event(stage: str, name: str, data: dict | None = None) -> Event:
    return Event(
        v=1,
        seq=1,
        ts="2026-10-17T23:40:00.123Z",
        level="info",
        stage=stage,
        event=name,
        data={} if data is None else data,
    )


def test_run_finished_ok_line_includes_delivery():
    """human 模式成功行带交付摘要：置信度 + 可疑小节数（一句话，不换行）。"""
    line = HumanRenderer().render(
        _event(
            "run",
            "run.finished",
            {
                "status": "ok",
                "exitCode": 0,
                "gp5": "out/打上花火/打上花火.gp5",
                "delivery": {
                    "delivered": True,
                    "confidence": 0.93,
                    "warnings": [],
                    "suspicious": 7,
                    "reviewThreshold": 0.50,
                    "needsReview": False,
                },
            },
        )
    )

    assert "0.93" in line and "可疑 7" in line
    assert "建议复检" not in line
    assert "\n" not in line


def test_seq_starts_at_one_and_increments():
    stream = io.StringIO()
    emitter = Emitter(stream)

    for done in (1, 2, 3):
        emitter.emit("read", "progress", done=done, total=3, unit="systems")

    events = [json.loads(line) for line in stream.getvalue().splitlines()]
    assert [event["seq"] for event in events] == [1, 2, 3]
    assert [event["v"] for event in events] == [1, 1, 1]
    assert events[0]["data"] == {"done": 1, "total": 3, "unit": "systems"}
    assert set(events[0]) == {"v", "seq", "ts", "level", "stage", "event", "data"}


def test_each_event_is_exactly_one_line_of_parseable_json():
    stream = io.StringIO()
    emitter = Emitter(stream)

    emitter.emit(
        "ingest",
        "input.registered",
        file="打上花火/1.png",
        sha256="a" * 64,
        width=1200,
        height=1700,
        mp=2.04,
    )
    emitter.emit("run", "run.started", input="打上花火/1.png", song="打上花火")

    text = stream.getvalue()
    lines = text.splitlines()
    assert len(lines) == 2
    assert text.endswith("\n")
    for line in lines:
        assert json.loads(line)["v"] == 1
    # ensure_ascii=False：中文原样写出，不变成 \uXXXX。
    assert "打上花火" in text
    assert "\\u" not in text


def test_timestamp_is_utc_with_milliseconds():
    stream = io.StringIO()
    event = Emitter(stream).emit("run", "run.started")

    assert TIMESTAMP_RE.fullmatch(event.ts)
    parsed = datetime.strptime(event.ts, "%Y-%m-%dT%H:%M:%S.%fZ").replace(
        tzinfo=timezone.utc
    )
    assert abs((datetime.now(timezone.utc) - parsed).total_seconds()) < 5


@pytest.mark.parametrize(
    ("name", "rendered"),
    [
        ("locate.done", "0 systems, 0 measures"),
        ("skeleton.done", None),
        ("read.done", "0/0 systems, 0 calls, 0 empty returns"),
        ("verify.done", "0 alarms"),
        ("build.written", None),
    ],
)
def test_known_event_with_empty_data_does_not_crash(name, rendered):
    """缺字段（§10.3 回放旧事件）：能渲染的给零值摘要，读不出内容的返回 None、不抛。"""
    line = HumanRenderer().render(_event("x", name, {}))

    if rendered is None:
        assert line is None
    else:
        assert line is not None and rendered in line
        assert "\n" not in line


def test_file_sink_writes_ndjson_even_when_human_is_requested(tmp_path):
    path = tmp_path / "events.ndjson"
    sink = open_sink(path, "human")
    try:
        # §10.2：文件里只写 NDJSON 行，human 渲染只用于终端。
        assert sink.fmt == "ndjson"
        Emitter(sink.stream).emit("run", "run.started", song="打上花火")
    finally:
        sink.close()

    raw = path.read_text(encoding="utf-8")
    assert raw.endswith("\n")
    assert len(raw.splitlines()) == 1
    assert json.loads(raw)["data"]["song"] == "打上花火"
    assert sink.stream.closed


