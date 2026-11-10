"""`MeasureQuality`：五套并行置信度编码（status/abstain/sum/suspicious）收敛成派生质量对象。

status(3)×abstain(2) 与 sum(7) 各自覆盖，`is_confident` 与旧布尔表达式逐组合等价；
另锁住 `to_cache`/`from_cache` 的现状形状（纯重构，缓存字节不变）。
"""

from __future__ import annotations

import json

import pytest

from aiaomr.score.rhythm_second_opinion import from_cache, to_cache
from aiaomr.score.staff.rhythm_types import (
    ABSTAIN_PREFIX,
    BLOCK_ABSTAIN,
    NO_RHYTHM,
    ONSET_BEAT_MISMATCH,
    RHYTHM_PREFIX,
    RHYTHM_UNKNOWN,
    SUM_COMPLETE,
    SUM_MISMATCH,
    SUM_MULTI_REST,
    SUM_NO_SYMBOLS,
    SUM_NO_TIME_SIGNATURE,
    SUM_OVERFILLED,
    SUM_SYMBOLS_UNKNOWN,
    SUM_UNDERFILLED,
    MeasureQuality,
    MeasureRhythm,
    RhythmBeat,
    quality_of,
)

#: 拍和状态 → 旧字段 `(sumMatches, sumReason)` 的规范组合（缓存里的实际取值）。
SUM_PAIRS = {
    "complete": (True, SUM_COMPLETE),
    "underfilled": (False, SUM_UNDERFILLED),
    "overfilled": (False, SUM_OVERFILLED),
    "multi_rest": (False, SUM_MULTI_REST),
    "no_symbols": (False, SUM_NO_SYMBOLS),
    "no_time_signature": (None, SUM_NO_TIME_SIGNATURE),
    "symbols_unknown": (None, SUM_SYMBOLS_UNKNOWN),
}
STATUSES = ("ok", "partial", "unknown")
ABSTAINS = (None, "rest_unknown")
DEG = 36.0
TUNING = [28, 33, 38, 43]


def _measure(status: str = "ok", abstain: str | None = None,
             sum_state: str = "complete") -> MeasureRhythm:
    matches, reason = SUM_PAIRS[sum_state]
    return MeasureRhythm(measure=1, beats=(), status=status, abstain=abstain,
                         sumMatches=matches, sumReason=reason)


def old_confident(measure: MeasureRhythm) -> bool:
    """T3 之前的手写判定（第二意见采纳条件），只作等价参照。"""
    return (measure.status == "ok" and measure.sumMatches is True
            and measure.abstain is None)


@pytest.mark.parametrize("sum_state", tuple(SUM_PAIRS))
def test_quality_maps_sum_state(sum_state: str) -> None:
    quality = quality_of(_measure(sum_state=sum_state))
    assert quality == MeasureQuality(
        symbols="ok", sum=sum_state, abstain=None, reasons=())
    assert quality.sum_complete is (sum_state == "complete")
    assert quality.sum_mismatched is (SUM_PAIRS[sum_state][0] is False)


@pytest.mark.parametrize("abstain", ABSTAINS)
@pytest.mark.parametrize("status", STATUSES)
def test_quality_passthrough_fields(status: str, abstain: str | None) -> None:
    """status/abstain/reasons 原样透传；`is_confident` 与旧手写判定逐组合等价（sum=complete）。

    sum 维度的 7 种取值已由 `test_quality_maps_sum_state` 逐项覆盖，这里不再做 3×2×7 穷举。
    """
    measure = _measure(status=status, abstain=abstain)
    quality = quality_of(measure)
    assert quality.symbols == status
    assert quality.abstain == abstain
    assert quality.reasons == ()
    assert quality.symbols_ok is (status == "ok")
    assert quality.is_confident == old_confident(measure)


def test_unrecognised_sum_reason_is_not_trusted() -> None:
    measure = MeasureRhythm(measure=1, beats=(), status="ok", abstain=None,
                            sumMatches=False, sumReason="future_reason")
    quality = quality_of(measure)
    assert quality.sum is None
    assert not quality.sum_complete
    assert not quality.is_confident


