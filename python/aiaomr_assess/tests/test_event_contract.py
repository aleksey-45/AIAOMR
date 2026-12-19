"""Python CLI 事件消费测试。

事件信封/字段表/退出码契约由 C++ `event_contract_test.cpp` 与 docs/spec 覆盖；
这里只保留 Python 读取方（parse_events / events_review_errors / attach）的行为。
"""
from __future__ import annotations

from pathlib import Path
from types import SimpleNamespace

from aiaomr_assess.cli import cli_io, cli_run


def test_python_parse_events_keeps_schema_envelope_and_skips_non_json() -> None:
    line = '{"data":{"lossy":false},"event":"write.done","schema_version":1}'
    events = cli_io.parse_events("human log line\n" + line + "\n\n")
    assert events == [{"event": "write.done", "schema_version": 1,
                       "data": {"lossy": False}}]
    assert events[0]["schema_version"] == 1


def test_python_events_review_errors_accepts_new_envelope_and_legacy_stream() -> None:
    errors = [{"stage": "write", "operation": "copy", "message": "cannot copy final gp5"}]
    new_stream = [
        {"event": "review.write_failed", "schema_version": 1, "data": errors[0]},
        {"event": "run.finished", "schema_version": 1, "data": {"review_errors": errors}},
    ]
    legacy_stream = [{"event": "run.finished", "data": {"review_errors": errors}}]
    assert cli_run.events_review_errors(new_stream) == errors
    assert cli_run.events_review_errors(legacy_stream) == errors
    assert cli_run.events_review_errors(
        [{"event": "run.finished", "schema_version": 1, "data": {}}]) == []
    # 新信封下无 review_errors 的旧 run.finished 仍返回空列表。
    assert cli_run.events_review_errors([{"event": "run.finished"}]) == []


def test_python_attach_final_gp5_consumes_write_events_with_schema_version(
        tmp_path: Path) -> None:
    unit = SimpleNamespace(unit_id="song")
    out_dir = tmp_path / "out"
    review_dir = tmp_path / "review"
    out_dir.mkdir()
    review_dir.mkdir()
    (out_dir / "song.gp5").write_bytes(b"gp5")
    events = [
        {"event": "write.started", "schema_version": 1,
         "data": {"out": "out/song.gp5", "strict": False}},
        {"event": "write.done", "schema_version": 1,
         "data": {"out": "out/song.gp5", "bytes": 3, "measures": 1, "incomplete_beats": 0,
                  "lossy": True,
                  "lossy_reasons": [{"code": "empty_measure", "message": "空小节"}],
                  "warnings": ["w"]}},
        {"event": "run.finished", "schema_version": 1,
         "data": {"review_errors": [{"stage": "write", "operation": "index",
                                     "message": "index boom"}]}},
    ]
    base: dict = {}
    checks: dict = {}
    cli_run._attach_final_gp5(out_dir, review_dir, unit, base, checks, events)
    assert checks["review_final_gp5"] is True
    assert base["write"] == {
        "bytes": 3, "measures": 1, "incomplete_beats": 0, "lossy": True,
        "lossy_reasons": [{"code": "empty_measure", "message": "空小节"}],
        "strict": False,
    }
    assert base["review_errors"] == [
        {"stage": "write", "operation": "index", "message": "index boom"}]
    assert "review 失败" in base["error"]
