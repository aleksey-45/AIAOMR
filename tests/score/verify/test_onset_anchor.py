"""`score/verify/onset_anchor.py`：TAB onset x 对账证据（R-20）。

TAB 数字是权威 onset x：这里只产出证据（缺口清单 / unanchored 符头），**不改符头、
不补音符**。合成数据用手算的页面坐标，覆盖聚类、Δx 校准、命中边界与空输入。
"""

from __future__ import annotations

import numpy as np
import pytest

from aiaomr.kernel.contracts import MeasureBox, System
from aiaomr.score.verify import onset_anchor
from aiaomr.score.verify.onset_anchor import (
    TabOnset,
    onsets_of_blocks,
    reconcile,
    recover_missing_heads,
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


# ---- R-20 逐字形补充 anchor（task-8：密集段块并/丢导致主 anchor 缺失）----------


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
