"""AI 路由决策（L3，计划 T5）：干净短路、权威闭集、失败回落默认、事件与计费接线。"""

from __future__ import annotations

import json
from decimal import Decimal

import pytest

from aiaomr.cli.route import stage_route
from aiaomr.providers.base import VisionResponse
from aiaomr.score.ai_router import (
    SOURCE_AI,
    SOURCE_FALLBACK,
    SOURCE_PROGRAM,
    choose_ai_route,
)
from aiaomr.score.route import (
    OperationRegistry,
    PageProfile,
    choose_route,
)
from tests.fixtures.fakes import make_ctx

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


class FakeGuard:
    def __init__(self) -> None:
        self.charges: list[dict] = []

    def charge(self, reporter, out_dir, provider, usage, *, label, stage, cumulative_check):
        self.charges.append({"label": label, "stage": stage, "usage": usage,
                             "cumulative_check": cumulative_check})
        return None


def _ctx(profile, *, input_class: int = 3, out_dir=None):
    """CLI `stage_route` 需要的最小上下文：profile + 假 Reporter/Guard。"""
    return make_ctx(
        profile=profile,
        out_dir=out_dir,
        sha="a" * 64,
        args={"input_class": input_class, "provider": "stub", "api_key": None},
        guard=FakeGuard(),
    )


# --- 干净判据 ---------------------------------------------------------------

def test_clean_profile_short_circuits_without_provider_call(tmp_path):
    provider = FakeProvider([ai_payload()])

    result = choose_ai_route(clean_profile(), 3, provider, tmp_path, "a" * 64)

    assert result.source == SOURCE_PROGRAM
    assert result.calls == 0
    assert result.clean_reasons == ()
    assert provider.calls == 0
    assert result.decision.mode == choose_route(clean_profile(), 3).mode


# --- AI 路径与回落 ----------------------------------------------------------

def test_ai_route_maps_registry_ops_into_decision(tmp_path):
    profile = clean_profile(color_ratio=0.0208, suspicious=34, total=162)
    provider = FakeProvider([ai_payload()])

    result = choose_ai_route(profile, 3, provider, tmp_path, "a" * 64)

    assert result.source == SOURCE_AI
    assert result.calls == 1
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
    default = choose_route(profile, 3)
    assert result.decision.ops == default.ops


# --- cli/route.py 事件与兜底 ------------------------------------------------

def test_stage_route_class_not_3_skips_without_profile_requirement(tmp_path):
    ctx = _ctx(None, input_class=5, out_dir=tmp_path)

    stage_route(ctx)

    skipped = ctx.reporter.named("route.skipped")
    assert len(skipped) == 1
    assert skipped[0]["reasons"] == ["input_class_not_3"]
    assert ctx.requested_ops is None


