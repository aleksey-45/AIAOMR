"""程序路由：机械操作注册表、页面画像与三态读数模式（计划 T1）。"""

from __future__ import annotations

import json
from pathlib import Path

from aiaomr.cli.stage_read import (
    READ_MODE_GEOMETRY,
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


def make_profile(suspicious: int = 0, total: int = 102) -> PageProfile:
    return PageProfile(
        pages=1, width=1600, height=420, megapixels=0.672, skew_deg=0.2,
        color_ratio=0.0, blur=120.0, noise=0.01, staff_line_confidence=0.98,
        tab_line_confidence=0.97, suspicious=suspicious, total=total,
    )


def test_suspicious_ratio_uses_strict_greater_than():
    assert choose_route(make_profile(39, 78), 3).mode == MODE_HYBRID
    assert choose_route(make_profile(40, 79), 3).mode == MODE_MODEL


def test_clean_class3_routes_to_default_pipeline():
    decision = choose_route(make_profile(0, 102), 3)

    assert decision.mode == READ_MODE_GEOMETRY
    assert decision.ops == default_ops(READ_MODE_GEOMETRY)
    assert "read.tab_geometry" in decision.ops
    assert decision.confidence == 1.0
    assert decision.warnings == ()
    assert "clean_geometry" in decision.reasons


def test_unknown_op_id_falls_back_to_default_route_with_warning():
    request = ("read.no_such_operation",)

    decision = choose_route(make_profile(0, 102), 3, requested_ops=request)

    assert decision.mode == MODE_GEOMETRY
    assert decision.ops == default_ops(MODE_GEOMETRY)
    assert decision.warnings
    assert "read.no_such_operation" in " ".join(decision.warnings)
    assert decision.confidence < 1.0


def test_validate_rejects_op_without_its_prerequisites():
    problems = OperationRegistry.validate(("read.tab_geometry",))

    assert len(problems) == 1
    assert "read.tab_geometry" in problems[0]
    assert "read.rhythm_geometry" in problems[0]
    assert "缺少前置操作" in problems[0]


def test_model_all_falls_back_to_tab_geometry_when_prerequisite_missing():
    request = ("locate.systems", "read.rhythm_geometry", "read.model_all")

    decision = choose_route(make_profile(0, 102), 3, requested_ops=request)

    assert decision.ops == (
        "normalize.detection_gray", "normalize.adaptive_cut", "locate.systems",
        "read.rhythm_geometry", "read.tab_geometry",
    )
    assert "read.model_all" not in decision.ops
    assert "requested_ops_fallback" in decision.reasons
    assert any("read.model_all" in warning and "read.tab_geometry" in warning
               for warning in decision.warnings)
    assert decision.confidence < 1.0


def test_decision_payload_is_flat_and_json_serializable():
    profile = make_profile(34, 162)

    payload = choose_route(profile, 3).payload(profile)

    assert set(payload) == {"mode", "ops", "params", "confidence", "reasons",
                            "warnings", "profile"}
    assert set(payload["profile"]) == {
        "pages", "width", "height", "megapixels", "skewDeg", "colorRatio", "blur",
        "noise", "staffLineConfidence", "tabLineConfidence", "suspicious", "total"}
    assert json.loads(json.dumps(payload, ensure_ascii=False)) == payload


REAL_PAGE = Path(__file__).resolve().parents[2] / "tests/fixtures/staff/gallery/export/page01.png"


