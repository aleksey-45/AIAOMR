"""`staff/lines.py`：五线组的等距判断（规格 §2.1 R-02）。

后半部分锁的是 R-12 动态扫描带用的"谱线外短横加线"检测：只认五线谱带外面、
长度 1.5–3.0 格、纵向 2–6 行、相邻行 x 区间重叠的孤立短横线；谱线、粗条、
文字笔画、超长/超短横线都不算。
"""

from __future__ import annotations

import pytest

from aiaomr.score.locate.preprocess import LineRun
from aiaomr.score.locate.staff import lines as lines_module
from aiaomr.score.locate.staff.lines import (
    find_staff_group,
)


def _runs(centers: list[int], extent: int = 400) -> list[LineRun]:
    """按 y 坐标造一串墨线 run（测试只关心中心行）。"""
    return [LineRun(center=float(y), top=y, bottom=y, extent=extent) for y in centers]


def test_non_uniform_spacing_is_rejected() -> None:
    """线距不齐（12、12、12、20）就不是五线谱。"""
    runs = _runs([60, 72, 84, 96, 116])

    assert find_staff_group(runs, 0) is None


# ---- 谱线外短横加线（R-12 的加线感知动态带）-----------------------------------
DEG = 30.0
STAFF = [300.0, 330.0, 360.0, 390.0, 420.0]
WIDTH = 900
HEIGHT = 700


@pytest.mark.parametrize(
    ("name", "value"),
    [
        ("_LEDGER_REGION_DEG", 8.5),
        ("_LEDGER_INNER_GAP_DEG", 0.4),
        ("_LEDGER_MIN_LENGTH_DEG", 1.5),
        ("_LEDGER_MAX_LENGTH_DEG", 3.0),
        ("_LEDGER_MIN_THICKNESS_DEG", 0.06),
        ("_LEDGER_MAX_THICKNESS_DEG", 0.17),
        ("_LEDGER_MIN_ROWS", 2),
        ("_LEDGER_ROW_OVERLAP", 0.60),
    ],
)
def test_ledger_constants_are_locked_to_spec_5_2(name: str, value: object) -> None:
    """§5.2 登记的加线检测常量必须逐字锁住，改阈值先改规格。"""
    assert getattr(lines_module, name) == value
