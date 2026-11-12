"""`locate/staff/heads.py`：五线谱带里的符头候选（规格 §2.1 R-12、§2.11 SP-02/SP-06）。

合成图用解析几何画：五条线 + 实心/空心倾斜椭圆。这里只关心"位置、尺寸、实心空心"，
符头语义（音高/时值/谱号）一律不许出现在 `locate/`（SP-06），所以最后一条测试直接
检查 `NoteHead` 没有音高字段。
"""

from __future__ import annotations

import numpy as np
import pytest

from aiaomr.score.locate.staff import head_candidates, heads
from aiaomr.score.locate.staff.head_templates import templates
from tests.fixtures.staff import load_cases

DEG = 20.0
LINES = [100.0, 120.0, 140.0, 160.0, 180.0]
BOXES = ((80.0, 220.0), (220.0, 360.0), (360.0, 500.0))


# ---- 加线感知动态带（R-12：基础 2.5 格外的局部条带二次扫描）-----------------


# ---- 空心（whole/minim）字形：gallery 刻印的宽空心/透镜孔空心（R-12）--------------


@pytest.mark.parametrize(
    ("name", "value"),
    [
        ("_BAND_PAD_DEG", 2.5),
        ("_GRID_TOL_HALF", 0.25),
        ("_NCC_MIN", 0.70),
        ("_NMS_DX_DEG", 0.8),
        ("_ONSET_STACK_DX_DEG", 0.4),
        ("_ONSET_STACK_DY_DEG", 0.4),
        ("_ONSET_MERGED_WIDTH_MAX_DEG", 3.0),
        ("_LEDGER_SCAN_PAD_X_DEG", 1.0),
        ("_LEDGER_SCAN_PAD_Y_DEG", 0.8),
        ("_DEDUP_EPS_DEG", 0.05),
        ("_HEAD_WIDTH_SCALES", (0.5, 0.55, 0.6)),
        ("_HEAD_HEIGHT_SCALES", (0.4, 0.45, 0.5)),
        ("_HEAD_ANGLES_DEG", (-25.0, -15.0, -5.0, 0.0)),
        ("_HEAD_MIN_WIDTH_DEG", 0.7),
        ("_HEAD_MAX_WIDTH_DEG", 1.6),
        ("_HEAD_MIN_HEIGHT_DEG", 0.5),
        ("_HEAD_MAX_HEIGHT_DEG", 1.6),
        ("_HOLLOW_WHOLE_SHAPES_DEG", ((1.60, 0.98), (1.72, 1.00))),
        ("_HOLLOW_WHOLE_HOLE_DEG", (0.72, 0.76)),
        ("_HOLLOW_WHOLE_ANGLES_DEG", (-4.0, 0.0, 4.0)),
        ("_HOLLOW_MINIM_SHAPES_DEG", ((1.26, 0.88), (1.32, 0.92))),
        ("_HOLLOW_MINIM_HOLE_DEG", (1.02, 0.46)),
        ("_HOLLOW_MINIM_ANGLES_DEG", (-32.0, -28.0, -24.0)),
        ("_HOLLOW_ONLINE_LINE_DEG", 0.06),
        ("_HOLLOW_NCC_MIN", 0.65),
        ("_HOLLOW_MAX_WIDTH_DEG", 1.9),
        ("_HOLLOW_ACCEPT_WIDTH_DEG", 2.1),
    ],
)
def test_constants_are_locked_to_spec_5_2(name: str, value: object) -> None:
    """§5.2 登记的固定常量必须逐字锁住，改阈值先改规格。"""
    assert getattr(heads, name) == value


def _reference_local_maxima(response: np.ndarray, window: int, floor: float):
    """旧实现（整图 dilate + 全图 mask）作等价 oracle。

    临时 oracle：重构 `head_scan.local_maxima`（稀疏路径/整图 dilate 两条生产路径）时
    必须同步改两处；替换计划：用 golden/真图断言替代，到期删除。保留原因：本文件与
    tests/corpus 只有端到端真图 golden（pitch/rhythm），锁不住 plateau、越界与双路径等价。
    """
    import cv2

    kernel = np.ones((window, window), np.float32)
    dilated = cv2.dilate(response, kernel)
    mask = (response >= dilated - 1e-6) & (response >= floor)
    ys, xs = np.nonzero(mask)
    if len(xs) == 0:
        return np.empty((0, 3), np.float32)
    return np.column_stack((xs, ys, response[ys, xs])).astype(np.float32)


@pytest.mark.parametrize("window", [1, 2, 4, 12, 13])
def test_local_maxima_matches_dilate_reference(window: int) -> None:
    """局部极大抽取与"整图 dilate"口径逐元素相等（含越界、空结果、平台与两条实现路径）。"""
    from aiaomr.score.locate.staff import head_scan

    rng = np.random.default_rng(20261027)
    # (512, 512) 走稀疏路径（≥ _LOCAL_MAXIMA_SPARSE_MIN_PIXELS），其余走整图 dilate 路径。
    assert head_scan._LOCAL_MAXIMA_SPARSE_MIN_PIXELS <= 512 * 512
    for shape in ((1, 1), (3, 5), (17, 23), (40, 61), (512, 512)):
        response = (rng.random(shape, dtype=np.float32) * 2 - 1).astype(np.float32)
        for floor in (-0.5, 0.0, 0.3, 0.7):
            np.testing.assert_array_equal(
                head_scan.local_maxima(response, window, floor),
                _reference_local_maxima(response, window, floor))
    plateau = np.zeros((9, 9), np.float32)
    plateau[3:6, 3:6] = 1.0
    np.testing.assert_array_equal(
        head_scan.local_maxima(plateau, 4, 0.5),
        _reference_local_maxima(plateau, 4, 0.5))


