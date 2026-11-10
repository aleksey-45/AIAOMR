"""程序路由：机械操作注册表、页面画像与三态读数模式（计划 T1）。"""

from __future__ import annotations

import json
from collections import Counter
from pathlib import Path

import numpy as np
import pytest
from PIL import Image

from aiaomr.cli.stage_read import (
    READ_MODE_GEOMETRY,
    READ_MODE_HYBRID,
    READ_MODE_MODEL,
    choose_read_mode,
)
from aiaomr.score import route
from aiaomr.score.locate.page import locate, page_facts_of
from aiaomr.score.route import (
    MODE_GEOMETRY,
    MODE_HYBRID,
    MODE_MODEL,
    PREPROCESS_VERSION,
    OperationRegistry,
    PageProfile,
    PreProfile,
    choose_route,
    default_ops,
    measure_preprofile,
    plan_preprocess,
)
from tests.fixtures.pages import one_system_page


def make_profile(suspicious: int = 0, total: int = 102) -> PageProfile:
    return PageProfile(
        pages=1, width=1600, height=420, megapixels=0.672, skew_deg=0.2,
        color_ratio=0.0, blur=120.0, noise=0.01, staff_line_confidence=0.98,
        tab_line_confidence=0.97, suspicious=suspicious, total=total,
    )


def write_page(tmp_path, arr: np.ndarray) -> str:
    path = tmp_path / "page.png"
    Image.fromarray(arr).convert("RGB").save(path)
    return str(path)


@pytest.mark.parametrize(
    ("input_class", "suspicious", "total"),
    [
        (1, 0, 80),
        (6, 0, 10),
        (3, 73, 78),
        (3, 0, 78),
        (3, 34, 162),
        (3, 39, 78),
        (3, 40, 80),
        (3, 1, 102),
        (3, 2, 3),
        (3, 0, 0),
    ],
)
def test_three_state_route_matches_choose_read_mode(input_class, suspicious, total):
    profile = make_profile(suspicious, total)

    decision = choose_route(profile, input_class)

    assert decision.mode == choose_read_mode(input_class, suspicious, total)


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


def test_registry_treats_unknown_op_id_as_illegal():
    with pytest.raises(ValueError):
        OperationRegistry.resolve("read.no_such_operation")
    assert OperationRegistry.validate(("read.no_such_operation",))


def test_registered_ops_have_schema_prerequisites_and_fallback():
    known = {spec.op_id for spec in OperationRegistry.all()}
    assert {"read.rhythm_geometry", "read.tab_geometry", "read.model_review",
            "read.model_all", "normalize.detection_gray", "locate.systems",
            "reject.unreadable_input"} <= known
    for spec in OperationRegistry.all():
        assert isinstance(spec.params, dict)
        assert set(spec.requires) <= known
        assert spec.fallback is None or spec.fallback in known


def test_default_routes_respect_prerequisites():
    for mode in (MODE_GEOMETRY, MODE_HYBRID, MODE_MODEL):
        ops = default_ops(mode)
        assert OperationRegistry.validate(ops) == ()
        for index, op_id in enumerate(ops):
            spec = OperationRegistry.resolve(op_id)
            for required in spec.requires:
                assert required in ops[:index]


def test_validate_rejects_op_without_its_prerequisites():
    problems = OperationRegistry.validate(("read.tab_geometry",))

    assert len(problems) == 1
    assert "read.tab_geometry" in problems[0]
    assert "read.rhythm_geometry" in problems[0]
    assert "缺少前置操作" in problems[0]


def test_validate_checks_prerequisite_order():
    problems = OperationRegistry.validate(
        ("normalize.detection_gray", "normalize.adaptive_cut",
         "read.rhythm_geometry", "locate.systems"))

    assert len(problems) == 1
    assert "read.rhythm_geometry" in problems[0]


def test_validate_rejects_pre_locate_ops_in_read_pipeline():
    problems = OperationRegistry.validate(("normalize.deskew",))

    assert problems
    assert "不属于读管线闭集" in problems[0]


def test_requested_ops_with_missing_prerequisites_are_completed():
    decision = choose_route(make_profile(0, 102), 3, requested_ops=("read.tab_geometry",))

    assert decision.ops == (
        "normalize.detection_gray", "normalize.adaptive_cut", "locate.systems",
        "read.rhythm_geometry", "read.tab_geometry",
    )
    assert decision.confidence == 1.0
    assert "requested_ops_completed" in decision.reasons
    assert any("补全" in warning for warning in decision.warnings)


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


def test_default_ops_are_returned_unchanged_when_requested():
    for mode in (MODE_GEOMETRY, MODE_HYBRID, MODE_MODEL):
        decision = choose_route(make_profile(0, 102), 3, requested_ops=default_ops(mode))

        assert decision.ops == default_ops(mode)
        assert decision.reasons == ("clean_geometry",)
        assert decision.warnings == ()
        assert decision.confidence == 1.0


def test_profile_measure_reuses_cv_metrics(tmp_path):
    arr, _bands = one_system_page(width=1600, height=420, deg=12, bars=(60, 500, 940))
    pageset, images = locate([write_page(tmp_path, arr)], 3)

    profile = PageProfile.measure(pageset, images)

    assert profile.pages == 1
    assert profile.width == 1600 and profile.height == 420
    assert profile.megapixels == pytest.approx(0.672)
    assert profile.color_ratio == 0.0
    assert profile.blur > 0.0
    assert 0.0 <= profile.noise <= 1.0
    assert profile.skew_deg == pytest.approx(0.0, abs=1e-6)
    assert profile.staff_line_confidence == pytest.approx(1.0)
    assert profile.tab_line_confidence == pytest.approx(1.0)
    assert profile.suspicious == 0 and profile.total == 0


