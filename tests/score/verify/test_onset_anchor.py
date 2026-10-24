"""`score/verify/onset_anchor.py`：TAB onset x 对账证据（R-20）。

TAB 数字是权威 onset x：这里只产出证据（缺口清单 / unanchored 符头），**不改符头、
不补音符**。合成数据用手算的页面坐标，覆盖聚类、Δx 校准、命中边界与空输入。
"""

from __future__ import annotations

import pytest

from aiaomr.score.verify import onset_anchor
from aiaomr.score.verify.onset_anchor import (
    Reconciliation,
    TabOnset,
    calibrate_offset,
    calibration_samples,
    onsets_of_blocks,
    reconcile,
)

DEG = 20.0


def _block(x: float, string: int, tied: bool = False) -> dict:
    return {
        "string": string,
        "tied": tied,
        "glyphs": 1,
        "x": float(x),
        "xLeft": float(x) - 5.0,
        "xRight": float(x) + 5.0,
    }


def _onset(x: float, strings: tuple[int, ...] = (2,), measure: int = 1) -> TabOnset:
    return TabOnset(measure=measure, x=float(x), strings=strings,
                    tied=tuple(False for _ in strings))


def test_onsets_cluster_same_x_chord() -> None:
    """同一时刻两根弦的 x 差 2 px ≤ 0.35 格 → 合成 1 个 onset（strings 升序去重）。"""
    blocks = {1: [_block(100.0, 2), _block(102.0, 3)]}

    onsets = onsets_of_blocks(blocks, DEG)

    assert len(onsets) == 1
    onset = onsets[0]
    assert onset.measure == 1
    assert onset.x == pytest.approx(101.0)
    assert onset.strings == (2, 3)
    assert onset.tied == (False, False)


def test_onsets_split_when_far_apart() -> None:
    """两个单音相距 0.6 格（12 px @ deg=20）→ 两个 onset；输出按 (小节, x) 升序。"""
    blocks = {2: [_block(112.0, 2)], 1: [_block(100.0, 3)]}

    onsets = onsets_of_blocks(blocks, DEG)

    assert [(onset.measure, onset.x) for onset in onsets] == [(1, 100.0), (2, 112.0)]
    assert [onset.strings for onset in onsets] == [(3,), (2,)]


def test_onsets_tied_flags_follow_string_order() -> None:
    """tied 与 strings 同序；同一弦在簇里多次出现时取 OR。"""
    blocks = {1: [_block(100.0, 2), _block(100.5, 2, tied=True), _block(101.0, 3)]}

    onset = onsets_of_blocks(blocks, DEG)[0]

    assert onset.strings == (2, 3)
    assert onset.tied == (True, False)


def test_calibrate_offset_uses_single_string_pairs() -> None:
    """已知 +4 px 系统偏置 + 3 个单弦 1:1 配对 → 返回样本中位数。"""
    onsets = [_onset(100.0, measure=index) for index in (1, 2, 3)]
    heads = [104.0, 204.0, 304.0]

    assert calibrate_offset(onsets, heads, DEG) == pytest.approx(4.0)
    assert calibration_samples(onsets, heads, DEG) == pytest.approx((4.0, 4.0, 4.0))


def test_calibrate_offset_needs_three_samples() -> None:
    """样本 < 3 → 0.0（不猜）；空输入也不崩。"""
    assert calibrate_offset([_onset(100.0)], [104.0], DEG) == 0.0
    assert calibrate_offset([], [], DEG) == 0.0


def test_calibrate_offset_median_survives_outlier() -> None:
    """一个离群样本不改变中位数（中位数天然稳健，不额外剔除）。"""
    onsets = [_onset(100.0), _onset(200.0), _onset(300.0), _onset(400.0)]
    heads = [104.0, 204.0, 304.0, 429.0]  # 第 4 个偏 +29 px

    assert calibrate_offset(onsets, heads, DEG) == pytest.approx(4.0)


def test_calibration_samples_skip_chords_and_ambiguous_pairs() -> None:
    """双弦 onset 不参与校准；±1.5 格内不是恰好 1 个符头也不参与。"""
    onsets = [
        _onset(100.0),
        _onset(200.0, strings=(1, 2)),
        _onset(300.0),
        _onset(500.0),
    ]
    heads = [104.0, 203.0, 306.0, 500.0, 510.0]  # 500 的窗口里有 2 个符头 → 不配对

    assert calibration_samples(onsets, heads, DEG) == pytest.approx((4.0, 6.0))


def test_reconcile_reports_missing_heads_for_chord() -> None:
    """期望 3（三根不同弦）只找到 2 个符头 → MissingOnset(expected=3, found=2)。"""
    onsets = [_onset(100.0), _onset(200.0, strings=(1, 2, 3))]
    heads = [100.0, 200.0, 202.0]

    result = reconcile(onsets, heads, DEG)

    assert result.offset == pytest.approx(0.0)  # 校准样本只有 1 个 < 3
    assert result.matched == 1
    assert len(result.missing) == 1
    missing = result.missing[0]
    assert missing.onset.x == 200.0
    assert missing.expected == 3
    assert missing.found == 2
    assert missing.heads == (200.0, 202.0)
    assert result.unanchored == ()


def test_reconcile_match_radius_boundary() -> None:
    """正好 0.9 格算命中，0.91 格不算。"""
    onset = _onset(100.0)
    limit = 0.9 * DEG  # 18 px @ deg=20

    assert reconcile([onset], [100.0 + limit], DEG).missing == ()
    assert len(reconcile([onset], [100.0 + limit + 0.2], DEG).missing) == 1


def test_reconcile_unanchored_heads_and_empty_inputs() -> None:
    """没有 onset 命中的符头进 unanchored；空输入不崩。"""
    result = reconcile([_onset(100.0)], [100.0, 155.0], DEG)
    assert result.unanchored == (155.0,)
    assert result.missing == ()

    assert reconcile([], [], DEG) == Reconciliation(
        offset=0.0, matched=0, missing=(), unanchored=())
    assert reconcile([], [10.0, 20.0], DEG).unanchored == (10.0, 20.0)


def test_onsets_of_empty_blocks_is_empty() -> None:
    assert onsets_of_blocks({}, DEG) == []
    assert onsets_of_blocks({1: []}, DEG) == []


@pytest.mark.parametrize(
    ("name", "value"),
    [
        ("_ONSET_CLUSTER_DX_DEG", 0.35),
        ("_ONSET_CALIB_DX_DEG", 1.5),
        ("_ONSET_CALIB_MIN_SAMPLES", 3),
        ("_ONSET_MATCH_DX_DEG", 0.9),
    ],
)
def test_onset_constants_are_locked(name: str, value: object) -> None:
    """§5.2 登记的固定常量必须逐字锁住，改阈值先改规格。"""
    assert getattr(onset_anchor, name) == value