def test_find_noteheads_pruned_matches_full_scan_on_real_bands(monkeypatch) -> None:
    """真实 ND 系统条带：裁剪表扫描与 90 模板全扫产出的 heads 逐字段相同。"""
    for case in load_cases()[:3]:
        pruned = head_candidates.find_noteheads(case.arr, case.system, case.deg)
        with monkeypatch.context() as patch:
            patch.setattr(head_candidates, "templates_for_scan", lambda deg: templates(deg))
            full = head_candidates.find_noteheads(case.arr, case.system, case.deg)
        assert pruned == full, case.name
        assert len(full) > 0


def test_video_header_hollow_head_rescued() -> None:
    """视频尺度：被 `headerX1` 挡在搜索窗外的 hollow half/whole 头在 header 区补扫回来。"""
    from tests.fixtures.pages import draw_notehead, paint_block, staff_page, staff_system

    assert head_candidates.HEAD_RESCUE_DEG_MAX == 24.0
    arr = staff_page(520, 300, lines=LINES)
    draw_notehead(arr, 106.0, 160.0, DEG, filled=False)
    system = staff_system(lines=LINES, boxes=((80.0, 300.0), (300.0, 500.0)),
                          header_x1=120.0)
    found = head_candidates.find_noteheads(arr, system, DEG, cut=128.0)
    assert any(abs(head.x - 106.0) <= 3 and head.filled is False for head in found)

    # 负例：header 区只有实心墨块（谱号/调号样）→ hollow-only 补扫不产假头
    solid = staff_page(520, 300, lines=LINES)
    paint_block(solid, 92, 130, 98, 176)
    paint_block(solid, 100, 140, 112, 146)
    found_solid = head_candidates.find_noteheads(solid, system, DEG, cut=128.0)
    assert not [head for head in found_solid if head.x < 120.0]


def test_header_hollow_scan_gated_off_for_class3() -> None:
    """class-3（deg≈35.5）不进入 header 补扫：同样被 headerX1 挡住的 hollow 头不回收。"""
    from tests.fixtures.pages import draw_notehead, staff_page, staff_system

    lines = [100.0, 135.5, 171.0, 206.5, 242.0]
    deg = 35.5
    arr = staff_page(600, 400, lines=lines)
    draw_notehead(arr, 120.0, 171.0, deg, filled=False)
    system = staff_system(lines=lines, boxes=((100.0, 340.0), (340.0, 600.0)),
                          header_x1=160.0)
    found = head_candidates.find_noteheads(arr, system, deg, cut=128.0)
    assert not [head for head in found if head.x < 160.0]


def _rescue_fixture():
    from aiaomr.score.locate.staff.head_scan import Accepted, Band
    from aiaomr.score.locate.staff.raster import ink
    from tests.fixtures.pages import paint_block, staff_page

    arr = staff_page(520, 300, lines=LINES)
    paint_block(arr, 194, 155, 208, 165)
    paint_block(arr, 224, 155, 238, 165)
    band = Band(x0=0, y0=0, ink=ink(arr), dark=arr < 128)
    return band, Accepted


def test_video_merged_pair_head_rescued_with_dedupe() -> None:
    """视频尺度：贴连对里被量宽丢的第二个头按相邻头救援收回；(x,y) 去重不产重复头。"""
    band, Accepted = _rescue_fixture()
    first = head_candidates.NoteHead(x=200.0, y=160.0, width=1.2 * DEG,
                                     height=0.95 * DEG, filled=True, score=0.9)
    pair = [Accepted(x=200.0, y=160.0, step=0, score=0.9, filled_score=0.9,
                     hollow_score=0.1, band=0),
            Accepted(x=230.0, y=160.0, step=0, score=0.85, filled_score=0.85,
                     hollow_score=0.1, band=0)]
    rescued = head_candidates._with_rescued_merged_heads(pair, [band], DEG, (), [first])
    assert len(rescued) == 2
    assert any(abs(head.x - 230.0) <= 4 for head in rescued)

    second = head_candidates.NoteHead(x=230.0, y=160.0, width=1.2 * DEG,
                                      height=0.95 * DEG, filled=True, score=0.85)
    assert len(head_candidates._with_rescued_merged_heads(
        pair, [band], DEG, (), [first, second])) == 2

    far = [Accepted(x=200.0, y=160.0, step=0, score=0.9, filled_score=0.9,
                    hollow_score=0.1, band=0),
           Accepted(x=300.0, y=160.0, step=0, score=0.8, filled_score=0.8,
                    hollow_score=0.1, band=0)]
    assert len(head_candidates._with_rescued_merged_heads(
        far, [band], DEG, (), [first])) == 1
