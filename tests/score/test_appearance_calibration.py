"""外观宽分布软分与运行时自校准（task-24）。"""

from __future__ import annotations

import json
import logging
from types import SimpleNamespace

import pytest

from aiaomr.score.locate.staff.appearance_calibration import (
    APPEARANCE_MIN_SAMPLES,
    PRIORS,
    AppearanceCalibration,
    build_calibration,
    collect_samples,
    feature_stats,
    log_page_appearance,
    staff_spacing,
    stem_length_calibration,
    stem_length_ok,
)


def _symbols(**kwargs):
    fields = {"stems": (), "heads": (), "beams": (), "flags": ()}
    fields.update(kwargs)
    return SimpleNamespace(**fields)


def _system(spacing: float = 14.0, system_id: int = 3):
    lines = [100.0 + spacing * index for index in range(5)]
    return SimpleNamespace(id=system_id, staffLines=lines)


def test_shifted_distribution_stays_supported_while_prior_band_would_cut() -> None:
    """字体整体变宽（head 宽 +35%）时，本页分布接管：原 prior 带上界外仍算 support。"""
    shifted = [1.95, 2.0, 1.98, 2.02, 2.05, 1.96, 1.99, 2.01, 2.03, 1.97]
    stats = feature_stats("head_width_deg", shifted)

    assert not stats.fallback
    assert stats.supported(2.0)
    assert not PRIORS["head_width_deg"].low <= 2.0 <= PRIORS["head_width_deg"].high
    assert stats.soft(2.0) > stats.soft(2.3)


def test_degenerate_samples_fall_back_to_fixed_prior() -> None:
    """样本不足 → 固定 prior 带与 sigma；不拿少量符号硬标定。"""
    stats = feature_stats("dot_side_deg", [0.40, 0.41, 0.39])

    assert stats.fallback is True
    assert stats.n == 3 < APPEARANCE_MIN_SAMPLES
    assert (stats.low, stats.high) == (
        PRIORS["dot_side_deg"].low, PRIORS["dot_side_deg"].high)
    empty = feature_stats("dot_side_deg", [])
    assert empty.fallback is True
    assert empty.center == PRIORS["dot_side_deg"].center


def test_soft_score_is_monotonic_and_zero_outside_extreme_band() -> None:
    stats = feature_stats("beam_thickness_deg",
                          [0.30, 0.31, 0.29, 0.32, 0.28, 0.33, 0.30, 0.31, 0.29, 0.32])
    center = stats.soft(stats.center)

    assert center == pytest.approx(1.0, abs=1e-9)
    assert stats.soft(stats.center + stats.sigma) < center
    assert stats.soft(stats.center + 2 * stats.sigma) < stats.soft(stats.center + stats.sigma)
    assert stats.soft(stats.high + 0.01) == 0.0
    assert stats.soft(stats.low - 0.01) == 0.0


def test_class3_never_calibrates_and_degenerate_deg_is_gated() -> None:
    """class-3（deg>24）不接线；deg<=0 也不建分布。"""
    samples = {"stem_length_spacing": [3.0, 3.2, 3.4, 3.1, 3.3, 3.5, 3.0, 3.2, 3.4, 3.1]}

    assert build_calibration(30.0, samples) is None
    assert build_calibration(0.0, samples) is None
    assert build_calibration(-1.0, samples) is None
    video = build_calibration(13.25, samples)
    assert isinstance(video, AppearanceCalibration)
    assert video.summary()["deg"] == 13.25


def test_wide_bounds_clip_to_physical_limits_and_do_not_explode() -> None:
    """极端分布只剪物理不可能/明显离群：带宽夹在 prior 物理界内，候选数有界。"""
    wild = [100.0, 1000.0, 0.0001, 5000.0, 900.0, 800.0, 700.0, 600.0, 2000.0, 3000.0]
    stats = feature_stats("head_width_deg", wild)

    prior = PRIORS["head_width_deg"]
    assert prior.physical_low <= stats.low < stats.high <= prior.physical_high
    rejected = [value for value in wild if not stats.supported(value)]
    assert len(rejected) == len(wild)
    normal = [1.4, 1.5, 1.6]
    assert all(stats.supported(value) for value in normal)


