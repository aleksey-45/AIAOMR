"""AI 路由决策（L3，计划 T5）：干净短路、权威闭集、失败回落默认、事件与计费接线。"""

from __future__ import annotations

import json
from decimal import Decimal
from types import SimpleNamespace

import pytest

from aiaomr.cli.route import stage_route
from aiaomr.kernel.errors import ErrorCode
from aiaomr.providers.base import ProviderError, VisionResponse
from aiaomr.score.ai_router import (
    SOURCE_AI,
    SOURCE_FALLBACK,
    SOURCE_PROGRAM,
    choose_ai_route,
    profile_is_clean,
)
from aiaomr.score.route import (
    MODE_GEOMETRY,
    MODE_HYBRID,
    MODE_MODEL,
    OperationRegistry,
    PageProfile,
    choose_route,
    default_ops,
)

ALLOWED = tuple(spec.op_id for spec in OperationRegistry.all())
DEFAULT_OPS = ("read.rhythm_geometry", "read.tab_geometry")


def clean_profile(**overrides) -> PageProfile:
    base = {
        "pages": 4, "width": 4960, "height": 7015, "megapixels": 34.794,
        "skew_deg": 0.0, "color_ratio": 0.0005, "blur": 1792.0, "noise": 0.0001,
        "staff_line_confidence": 0.9997, "tab_line_confidence": 0.98,
        "suspicious": 0, "total": 0,
    }
    base.update(overrides)
    return PageProfile(**base)


def ai_payload(ops: tuple[str, ...] = (*DEFAULT_OPS, "read.model_review")) -> str:
    return json.dumps({
        "inputClass": 3,
        "pages": [{"page": 1, "ops": list(ops), "params": {}, "confidence": 0.82,
                   "reasons": ["彩色覆盖 2%，建议混合"]}],
    }, ensure_ascii=False)


class FakeProvider:
    def __init__(self, contents: list[str] | None = None, error=None):
        self.contents = list(contents or [])
        self.error = error
        self.calls = 0
        self.cost_cny = lambda usage: Decimal("0.0001")

    def read(self, request):
        self.calls += 1
        if self.error is not None:
            raise self.error
        index = min(self.calls - 1, len(self.contents) - 1) if self.contents else 0
        content = self.contents[index] if self.contents else ""
        return VisionResponse(content=content, usage={"prompt_tokens": 9, "completion_tokens": 5},
                              duration_ms=1)


class FakeReporter:
    def __init__(self) -> None:
        self.events: list[tuple[str, str, dict]] = []

    def emit(self, stage: str, event: str, **data) -> None:
        self.events.append((stage, event, data))


class FakeGuard:
    def __init__(self) -> None:
        self.charges: list[dict] = []

    def charge(self, reporter, out_dir, provider, usage, *, label, stage, cumulative_check):
        self.charges.append({"label": label, "stage": stage, "usage": usage,
                             "cumulative_check": cumulative_check})
        return None


class FakeCtx:
    def __init__(self, profile, *, input_class: int = 3, out_dir=None):
        self.args = SimpleNamespace(input_class=input_class, provider="stub", api_key=None)
        self.profile = profile
        self.sha = "a" * 64
        self.out_dir = out_dir
        self.reporter = FakeReporter()
        self.guard = FakeGuard()
        self.stage_events: list[tuple] = []

    def stage_begin(self, name: str) -> float:
        self.stage_events.append(("begin", name))
        return 0.0

    def stage_end(self, name: str, start: float, **data) -> None:
        self.stage_events.append(("end", name, data))


def _events(ctx: FakeCtx, name: str) -> list[dict]:
    return [data for stage, event, data in ctx.reporter.events if event == name]


# --- 干净判据 ---------------------------------------------------------------

def test_clean_profile_short_circuits_without_provider_call(tmp_path):
    provider = FakeProvider([ai_payload()])

    result = choose_ai_route(clean_profile(), 3, provider, tmp_path, "a" * 64)

    assert result.source == SOURCE_PROGRAM
    assert result.calls == 0
    assert result.clean_reasons == ()
    assert provider.calls == 0
    assert result.decision.mode == choose_route(clean_profile(), 3).mode


@pytest.mark.parametrize(
    ("overrides", "reason"),
    [
        ({"input_class": 5}, "input_class_not_3"),
        ({"megapixels": 1.39}, "resolution_out_of_range"),
        ({"megapixels": 220.0}, "resolution_out_of_range"),
        ({"skew_deg": 2.5}, "skew_too_large"),
        ({"color_ratio": 0.0208}, "color_coverage"),
        ({"noise": 0.18}, "noise_too_high"),
        ({"staff_line_confidence": 0.0}, "staff_line_low_confidence"),
        ({"tab_line_confidence": 0.0}, "tab_line_low_confidence"),
    ],
)
def test_profile_is_clean_reports_degradation(overrides, reason):
    input_class = overrides.pop("input_class", 3)
    profile = clean_profile(**overrides)

    clean, reasons = profile_is_clean(profile, input_class)

    assert clean is False
    assert reason in reasons


def test_profile_is_clean_accepts_clean_page():
    assert profile_is_clean(clean_profile(), 3) == (True, ())


# --- AI 路径与回落 ----------------------------------------------------------

def test_ai_route_maps_registry_ops_into_decision(tmp_path):
    profile = clean_profile(color_ratio=0.0208, suspicious=34, total=162)
    provider = FakeProvider([ai_payload()])

    result = choose_ai_route(profile, 3, provider, tmp_path, "a" * 64)

    assert result.source == SOURCE_AI
    assert result.calls == 1
    assert result.cached is False
    assert provider.calls == 1
    assert "read.model_review" in result.decision.ops
    assert result.decision.mode == choose_route(profile, 3, requested_ops=result.decision.ops).mode
    assert result.decision.confidence == pytest.approx(0.82)
    assert "彩色覆盖" in " ".join(result.decision.reasons)
    assert result.pages and result.pages[0]["page"] == 1


