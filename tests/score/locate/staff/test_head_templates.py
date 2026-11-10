"""符头模板裁剪表（T29）：54/90 的确定性扫描集，模板像素与参数必须与全表对应项一致。"""

from __future__ import annotations

import numpy as np
import pytest

from aiaomr.score.locate.staff import head_candidates
from aiaomr.score.locate.staff.head_templates import (
    HOLLOW_NCC_MIN,
    NCC_MIN,
    SCAN_TEMPLATE_INDICES,
    templates,
    templates_for_scan,
)
from tests.fixtures.staff import load_cases
from tests.score.locate.staff.test_heads import DEG


@pytest.mark.parametrize("deg", [17.0, 35.5])
def test_templates_for_scan_is_54_byte_identical_templates(deg: float) -> None:
    """裁剪表的每个模板/参数/floor 与 `templates(deg)` 对应项逐字节一致。"""
    full = templates(deg)
    pruned = templates_for_scan(deg)

    assert len(pruned) == 54
    assert len(set(SCAN_TEMPLATE_INDICES)) == 54
    assert list(SCAN_TEMPLATE_INDICES) == sorted(SCAN_TEMPLATE_INDICES)
    for index, (filled, template, floor) in zip(SCAN_TEMPLATE_INDICES, pruned):
        want_filled, want_template, want_floor = full[index]
        assert filled == want_filled
        assert floor == want_floor
        assert np.array_equal(template, want_template)


def test_scan_table_keeps_all_solid_and_all_hollow_templates() -> None:
    """全部实心（0–35）+ 全部空心（whole 72–77、minim 含 online 78–89）= 54。"""
    indices = set(SCAN_TEMPLATE_INDICES)

    assert set(range(0, 36)) <= indices
    assert set(range(72, 90)) <= indices
    floors = [floor for _filled, _tpl, floor in templates_for_scan(DEG)]
    assert floors.count(NCC_MIN) + floors.count(HOLLOW_NCC_MIN) == 54


def test_find_noteheads_pruned_matches_full_scan_on_real_bands(monkeypatch) -> None:
    """真实 ND 系统条带：裁剪表扫描与 90 模板全扫产出的 heads 逐字段相同。"""
    for case in load_cases()[:3]:
        pruned = head_candidates.find_noteheads(case.arr, case.system, case.deg)
        with monkeypatch.context() as patch:
            patch.setattr(head_candidates, "templates_for_scan",
                          lambda deg: templates(deg))
            full = head_candidates.find_noteheads(case.arr, case.system, case.deg)
        assert pruned == full, case.name
        assert len(full) > 0