def test_stem_length_soft_rule_uses_calibrated_band_and_never_hard_rejects_headed() -> None:
    """有头短干（断段/裁切）弱支撑保留；无头落带外才拒绝；class-3 走原窄带。"""
    groups = [{"top": 0.0, "bottom": length - 1.0} for length in
              (3.2, 3.4, 3.6, 3.5, 3.3, 3.7, 3.4, 3.6, 3.5, 3.3)]
    lines = [100.0, 112.0, 124.0, 136.0, 148.0]
    calibration = stem_length_calibration(13.25, groups, lines)

    assert calibration is not None
    assert stem_length_ok(3.5 * 12.0, lines, True, calibration, 13.25, 1.2, 5.5, 12.0)
    assert stem_length_ok(1.0 * 12.0, lines, True, calibration, 13.25, 1.2, 5.5, 12.0)
    assert not stem_length_ok(1.0 * 12.0, lines, False, calibration, 13.25, 1.2, 5.5, 12.0)
    assert stem_length_ok(11.0 * 12.0, lines, True, calibration, 13.25, 1.2, 5.5, 12.0)
    # class-3：calibration=None，保持原窄带 + 有头长干豁免。
    assert stem_length_ok(3.0 * 35.5, lines, False, None, 35.5, 1.2, 5.5, 12.0)
    assert not stem_length_ok(1.0 * 35.5, lines, False, None, 35.5, 1.2, 5.5, 12.0)
    assert not stem_length_ok(1.0 * 35.5, lines, True, None, 35.5, 1.2, 5.5, 12.0)

def test_collect_samples_and_staff_spacing() -> None:
    system = _system(spacing=12.0)
    stems = [SimpleNamespace(thickness=2.0, top=10.0, bottom=40.0)]
    heads = [SimpleNamespace(width=18.0, height=12.0)]
    beams = [SimpleNamespace(top=5.0, bottom=9.0)]
    flags = [SimpleNamespace(hooks=1, ink_bbox=(0.0, 0.0, 10.0, 15.0))]

    assert staff_spacing(system) == pytest.approx(12.0)
    samples = collect_samples(stems=stems, heads=heads, beams=beams, flags=flags,
                              deg=13.25, spacing_px=12.0)
    assert samples["stem_thickness_deg"] == [pytest.approx(2.0 / 13.25)]
    assert samples["stem_length_spacing"] == [pytest.approx(31.0 / 12.0)]
    assert samples["head_width_deg"] == [pytest.approx(18.0 / 13.25)]
    assert samples["beam_thickness_deg"] == [pytest.approx(4.0 / 13.25)]
    assert samples["flag_hook_height_deg"] == [pytest.approx(15.0 / 13.25)]
    assert staff_spacing(SimpleNamespace(staffLines=[])) == 0.0


def test_log_page_appearance_only_emits_class5_summary() -> None:
    system = _system(spacing=12.0, system_id=7)
    symbols = _symbols(
        stems=[SimpleNamespace(thickness=2.0, top=10.0, bottom=42.0)
               for _ in range(10)],
        heads=[SimpleNamespace(width=18.0, height=12.0) for _ in range(10)],
        beams=[SimpleNamespace(top=5.0, bottom=9.0) for _ in range(10)],
        flags=[],
    )
    logger = logging.getLogger("aiaomr.score.locate.staff.appearance_calibration")

    with_events: list[logging.LogRecord] = []

    class _Catcher(logging.Handler):
        def emit(self, record: logging.LogRecord) -> None:
            with_events.append(record)

    handler = _Catcher()
    logger.addHandler(handler)
    try:
        logger.setLevel(logging.INFO)
        summary = log_page_appearance(symbols, system, 13.25)
        assert summary is not None and summary["system"] == 7
        payload = json.loads(with_events[0].getMessage().split(" ", 1)[1])
        assert payload["features"]["stem_length_spacing"]["fallback"] is False
        assert with_events[0].getMessage().startswith("read.appearance ")
        with_events.clear()
        assert log_page_appearance(symbols, system, 35.5) is None
        assert with_events == []
    finally:
        logger.removeHandler(handler)