def test_ai_route_falls_back_on_schema_error(tmp_path):
    profile = clean_profile(color_ratio=0.0208)
    provider = FakeProvider(["oops", "still oops"])

    result = choose_ai_route(profile, 3, provider, tmp_path, "a" * 64)

    assert result.source == SOURCE_FALLBACK
    assert result.calls == 2
    assert provider.calls == 2
    assert result.warnings and "E_VLM_SCHEMA" in result.warnings[0]
    assert result.decision.ops == choose_route(profile, 3).ops
    default = choose_route(profile, 3)
    assert result.decision.ops == default.ops


def test_ai_route_falls_back_on_http_error(tmp_path):
    profile = clean_profile(noise=0.18)
    provider = FakeProvider(error=ProviderError(ErrorCode.E_VLM_HTTP, "网络失败"))

    result = choose_ai_route(profile, 3, provider, tmp_path, "a" * 64)

    assert result.source == SOURCE_FALLBACK
    assert result.calls == 1
    assert "E_VLM_HTTP" in result.warnings[0]


def test_ai_route_reuses_cache(tmp_path):
    profile = clean_profile(color_ratio=0.0208)
    first = FakeProvider([ai_payload()])
    choose_ai_route(profile, 3, first, tmp_path, "a" * 64)
    second = FakeProvider(error=ProviderError(ErrorCode.E_VLM_HTTP, "不应被调用"))

    result = choose_ai_route(profile, 3, second, tmp_path, "a" * 64)

    assert result.source == SOURCE_AI
    assert result.cached is True
    assert result.calls == 0
    assert second.calls == 0


def test_ai_route_unknown_ops_end_in_fallback(tmp_path):
    profile = clean_profile(color_ratio=0.0208)
    bad = json.dumps({"inputClass": 3, "pages": [{
        "page": 1, "ops": ["read.no_such_operation"], "params": {},
        "confidence": 0.5, "reasons": [],
    }]})
    provider = FakeProvider([bad, bad])

    result = choose_ai_route(profile, 3, provider, tmp_path, "a" * 64)

    assert result.source == SOURCE_FALLBACK
    assert result.warnings


# --- cli/route.py 事件与兜底 ------------------------------------------------

def test_stage_route_clean_emits_skipped_without_call(tmp_path):
    ctx = FakeCtx(clean_profile(), out_dir=tmp_path)

    stage_route(ctx)

    skipped = _events(ctx, "route.skipped")
    assert len(skipped) == 1
    assert skipped[0]["reasons"] == ["clean_short_circuit"]
    assert skipped[0]["calls"] == 0
    assert ctx.requested_ops is None
    assert _events(ctx, "route.proposed") == []
    assert ("begin", "route") in ctx.stage_events
    assert any(kind == "end" and ctx.stage_events[index][1] == "route"
               for index, (kind, *_rest) in enumerate(ctx.stage_events))


def test_stage_route_class_not_3_skips_without_profile_requirement(tmp_path):
    ctx = FakeCtx(None, input_class=5, out_dir=tmp_path)

    stage_route(ctx)

    skipped = _events(ctx, "route.skipped")
    assert len(skipped) == 1
    assert skipped[0]["reasons"] == ["input_class_not_3"]
    assert ctx.requested_ops is None


def test_stage_route_missing_profile_skips(tmp_path):
    ctx = FakeCtx(None, out_dir=tmp_path)

    stage_route(ctx)

    assert _events(ctx, "route.skipped")[0]["reasons"] == ["no_profile"]


def test_stage_route_ai_emits_proposed_and_sets_requested_ops(tmp_path):
    ctx = FakeCtx(clean_profile(color_ratio=0.0208, suspicious=34, total=162), out_dir=tmp_path)
    provider = FakeProvider([ai_payload()])

    stage_route(ctx, provider=provider)

    proposed = _events(ctx, "route.proposed")
    assert len(proposed) == 1
    event = proposed[0]
    assert event["source"] == SOURCE_AI
    assert event["calls"] == 1
    assert "read.model_review" in event["ops"]
    assert event["pages"]
    assert ctx.requested_ops == tuple(event["ops"])
    assert len(ctx.guard.charges) == 1
    assert ctx.guard.charges[0]["label"] == "路由调用"


def test_stage_route_catches_unexpected_exception_and_falls_back(tmp_path):
    ctx = FakeCtx(clean_profile(color_ratio=0.0208), out_dir=tmp_path)

    class ExplodingProvider(FakeProvider):
        def read(self, request):
            raise RuntimeError("boom")

    stage_route(ctx, provider=ExplodingProvider())

    proposed = _events(ctx, "route.proposed")
    assert len(proposed) == 1
    assert proposed[0]["source"] == SOURCE_FALLBACK
    assert proposed[0]["warnings"]
    assert ctx.requested_ops is None
    assert ctx.route_source == SOURCE_FALLBACK


def test_stage_route_default_mode_is_programmatic_after_read_stats(tmp_path):
    profile = clean_profile(color_ratio=0.0208)
    with_stats = profile.with_read_stats(34, 162)
    ctx = FakeCtx(profile, out_dir=tmp_path)
    stage_route(ctx, provider=FakeProvider([ai_payload()]))
    assert ctx.requested_ops is not None
    final = choose_route(with_stats, 3, requested_ops=ctx.requested_ops)
    assert final.mode in (MODE_GEOMETRY, MODE_HYBRID, MODE_MODEL)
    assert "read.model_review" in final.ops