def test_profile_is_deterministic(tmp_path):
    arr, _bands = one_system_page(width=1600, height=420, deg=12, bars=(60, 500, 940))
    pageset, images = locate([write_page(tmp_path, arr)], 3)

    assert PageProfile.measure(pageset, images) == PageProfile.measure(pageset, images)


def test_profile_color_ratio_counts_colored_coverage(tmp_path):
    arr, _bands = one_system_page(width=1600, height=420, deg=12)
    rgb = np.stack([arr, arr, arr], axis=-1)
    rgb[:40, :] = (40, 90, 200)
    pageset, images = locate([write_page(tmp_path, rgb)], 3)

    profile = PageProfile.measure(pageset, images)

    assert profile.color_ratio == pytest.approx(40 * 1600 / (1600 * 420), rel=0.01)


def test_with_read_stats_keeps_quality_axes(tmp_path):
    arr, _bands = one_system_page(width=1600, height=420, deg=12)
    pageset, images = locate([write_page(tmp_path, arr)], 3)
    measured = PageProfile.measure(pageset, images)

    profile = measured.with_read_stats(34, 162)

    assert profile.suspicious == 34 and profile.total == 162
    assert profile.blur == measured.blur
    assert profile.staff_line_confidence == measured.staff_line_confidence


def test_decision_payload_is_flat_and_json_serializable():
    profile = make_profile(34, 162)

    payload = choose_route(profile, 3).payload(profile)

    assert set(payload) == {"mode", "ops", "params", "confidence", "reasons",
                            "warnings", "profile"}
    assert isinstance(payload["ops"], list) and isinstance(payload["params"], dict)
    assert set(payload["profile"]) == {
        "pages", "width", "height", "megapixels", "skewDeg", "colorRatio", "blur",
        "noise", "staffLineConfidence", "tabLineConfidence", "suspicious", "total"}
    assert json.loads(json.dumps(payload, ensure_ascii=False)) == payload


def test_mode_constants_are_shared_with_stage_read():
    assert (MODE_GEOMETRY, MODE_HYBRID, MODE_MODEL) == (
        READ_MODE_GEOMETRY, READ_MODE_HYBRID, READ_MODE_MODEL)


def test_preprofile_is_reexported_from_route():
    """I3：pre-locate 画像从 `score/route.py` 转出（spec 引用 route.py 不破）。"""
    from aiaomr.score import preprofile

    assert PreProfile is preprofile.PreProfile
    assert measure_preprofile is preprofile.measure_preprofile
    assert plan_preprocess is preprofile.plan_preprocess


def test_preprocess_op_ids_are_registered_but_not_in_default_route():
    pre_ops = {spec.op_id for spec in OperationRegistry.preprocess_ops()}
    assert pre_ops == {"normalize.deskew", "normalize.lowres"}
    assert not pre_ops & {spec.op_id for spec in OperationRegistry.all()}
    for mode in (MODE_GEOMETRY, MODE_HYBRID, MODE_MODEL):
        assert "normalize.deskew" not in default_ops(mode)
        assert "normalize.lowres" not in default_ops(mode)
    assert PREPROCESS_VERSION == "1"


REAL_PAGE = Path(__file__).resolve().parents[2] / "tests/fixtures/staff/gallery/export/page01.png"


def test_profile_with_facts_matches_recompute_synthetic(tmp_path):
    """带 facts 与重算的画像逐字段相等：复用只省时间，不改任何读数。"""
    arr, _bands = one_system_page(width=1600, height=420, deg=12, bars=(60, 500, 940))
    pageset, images = locate([write_page(tmp_path, arr)], 3)
    facts = [page_facts_of(item) for item in pageset.pages]
    assert all(fact is not None for fact in facts)

    reused = PageProfile.measure(pageset, images, facts=facts)
    recomputed = PageProfile.measure(pageset, images)

    assert reused.summary() == recomputed.summary()


@pytest.mark.slow
def test_profile_with_facts_matches_recompute_on_real_page():
    """真图门（4960×7015 gallery 导出页）：`PageProfile.summary()` 逐字段相等。"""
    pageset, images = locate([str(REAL_PAGE)], 3)
    facts = [page_facts_of(item) for item in pageset.pages]
    assert all(fact is not None for fact in facts)

    reused = PageProfile.measure(pageset, images, facts=facts)
    recomputed = PageProfile.measure(pageset, images)

    assert reused.summary() == recomputed.summary()
    assert reused.pages == 1 and reused.total == 0


def test_page_facts_skip_expensive_scans(tmp_path, monkeypatch):
    """带 facts 时画像不再重算 detection_gray/adaptive_cut/line_runs/ink_extents；缺 facts 才回落。"""
    arr, _bands = one_system_page(width=1600, height=420, deg=12, bars=(60, 500, 940))
    pageset, images = locate([write_page(tmp_path, arr)], 3)
    facts = [page_facts_of(item) for item in pageset.pages]
    calls: Counter = Counter()
    scanners = ("detection_gray", "adaptive_cut", "line_runs", "ink_extents")

    for name in scanners:
        real = getattr(route, name)

        def counting(*args, _real=real, _name=name, **kwargs):
            calls[_name] += 1
            return _real(*args, **kwargs)

        monkeypatch.setattr(route, name, counting)

    PageProfile.measure(pageset, images, facts=facts)
    assert calls == Counter()

    PageProfile.measure(pageset, images)
    assert calls == Counter({name: 1 for name in scanners})