def test_blocking_reasons_override_confidence() -> None:
    annotated = MeasureQuality(symbols="ok", sum="complete", abstain=None,
                               reasons=(BLOCK_ABSTAIN, ONSET_BEAT_MISMATCH))
    assert annotated.is_confident
    blocked = MeasureQuality(symbols="ok", sum="complete", abstain=None,
                             reasons=(NO_RHYTHM,))
    assert not blocked.is_confident


def test_suspicion_reason_constants_keep_literals() -> None:
    assert NO_RHYTHM == "no_rhythm"
    assert RHYTHM_PREFIX == "rhythm_"
    assert ABSTAIN_PREFIX == "abstain_"
    assert SUM_MISMATCH == "sum_mismatch"
    assert BLOCK_ABSTAIN == "block_abstain"
    assert ONSET_BEAT_MISMATCH == "onset_beat_mismatch"
    assert RHYTHM_UNKNOWN == "rhythm_unknown"


def _cache_sample() -> dict[int, MeasureRhythm]:
    def beat(x: float, duration: str | None, dots: int = 0, rest: bool = False,
             tie: bool = False) -> RhythmBeat:
        return RhythmBeat(x=x, duration=duration, dots=dots, rest=rest,
                          evidence=("geo",), tie=tie)

    return {
        1: MeasureRhythm(1, (beat(10.0, "quarter"), beat(20.0, "eighth", 1, False, True)),
                         "ok", None, True, SUM_COMPLETE),
        2: MeasureRhythm(2, (beat(10.0, None), beat(20.0, "quarter", 0, True)),
                         "partial", "flag_unknown", False, SUM_UNDERFILLED),
        3: MeasureRhythm(3, (), "unknown", "multi_rest", False, SUM_MULTI_REST),
        4: MeasureRhythm(4, (), "unknown", "no_symbols", False, SUM_NO_SYMBOLS),
        5: MeasureRhythm(5, (beat(10.0, "quarter"),), "ok", None, None, SUM_NO_TIME_SIGNATURE),
        6: MeasureRhythm(6, (beat(10.0, "eighth"),), "partial", "head_fill_unknown",
                         None, SUM_SYMBOLS_UNKNOWN),
    }


EXPECTED_CACHE = {
    "version": 6,
    "bandDeg": 8.0,
    "measures": {
        "1": {"status": "ok", "abstain": None, "sumMatches": True,
              "sumReason": "complete",
              "beats": [[10.0, "quarter", 0, False, False, ["geo"]],
                        [20.0, "eighth", 1, False, True, ["geo"]]]},
        "2": {"status": "partial", "abstain": "flag_unknown", "sumMatches": False,
              "sumReason": "underfilled",
              "beats": [[10.0, None, 0, False, False, ["geo"]],
                        [20.0, "quarter", 0, True, False, ["geo"]]]},
        "3": {"status": "unknown", "abstain": "multi_rest", "sumMatches": False,
              "sumReason": "multi_rest", "beats": []},
        "4": {"status": "unknown", "abstain": "no_symbols", "sumMatches": False,
              "sumReason": "no_symbols", "beats": []},
        "5": {"status": "ok", "abstain": None, "sumMatches": None,
              "sumReason": "no_time_signature",
              "beats": [[10.0, "quarter", 0, False, False, ["geo"]]]},
        "6": {"status": "partial", "abstain": "head_fill_unknown", "sumMatches": None,
              "sumReason": "symbols_unknown",
              "beats": [[10.0, "eighth", 0, False, False, ["geo"]]]},
    },
}


def test_cache_roundtrip_and_shape_unchanged() -> None:
    sample = _cache_sample()
    raw = to_cache(sample)
    assert raw == EXPECTED_CACHE
    assert list(raw) == ["version", "bandDeg", "measures"]
    assert list(raw["measures"]["1"]) == [
        "status", "abstain", "sumMatches", "sumReason", "beats"]
    assert json.dumps(raw, ensure_ascii=False) == json.dumps(
        EXPECTED_CACHE, ensure_ascii=False)
    assert from_cache(raw) == sample
