"""`RunContext` 字段契约：跨阶段状态登记为 dataclass 字段，不再靠动态属性传递。"""

from __future__ import annotations

import dataclasses
from types import SimpleNamespace

from aiaomr.cli.context import RunContext


def _context(tmp_path) -> RunContext:
    return RunContext(
        args=SimpleNamespace(input_class=3),
        cfg=SimpleNamespace(),
        song="t",
        out_dir=tmp_path,
        reporter=SimpleNamespace(),
        started=0.0,
    )


def _field_names() -> set[str]:
    return {item.name for item in dataclasses.fields(RunContext)}


def test_cross_stage_attributes_are_declared_fields():
    expected = {
        "profile", "preloaded_images", "printed_chain", "numbering_grid",
        "requested_ops", "route_result", "route_source", "audit_available",
        "unreadable_measures", "class5_alignment",
    }

    assert expected <= _field_names()


def test_write_only_fields_are_gone():
    names = _field_names()

    assert "budget" not in names
    assert "tab" not in names
    assert "total_measures" not in names


def test_defaults_match_previous_getattr_fallbacks(tmp_path):
    ctx = _context(tmp_path)

    assert ctx.profile is None
    assert ctx.preloaded_images is None
    assert ctx.printed_chain is None
    assert ctx.numbering_grid == []
    assert ctx.requested_ops is None
    assert ctx.route_result is None
    assert ctx.route_source == "skipped"
    assert ctx.audit_available is None
    assert not ctx.unreadable_measures
    assert ctx.class5_alignment is None


def test_writes_stay_inside_declared_fields(tmp_path):
    ctx = _context(tmp_path)

    ctx.profile = SimpleNamespace(pages=1)
    ctx.preloaded_images = []
    ctx.printed_chain = object()
    ctx.numbering_grid = [{"page": 1}]
    ctx.requested_ops = ()
    ctx.route_result = None
    ctx.route_source = "fallback"
    ctx.audit_available = False
    ctx.unreadable_measures = {2}
    ctx.class5_alignment = object()

    assert set(vars(ctx)) == _field_names()


def test_mutable_defaults_are_per_instance(tmp_path):
    first, second = _context(tmp_path), _context(tmp_path)

    first.numbering_grid.append({"page": 1})
    first.stage_ms["read"] = 1

    assert second.numbering_grid == []
    assert second.stage_ms == {}
