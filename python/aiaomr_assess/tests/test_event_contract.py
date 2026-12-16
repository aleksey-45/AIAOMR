"""A10 CLI 事件契约：spec ↔ 源码 ↔ Python 消费方。

不运行 CLI / 流水线（离线）；把 docs/spec/event_schema_spec.md 当作契约来源，与
`src/cli` 的 emit_event 调用、Python 读取方行为做静态/单元级比对。
"""
from __future__ import annotations

import re
from pathlib import Path
from types import SimpleNamespace

from aiaomr_assess.cli import cli_io, cli_run

ROOT = Path(__file__).resolve().parents[3]
SPEC = ROOT / "docs" / "spec" / "event_schema_spec.md"
CLI_ROOT = ROOT / "src" / "cli"

# §3 字段表的契约镜像：必填=是 与 全部字段（含 否/条件）。文档与 C++ 契约测试同步改动。
EXPECTED_REQUIRED: dict[str, set[str]] = {
    "run.started": {"input", "song", "class", "until", "provider", "dump_level",
                    "review_level", "review"},
    "recognition.done": {"page", "class", "rows", "provider", "confidence", "duration_ms"},
    "purify.done": {"pages", "warnings", "class", "input_max_side_px", "page_max_side_px"},
    "skeleton.started": {"pages"},
    "skeleton.done": {"systems", "cells", "expanded_measures", "printed_read", "warnings"},
    "staff.done": {"cells", "noteheads", "stems", "beams", "flags", "timings_ms", "counts",
                   "cells_ms"},
    "measure.started": {"cells"},
    "measure.done": {"cells", "columns", "notes", "rests", "abstained", "failures",
                     "audit_skipped", "audit_warnings"},
    "write.started": {"out", "strict"},
    "write.done": {"out", "bytes", "measures", "incomplete_beats", "lossy", "lossy_reasons"},
    "review.render": {"total_ms", "pages"},
    "review.write_failed": {"stage", "operation", "message"},
    "run.finished": {"song", "until", "timings_ms", "review_errors"},
    "run.failed": {"code", "message"},
}
EXPECTED_ALL: dict[str, set[str]] = {
    **EXPECTED_REQUIRED,
    "measure.done": {"cells", "columns", "notes", "rests", "abstained", "failures",
                     "audit_skipped", "audit_warnings", "cell_failures"},
    "write.started": {"out", "strict", "score_doc"},
    "write.done": {"out", "bytes", "measures", "incomplete_beats", "lossy", "lossy_reasons",
                   "warnings", "repeat"},
    "run.finished": {"song", "until", "timings_ms", "review_errors", "review_render_ms",
                     "review_render_pages", "pages", "systems", "cells", "expanded_measures",
                     "columns", "notes", "rests", "abstained", "failures", "audit_skipped",
                     "audit_warnings", "cell_failures", "measure_cell_ms", "out", "bytes", "measures",
                     "incomplete_beats", "lossy", "lossy_reasons", "warnings"},
}
EXPECTED_OPTIONAL: dict[str, set[str]] = {
    "write.done": {"warnings", "repeat"},
    "measure.done": {"cell_failures"},
    "run.finished": {"review_render_ms", "review_render_pages"},
}
EXPECTED_CONDITIONAL: dict[str, set[str]] = {
    "write.started": {"score_doc"},
    "run.finished": {"pages", "systems", "cells", "expanded_measures", "columns", "notes",
                     "rests", "abstained", "failures", "audit_skipped", "audit_warnings",
                     "cell_failures", "measure_cell_ms", "out", "bytes", "measures", "incomplete_beats", "lossy",
                     "lossy_reasons", "warnings"},
}


def _spec() -> str:
    return SPEC.read_text(encoding="utf-8")


def _emitted_event_names() -> set[str]:
    """从 src/cli 生产源码的 emit_event(...) 调用提取实际发射的事件名（排除 tests）。"""
    names: set[str] = set()
    pattern = re.compile(r'emit_event\(\s*[^,\n]+,\s*"([a-z_]+\.[a-z_]+)"')
    for path in CLI_ROOT.rglob("*.cpp"):
        if "tests" in path.parts:
            continue
        names.update(pattern.findall(path.read_text(encoding="utf-8")))
    return names


def _table_events(text: str) -> set[str]:
    """§2 事件总表第一列的事件名。"""
    section = text.split("## 2.", 1)[1].split("## 3.", 1)[0]
    return set(re.findall(r"^\|\s*`([a-z_]+\.[a-z_]+)`\s*\|", section, re.MULTILINE))


def _field_tables(text: str) -> dict[str, dict[str, str]]:
    """§3 各事件字段表：{event: {field: 必填标记}}，标记为 是/否/条件。"""
    section = text.split("## 3.", 1)[1].split("## 4.", 1)[0]
    tables: dict[str, dict[str, str]] = {}
    current: str | None = None
    for line in section.splitlines():
        heading = re.match(r"^###\s+`([a-z_]+\.[a-z_]+)`", line)
        if heading:
            current = heading.group(1)
            tables[current] = {}
            continue
        if line.startswith("### "):
            current = None
            continue
        if current is None:
            continue
        row = re.match(r"^\|\s*`([^`]+)`\s*\|\s*(是|否|条件)\s*\|", line)
        if row:
            tables[current][row.group(1)] = row.group(2)
    return tables


