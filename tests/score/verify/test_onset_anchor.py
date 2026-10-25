"""`score/verify/onset_anchor.py`：TAB onset x 对账证据（R-20）。

TAB 数字是权威 onset x：这里只产出证据（缺口清单 / unanchored 符头），**不改符头、
不补音符**。合成数据用手算的页面坐标，覆盖聚类、Δx 校准、命中边界与空输入。
"""

from __future__ import annotations

import numpy as np
import pytest

from aiaomr.kernel.contracts import MeasureBox, System
from aiaomr.score.locate.staff.heads import NoteHead
from aiaomr.score.verify import onset_anchor
from aiaomr.score.verify.onset_anchor import (
    Reconciliation,
    TabOnset,
    calibrate_offset,
    calibration_samples,
    onsets_of_blocks,
    onsets_of_glyphs,
    reconcile,
    recover_missing_heads,
    supplementary_onsets,
)
from tests.fixtures.pages import draw_notehead

DEG = 20.0
LINES = [100.0, 120.0, 140.0, 160.0, 180.0]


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


# ---- R-20 缺口窄窗二次扫描（task-7）------------------------------------------


def _staff_page(width: int = 520, height: int = 300) -> np.ndarray:
    """白底 + 五条谱线（页面坐标系）；不画 TAB 带。"""
    arr = np.full((height, width), 255, dtype=np.uint8)
    for line in LINES:
        arr[int(round(line)), :] = 0
    return arr


def _staff_system() -> System:
    return System(
        id=1,
        page=0,
        y0=LINES[0],
        y1=LINES[-1],
        staffLines=list(LINES),
        tabY0=0.0,
        tabY1=0.0,
        tabLines=[],
        measures=[MeasureBox(index=1, printed=None, x0=80.0, x1=500.0, width=420.0)],
        headerX0=0.0,
        headerX1=80.0,
    )


def _existing_head(x: float, y: float) -> NoteHead:
    return NoteHead(x=x, y=y, width=1.2 * DEG, height=0.95 * DEG, filled=True, score=0.9)


def test_recover_missing_heads_finds_ledger_head() -> None:
    """缺口 onset 对应位置（基础带外的加线区）画一个实心符头 → 补回 1 个。"""
    arr = _staff_page()
    x = 260.0
    y = LINES[0] - 3.0 * DEG  # 顶线上方 3 格：基础带外，但在窄窗 y 范围内且在网格上
    draw_notehead(arr, x, y, DEG, filled=True)

    recovery = recover_missing_heads(arr, _staff_system(), DEG, [_onset(x)], [])

    assert len(recovery.recovered) == 1, [(h.x, h.y) for h in recovery.recovered]
    head = recovery.recovered[0]
    assert abs(head.x - x) <= 1.5 and abs(head.y - y) <= 1.5
    assert head.filled is True
    assert recovery.still_missing == ()
    assert len(recovery.heads) == 1


def test_recover_missing_heads_finds_stacked_pair() -> None:
    """同 x 上下叠置两个符头（期望 2 弦）→ 窄窗 (x,y) 去重补回 2 个。"""
    arr = _staff_page()
    x = 260.0
    ys = (LINES[0] - 3.0 * DEG, LINES[0] - 1.5 * DEG)  # 40 / 70 px：都在线/间网格上
    for y in ys:
        draw_notehead(arr, x, y, DEG, filled=True)

    recovery = recover_missing_heads(arr, _staff_system(), DEG, [_onset(x, (1, 2))], [])

    assert len(recovery.recovered) == 2, [(h.x, h.y) for h in recovery.recovered]
    assert sorted(round(h.y) for h in recovery.recovered) == sorted(round(y) for y in ys)
    assert recovery.still_missing == ()


def test_recover_missing_heads_keeps_still_missing_when_nothing_drawn() -> None:
    """缺口处什么都没画 → 不返回新头，still_missing 保留证据（不许按 anchor 造音符）。"""
    arr = _staff_page()
    onset = _onset(260.0)

    recovery = recover_missing_heads(arr, _staff_system(), DEG, [onset], [])

    assert recovery.recovered == []
    assert len(recovery.still_missing) == 1
    gap = recovery.still_missing[0]
    assert gap.onset == onset
    assert (gap.expected, gap.found) == (1, 0)


def test_recover_missing_heads_respects_rest_exclude() -> None:
    """rest-first 的 exclude 盒内的候选不许补回来（与基础带同一口径）。"""
    arr = _staff_page()
    x, y = 260.0, LINES[0] - 3.0 * DEG
    draw_notehead(arr, x, y, DEG, filled=True)
    exclude = [(x - 2.0 * DEG, y - 2.0 * DEG, x + 2.0 * DEG, y + 2.0 * DEG)]

    recovery = recover_missing_heads(
        arr, _staff_system(), DEG, [_onset(x)], [], exclude=exclude)

    assert recovery.recovered == []
    assert len(recovery.still_missing) == 1