def _literal_event_payloads() -> dict[str, list[set[str]]]:
    """第三参为 Json{...} 字面量的 emit_event 调用：提取顶层字段名（变量 payload 跳过）。"""
    payloads: dict[str, list[set[str]]] = {}
    calls = re.compile(r'emit_event\(\s*[^,\n]+,\s*"([a-z_]+\.[a-z_]+)"\s*,')
    for path in CLI_ROOT.rglob("*.cpp"):
        if "tests" in path.parts:
            continue
        text = path.read_text(encoding="utf-8")
        for match in calls.finditer(text):
            start = match.end()
            depth = 1
            index = start
            while index < len(text) and depth > 0:
                char = text[index]
                if char == "(":
                    depth += 1
                elif char == ")":
                    depth -= 1
                index += 1
            payload = text[start:index - 1].strip()
            if not re.match(r"(?:common::)?Json\{", payload):
                continue
            keys: set[str] = set()
            for key in re.finditer(r'\{"([a-z_]+)"\s*,', payload):
                prefix = payload[:key.start()]
                if prefix.count("{") - prefix.count("}") == 1:
                    keys.add(key.group(1))
            payloads.setdefault(match.group(1), []).append(keys)
    return payloads


def test_spec_event_table_matches_emitted_events() -> None:
    emitted = _emitted_event_names()
    assert "run.started" in emitted and "run.finished" in emitted
    assert _table_events(_spec()) == emitted


def test_spec_schema_version_matches_cpp_constant() -> None:
    header = (CLI_ROOT / "core" / "events.hpp").read_text(encoding="utf-8")
    match = re.search(r"kEventSchemaVersion\s*=\s*(\d+)\s*;", header)
    assert match, "events.hpp 缺少 kEventSchemaVersion"
    spec_version = int(match.group(1))
    example = re.search(r'"schema_version":\s*(\d+)', _spec())
    assert example and int(example.group(1)) == spec_version
    assert "每个事件都带" in _spec()


def test_spec_field_tables_cover_required_optional_and_conditional_fields() -> None:
    tables = _field_tables(_spec())
    assert set(tables) == set(EXPECTED_REQUIRED)
    for event, required in EXPECTED_REQUIRED.items():
        fields = tables[event]
        assert {name for name, flag in fields.items() if flag == "是"} == required, event
        assert set(fields) == EXPECTED_ALL[event], event
        optional = EXPECTED_OPTIONAL.get(event, set())
        conditional = EXPECTED_CONDITIONAL.get(event, set())
        assert {name for name, flag in fields.items() if flag == "否"} == optional, event
        assert {name for name, flag in fields.items() if flag == "条件"} == conditional, event
        assert required.isdisjoint(optional), event
        assert required | optional | conditional == set(fields), event


def test_literal_emit_event_payloads_match_spec_field_tables() -> None:
    """字面量 emit_event 调用的顶层字段集合必须落在 spec 字段表内且覆盖全部必填字段。"""
    tables = _field_tables(_spec())
    payloads = _literal_event_payloads()
    # 关键事件必须由字面量覆盖（变量 payload 由 C++ 契约测试覆盖）。
    for event in ("run.started", "recognition.done", "purify.done", "skeleton.done",
                  "staff.done", "measure.started", "write.started", "review.write_failed",
                  "run.failed"):
        assert event in payloads, event
    for event, key_sets in payloads.items():
        assert event in tables, event
        allowed = set(tables[event])
        required = {name for name, flag in tables[event].items() if flag == "是"}
        for keys in key_sets:
            assert required <= keys <= allowed, (event, sorted(keys - required),
                                                 sorted(keys - allowed))


def test_events_spec_is_linked_from_primary_docs() -> None:
    for rel in ("README.md", "docs/architecture/outline.md", "docs/spec/manual_review_spec.md",
                "docs/spec/recognition_spec.md"):
        text = (ROOT / rel).read_text(encoding="utf-8")
        assert "event_schema_spec" in text, rel
    for rel in ("README.md", "docs/architecture/outline.md", "docs/spec/manual_review_spec.md"):
        assert "schema_version" in (ROOT / rel).read_text(encoding="utf-8"), rel
    # outline 不再使用已不存在的 stage.done。
    assert "stage.done" not in (ROOT / "docs/architecture/outline.md").read_text(encoding="utf-8")


def test_spec_exit_codes_and_review_error_mapping() -> None:
    text = _spec()
    exit_section = text.split("## 5.", 1)[1].split("## 6.", 1)[0]
    codes = set(re.findall(r"^\|\s*`([0-3])`\s*\|", exit_section, re.MULTILINE))
    assert codes == {"0", "1", "2", "3"}
    for code in ("E_WRITE", "E_TOOL", "E_INPUT", "E_CONFIG_ERROR", "E_BAD_ARGUMENTS"):
        assert f"`{code}`" in exit_section
    assert "E_BAD_ARGUMENTS" in (CLI_ROOT / "core" / "events.hpp").read_text(encoding="utf-8")
    assert "review_errors" in exit_section
    assert "`--review` 且 `review_errors` 非空" in exit_section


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