def test_recover_missing_heads_merges_existing_heads() -> None:
    """补回的头与已检出符头按 x 升序合并；已检出符头原样保留。"""
    arr = _staff_page()
    x, y = 260.0, LINES[0] - 3.0 * DEG
    draw_notehead(arr, x, y, DEG, filled=True)
    existing = _existing_head(120.0, 180.0)

    recovery = recover_missing_heads(arr, _staff_system(), DEG, [_onset(x)], [existing])

    assert len(recovery.recovered) == 1
    assert len(recovery.heads) == 2
    assert recovery.heads[0] is existing
    assert [head.x for head in recovery.heads] == sorted(head.x for head in recovery.heads)
    assert recovery.still_missing == ()


# ---- R-20 逐字形补充 anchor（task-8：密集段块并/丢导致主 anchor 缺失）----------


def _glyph(x: float, string: int) -> dict:
    return {"x": float(x), "string": string}


def test_onsets_of_glyphs_cluster_and_sort() -> None:
    """逐字形 anchor 与块 anchor 同口径聚类：同 x 双弦 → 1 个 2 弦 onset。"""
    glyphs = {2: [_glyph(240.0, 2)], 1: [_glyph(100.0, 2), _glyph(102.0, 3)]}

    onsets = onsets_of_glyphs(glyphs, DEG)

    assert [(onset.measure, onset.x, onset.strings) for onset in onsets] == [
        (1, 101.0, (2, 3)), (2, 240.0, (2,))]


def test_supplementary_onsets_only_for_lossy_measures() -> None:
    """触发判据：该小节逐字形数 > 块内 glyph 总数（块并/丢）才给补充 anchor。"""
    blocks_by_measure = {
        1: [{"x": 100.0, "string": 2, "glyphs": 1}],   # 1 个块只覆盖 1 个字形
        2: [{"x": 200.0, "string": 2, "glyphs": 2}],   # 2 字形块（两位品数）→ 覆盖 2 个
    }
    glyphs_by_measure = {
        1: [_glyph(100.0, 2), _glyph(140.0, 2), _glyph(180.0, 2)],
        2: [_glyph(195.0, 2), _glyph(215.0, 2)],
    }

    supplementary = supplementary_onsets(blocks_by_measure, glyphs_by_measure, DEG)

    assert [onset.measure for onset in supplementary] == [1, 1, 1]
    assert [round(onset.x) for onset in supplementary] == [100, 140, 180]


def test_recover_missing_heads_uses_supplementary_hints_for_merged_chain() -> None:
    """补充 anchor（逐字形 x）只当搜索提示：三个贴连符头没有主 anchor 也能补回；
    主 anchor 证据（still_missing）不受补充 anchor 影响。"""
    arr = _staff_page()
    xs = (240.0, 262.0, 284.0)
    for x in xs:
        draw_notehead(arr, x, 180.0, DEG, filled=True)
    hints = [_onset(x) for x in xs]
    base = _onset(120.0)  # 远处的主 anchor：那里什么都没有 → still_missing 必须保留

    without = recover_missing_heads(arr, _staff_system(), DEG, [base], [])
    assert without.recovered == []
    assert len(without.still_missing) == 1

    with_hints = recover_missing_heads(
        arr, _staff_system(), DEG, [base], [], supplementary=hints)

    assert [round(head.x) for head in with_hints.recovered] == [240, 262, 284]
    # 补充 anchor 只提示位置，不进主 anchor 证据。
    assert len(with_hints.still_missing) == 1
    assert with_hints.still_missing[0].onset == base


@pytest.mark.parametrize(
    ("name", "value"),
    [
        ("_ONSET_CLUSTER_DX_DEG", 0.35),
        ("_ONSET_CALIB_DX_DEG", 1.5),
        ("_ONSET_CALIB_MIN_SAMPLES", 3),
        ("_ONSET_MATCH_DX_DEG", 0.9),
        ("_ONSET_SCAN_PAD_X_DEG", 0.6),
        ("_ONSET_SCAN_PAD_Y_DEG", 8.5),
        ("_DEDUP_EPS_DEG", 0.05),
    ],
)
def test_onset_constants_are_locked(name: str, value: object) -> None:
    """§5.2 登记的固定常量必须逐字锁住，改阈值先改规格。"""
    assert getattr(onset_anchor, name) == value
