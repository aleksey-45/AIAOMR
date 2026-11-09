"""`locate/staff/heads.py`：五线谱带里的符头候选（规格 §2.1 R-12、§2.11 SP-02/SP-06）。

合成图用解析几何画：五条线 + 实心/空心倾斜椭圆。这里只关心"位置、尺寸、实心空心"，
符头语义（音高/时值/谱号）一律不许出现在 `locate/`（SP-06），所以最后一条测试直接
检查 `NoteHead` 没有音高字段。
"""

from __future__ import annotations

import numpy as np
import pytest

from aiaomr.kernel.contracts import MeasureBox, System
from aiaomr.score.locate.staff import heads
from aiaomr.score.locate.staff.heads import NoteHead, find_noteheads
from tests.fixtures.pages import draw_notehead

DEG = 20.0
LINES = [100.0, 120.0, 140.0, 160.0, 180.0]
BOXES = ((80.0, 220.0), (220.0, 360.0), (360.0, 500.0))


def test_find_noteheads_uses_precomputed_base_candidates(monkeypatch) -> None:
    """G3b：给了 base_candidates 就跳过基础带 NCC；heads 与默认路径逐字段一致。"""
    from aiaomr.score.locate.staff import head_candidates

    arr = _page()
    draw_notehead(arr, 200.0, 160.0, DEG, filled=True)
    system = _system()
    real = head_candidates.scan_band
    calls: list[list] = []

    def wrapper(region, tpls, window, band):
        candidates = real(region, tpls, window, band)
        calls.append(candidates)
        return candidates

    monkeypatch.setattr(head_candidates, "scan_band", wrapper)
    default = find_noteheads(arr, system, DEG)
    assert len(calls) == 1  # 默认路径扫且只扫基础带（合成页没有加线条带）
    captured = calls[0]

    calls.clear()
    hooked = find_noteheads(arr, system, DEG, base_candidates=captured)

    assert hooked == default
    assert len(calls) == 0  # 基础带 NCC 不再执行，其余闸门原样


def _page(width: int = 520, height: int = 300) -> np.ndarray:
    """白底 + 五条谱线（真图里谱线是 1–2 px 粗）。"""
    arr = np.full((height, width), 255, dtype=np.uint8)
    for line in LINES:
        row = int(round(line))
        arr[row : row + 1, :] = 0
    return arr


def _system(header_x1: float = 80.0) -> System:
    boxes = [
        MeasureBox(index=index + 1, printed=None, x0=x0, x1=x1, width=x1 - x0)
        for index, (x0, x1) in enumerate(BOXES)
    ]
    return System(
        id=1,
        page=0,
        y0=LINES[0],
        y1=LINES[-1],
        staffLines=list(LINES),
        tabY0=0.0,
        tabY1=0.0,
        tabLines=[],
        measures=boxes,
        headerX0=0.0,
        headerX1=header_x1,
    )


def _near(head_list: list[NoteHead], x: float, y: float, tol: float = 1.5) -> NoteHead | None:
    for head in head_list:
        if abs(head.x - x) <= tol and abs(head.y - y) <= tol:
            return head
    return None


def test_finds_filled_and_hollow_heads_on_lines_and_spaces() -> None:
    """线上的实心头、线上的空心头、间里的实心/空心、谱线上方的头，都要找到。"""
    arr = _page()
    drawn = [
        (120.0, 180.0, True),  # 最下线（G2）
        (165.0, 160.0, False),  # 第 4 线
        (200.0, 170.0, True),  # 间
        (255.0, 130.0, False),  # 间
        (300.0, 110.0, True),  # 谱线间（顶线上方一格）
    ]
    for x, y, filled in drawn:
        draw_notehead(arr, x, y, DEG, filled=filled)

    found = find_noteheads(arr, _system(), DEG)

    assert len(found) == len(drawn), [(head.x, head.y, head.filled) for head in found]
    assert [head.x for head in found] == sorted(head.x for head in found)
    for x, y, filled in drawn:
        head = _near(found, x, y)
        assert head is not None, f"({x}, {y}) 的符头没找到"
        assert head.filled is filled
        assert 0.7 * DEG <= head.width <= 1.6 * DEG, head.width
        assert 0.5 * DEG <= head.height <= 1.6 * DEG, head.height


def test_chord_heads_with_same_x_are_both_found() -> None:
    """和弦音同 x 不同 y：x 方向 NMS 不许把纵向错开 >0.4 格的第二个头吃掉（gallery bar59 的漏和弦音）。"""
    arr = _page()
    draw_notehead(arr, 200.0, 160.0, DEG, filled=True)
    draw_notehead(arr, 200.0, 140.0, DEG, filled=True)  # 同 x、错开 1 格
    found = [head for head in find_noteheads(arr, _system(), DEG) if 150 < head.x < 250]
    assert len(found) == 2, [(head.x, head.y) for head in found]
    assert sorted(round(head.y) for head in found) == [140, 160]


def test_header_area_and_outside_measure_range_are_not_content() -> None:
    """谱号/调号/拍号区（headerX1 左边）与最后一个 MeasureBox 右边都不许当内容（R-12）。"""
    arr = _page()
    draw_notehead(arr, 40.0, 160.0, DEG)  # 谱号区里
    draw_notehead(arr, 510.0, 160.0, DEG)  # 最后一个 MeasureBox 右边
    draw_notehead(arr, 300.0, 160.0, DEG)  # 合法内容

    found = find_noteheads(arr, _system(), DEG)

    assert len(found) == 1
    assert abs(found[0].x - 300.0) <= 1.5


def test_search_band_is_staff_lines_plus_or_minus_2_5_deg() -> None:
    """搜索带是五条谱线上下各 2.5 格（§5.2 `_BAND_PAD_DEG`），带外的符头不报。"""
    arr = _page()
    draw_notehead(arr, 150.0, 70.0, DEG)  # 顶线上方 1.5 格：带内
    draw_notehead(arr, 250.0, 210.0, DEG)  # 下线下 1.5 格：带内
    draw_notehead(arr, 350.0, 230.0, DEG)  # 下线下 2.5 格：模板装不进带内

    found = find_noteheads(arr, _system(), DEG)

    assert _near(found, 150.0, 70.0) is not None
    assert _near(found, 250.0, 210.0) is not None
    assert _near(found, 350.0, 230.0) is None


def test_rest_bars_are_not_noteheads() -> None:
    """整小节休止横条（≈1.5×0.6 格）与多小节休止横条（≈4.3×0.65 格）必须被形状/尺寸校验滤掉。"""
    arr = _page()
    # 整小节休止：挂在线上的一条扁横条
    arr[154:166, 185:215] = 0  # 1.5 格宽、0.6 格高，中心 (200, 160)
    # 多小节休止：跨很多小节的长横条
    arr[134:147, 310:396] = 0  # 4.3 格宽、0.65 格高，中心 (353, 140)
    draw_notehead(arr, 120.0, 180.0, DEG)  # 一个真符头，用来确认扫描本身是好的

    found = find_noteheads(arr, _system(), DEG)

    assert [round(head.x) for head in found] == [120], [(head.x, head.y) for head in found]


def test_exclude_boxes_mask_notehead_candidates() -> None:
    """`exclude` 里的 bbox（图像坐标）命中候选中心时不报：高置信休止（bar/rect）先于符头（R-19）。"""
    arr = _page()
    draw_notehead(arr, 120.0, 180.0, DEG)
    draw_notehead(arr, 300.0, 160.0, DEG)
    full = find_noteheads(arr, _system(), DEG)
    assert [round(head.x) for head in full] == [120, 300]

    masked = find_noteheads(arr, _system(), DEG, exclude=[(100.0, 160.0, 140.0, 200.0)])
    assert [round(head.x) for head in masked] == [300]
    # 默认空 exclude 与不传完全等价。
    assert find_noteheads(arr, _system(), DEG, exclude=()) == full


def test_empty_measure_list_returns_no_candidates() -> None:
    """没有小节框就不知道该扫哪一段，返回空（不猜）。"""
    arr = _page()
    draw_notehead(arr, 200.0, 160.0, DEG)
    system = _system()
    system = system.model_copy(update={"measures": []})

    assert find_noteheads(arr, system, DEG) == []


def test_notehead_has_no_pitch_or_rhythm_semantics() -> None:
    """SP-06：`locate/` 只交几何候选，不许出现音高/时值/谱号语义。"""
    field_names = set(NoteHead.__dataclass_fields__)
    assert field_names == {"x", "y", "width", "height", "filled", "score"}
    assert not hasattr(NoteHead, "pitch")
    assert not hasattr(NoteHead, "step")
    assert not hasattr(NoteHead, "clef")


# ---- 加线感知动态带（R-12：基础 2.5 格外的局部条带二次扫描）-----------------


def _draw_ledger_line(
    arr: np.ndarray,
    x_centre: float,
    y: float,
    deg: float,
    length_deg: float = 2.3,
    thickness: int = 2,
) -> None:
    """在 `arr` 上画一根谱线外短横加线（默认 2.3 格长、2 行厚，与真图实测一致）。"""
    half = length_deg * deg / 2.0
    left = max(0, int(round(x_centre - half)))
    right = min(arr.shape[1], int(round(x_centre + half)))
    row = int(round(y))
    arr[row : row + thickness, left:right] = 0


def test_heads_on_short_ledger_lines_above_the_staff_are_found() -> None:
    """基础扫描带（±2.5 格）外的加线符头靠局部条带二次扫描补回来（R-12）。"""
    arr = _page()
    # 顶线上方 3 格 = 第三根加线（rel=14）；4 格 = 第四根（rel=16），都超出基础带
    y14 = LINES[0] - 3.0 * DEG
    y16 = LINES[0] - 4.0 * DEG
    _draw_ledger_line(arr, 150.0, y14, DEG)
    _draw_ledger_line(arr, 300.0, y16, DEG)
    draw_notehead(arr, 150.0, y14, DEG)
    draw_notehead(arr, 300.0, y16, DEG)

    found = find_noteheads(arr, _system(), DEG)

    assert _near(found, 150.0, y14) is not None, [(head.x, head.y) for head in found]
    assert _near(found, 300.0, y16) is not None, [(head.x, head.y) for head in found]


def test_notehead_above_the_band_without_a_ledger_line_is_not_reported() -> None:
    """没有加线的带外空白不扫：那里的符头（或文字）不报（R-12）。"""
    arr = _page()
    draw_notehead(arr, 150.0, LINES[0] - 3.0 * DEG, DEG)  # 顶线上方 3 格，但无加线

    assert find_noteheads(arr, _system(), DEG) == []


def test_ledger_band_scan_stays_near_the_detected_ledger_line() -> None:
    """二次扫描只在加线附近约 4 格宽的 x 条带里：同高度远处的内容不扫。"""
    arr = _page()
    y14 = LINES[0] - 3.0 * DEG
    _draw_ledger_line(arr, 150.0, y14, DEG)  # 加线 x 约 127–173，条带约 107–193
    draw_notehead(arr, 150.0, y14, DEG)  # 加线上：要找到
    draw_notehead(arr, 250.0, y14, DEG)  # 同高度但离加线 5 格：不在条带里

    found = find_noteheads(arr, _system(), DEG)

    assert _near(found, 150.0, y14) is not None, [(head.x, head.y) for head in found]
    assert _near(found, 250.0, y14) is None, [(head.x, head.y) for head in found]


def test_head_inside_the_base_band_is_not_duplicated_by_the_ledger_scan() -> None:
    """第一根加线（rel=10）落在基础带内：基础扫描和加线条带都看得到，去重后只留一个。"""
    arr = _page()
    y10 = LINES[0] - 1.0 * DEG  # 顶线上方 1 格
    _draw_ledger_line(arr, 150.0, y10, DEG)
    draw_notehead(arr, 150.0, y10, DEG)

    found = find_noteheads(arr, _system(), DEG)

    assert len(found) == 1, [(head.x, head.y) for head in found]
    assert _near(found, 150.0, y10) is not None


def test_high_ledger_head_is_kept_when_chord_low_head_shares_the_same_x() -> None:
    """同一 x 的叠置：加线高音与带内低音都保留（基础带/加线条带按 (x,y) 合并，NMS 口径不变）。"""
    arr = _page()
    y14 = LINES[0] - 3.0 * DEG
    _draw_ledger_line(arr, 150.0, y14, DEG)
    draw_notehead(arr, 150.0, y14, DEG)  # 加线上的高音（rel=14）
    draw_notehead(arr, 150.0, LINES[-1], DEG)  # 同一 x 的带内低音（最下线）

    found = find_noteheads(arr, _system(), DEG)

    assert len(found) == 2, [(head.x, head.y) for head in found]
    assert _near(found, 150.0, y14) is not None
    assert _near(found, 150.0, LINES[-1]) is not None


# ---- 空心（whole/minim）字形：gallery 刻印的宽空心/透镜孔空心（R-12）--------------


def _draw_hollow_head(
    arr: np.ndarray,
    cx: float,
    cy: float,
    deg: float,
    width_deg: float,
    height_deg: float,
    hole_width_deg: float,
    hole_height_deg: float,
    angle_deg: float = -20.0,
) -> None:
    """画刻印风格的空心符头：外椭圆墨、内椭圆挖白（整窗模板扫描要认的环/透镜孔字形）。"""
    import cv2

    shift = 4
    scale = 1 << shift
    center = (int(round(cx * scale)), int(round(cy * scale)))
    outer = (
        int(round(width_deg * deg / 2.0 * scale)),
        int(round(height_deg * deg / 2.0 * scale)),
    )
    cv2.ellipse(arr, center, outer, angle_deg, 0, 360, 0, -1, cv2.LINE_AA, shift)
    inner = (
        int(round(hole_width_deg * deg / 2.0 * scale)),
        int(round(hole_height_deg * deg / 2.0 * scale)),
    )
    cv2.ellipse(arr, center, inner, angle_deg, 0, 360, 255, -1, cv2.LINE_AA, shift)


def test_wide_hollow_whole_note_is_detected_as_hollow() -> None:
    """全音符：gallery 刻印是 1.66 格宽的薄环（内孔约 0.72×0.76 格），必须检出且 filled=False。"""
    arr = _page()
    _draw_hollow_head(arr, 200.0, 170.0, DEG, 1.66, 1.0, 0.72, 0.76, angle_deg=0.0)

    found = find_noteheads(arr, _system(), DEG)

    head = _near(found, 200.0, 170.0, tol=2.0)
    assert head is not None, [(h.x, h.y, h.filled) for h in found]
    assert head.filled is False
    assert 1.5 * DEG <= head.width <= 1.9 * DEG, head.width


def test_minim_hollow_head_is_detected_as_hollow() -> None:
    """二分音符：透镜孔空心（外 1.2×0.92 格、孔 0.94×0.56 格、倾角 −20°）必须检出且 filled=False。"""
    arr = _page()
    _draw_hollow_head(arr, 200.0, 170.0, DEG, 1.2, 0.92, 0.94, 0.56, angle_deg=-20.0)

    found = find_noteheads(arr, _system(), DEG)

    head = _near(found, 200.0, 170.0, tol=2.0)
    assert head is not None, [(h.x, h.y, h.filled) for h in found]
    assert head.filled is False


def test_wide_solid_ellipse_is_not_reported_as_hollow() -> None:
    """同样 1.66 格宽的实心椭圆不是空心：宁可漏检也不许当空心头报出来（不许用假头换召回）。"""
    import cv2

    arr = _page()
    shift = 4
    scale = 1 << shift
    cv2.ellipse(
        arr,
        (int(round(200.0 * scale)), int(round(170.0 * scale))),
        (int(round(1.66 * DEG / 2.0 * scale)), int(round(1.0 * DEG / 2.0 * scale))),
        0.0, 0, 360, 0, -1, cv2.LINE_AA, shift,
    )

    found = find_noteheads(arr, _system(), DEG)

    assert not any(head.filled is not True for head in found), [
        (head.x, head.y, head.filled) for head in found
    ]


def test_hollow_head_cut_by_ledger_line_is_detected() -> None:
    """加线穿过空心字形（上下两段）时也要检出：宽全音符 + 短横加线，靠动态带补。

    真图里加线是画在符头之上的（穿过环的左右壁和中间的孔），所以这里先画符头再画线。
    """
    arr = _page()
    y = LINES[0] - 3.0 * DEG  # 顶线上方 3 格（第三根加线，基础带外）
    _draw_hollow_head(arr, 200.0, y, DEG, 1.66, 1.0, 0.72, 0.76, angle_deg=0.0)
    _draw_ledger_line(arr, 200.0, y, DEG)

    found = find_noteheads(arr, _system(), DEG)

    head = _near(found, 200.0, y, tol=2.0)
    assert head is not None, [(h.x, h.y, h.filled) for h in found]
    assert head.filled is False


def test_window_scan_splits_stacked_heads_at_same_x() -> None:
    """(x,y) 双条件去重：全局与窄窗都保留同 x 上下叠置（相距 1 格）的 2 个和弦头；旧 x-NMS 只出 1 个。"""
    arr = _page()
    x = 300.0
    y_low, y_high = 180.0, 160.0  # 相邻两条线上的同 x 叠置（相距 1 格）
    draw_notehead(arr, x, y_low, DEG, filled=True)
    draw_notehead(arr, x, y_high, DEG, filled=True)

    assert len(find_noteheads(arr, _system(), DEG)) == 2

    window = dict(x0=x - 0.8 * DEG, x1=x + 0.8 * DEG, y0=y_high - 1.0 * DEG, y1=y_low + 1.0 * DEG)
    stacked = heads.find_noteheads_in_window(arr, _system(), DEG, **window)
    assert len(stacked) == 2, [(head.x, head.y) for head in stacked]
    assert [head.x for head in stacked] == sorted(head.x for head in stacked)

    legacy = heads.find_noteheads_in_window(
        arr, _system(), DEG, stack_aware=False, **window)
    assert len(legacy) == 1, [(head.x, head.y) for head in legacy]


def test_window_scan_ignores_content_outside_window() -> None:
    """窗口外的符头不许扫进来：ROI 只为让模板放得下而外扩，候选中心必须落在窗口内。"""
    arr = _page()
    draw_notehead(arr, 300.0, 180.0, DEG, filled=True)  # 窗口内
    draw_notehead(arr, 250.0, 180.0, DEG, filled=True)  # 窗口外（x 差 2.5 格）

    found = heads.find_noteheads_in_window(
        arr, _system(), DEG,
        x0=300.0 - 0.6 * DEG, x1=300.0 + 0.6 * DEG,
        y0=180.0 - 2.0 * DEG, y1=180.0 + 2.0 * DEG,
    )

    assert len(found) == 1, [(head.x, head.y) for head in found]
    assert abs(found[0].x - 300.0) <= 1.5


def test_merged_aware_window_recovers_touching_head_chain() -> None:
    """R-20 补充 anchor 窗口：三个贴连的实心符头，默认量宽超验收（中间那个丢）；
    merged_aware=True 允许宽度到 3.0 格后三个都保留（宽度截到验收上界）。"""
    arr = _page()
    xs = (240.0, 262.0, 284.0)
    for x in xs:
        draw_notehead(arr, x, 180.0, DEG, filled=True)
    window = dict(x0=220.0, x1=305.0, y0=160.0, y1=200.0)

    default = heads.find_noteheads_in_window(arr, _system(), DEG, **window)
    assert len(default) == 2, [(head.x, head.width) for head in default]

    merged = heads.find_noteheads_in_window(
        arr, _system(), DEG, merged_aware=True, **window)
    assert [round(head.x) for head in merged] == [240, 262, 284]
    assert all(0.7 * DEG <= head.width <= 1.6 * DEG for head in merged)


def test_merged_aware_window_still_rejects_stem_and_beam_ink() -> None:
    """负样本守卫：窗口里只有符干/横梁拼接的墨迹、目标 x 没有真符头 →
    merged_aware 也必须返回 0 个（不许把贴连的干/梁拼成符头）。"""
    arr = _page()
    arr[150:210, 300:305] = 0   # 竖符干
    arr[166:176, 220:340] = 0   # 粗横梁

    found = heads.find_noteheads_in_window(
        arr, _system(), DEG,
        x0=220.0, x1=340.0, y0=150.0, y1=210.0, merged_aware=True)

    assert found == [], [(head.x, head.y, head.score) for head in found]


def test_merged_aware_requires_explicit_opt_in() -> None:
    """默认 merged_aware=False：贴连头的量宽例外不启用，行为与 task-7 一致。"""
    arr = _page()
    for x in (240.0, 262.0, 284.0):
        draw_notehead(arr, x, 180.0, DEG, filled=True)

    default = heads.find_noteheads_in_window(
        arr, _system(), DEG, x0=220.0, x1=305.0, y0=160.0, y1=200.0)

    assert len(default) == 2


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
    """旧实现（整图 dilate + 全图 mask）作等价参考。"""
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
    assert 512 * 512 >= head_scan._LOCAL_MAXIMA_SPARSE_MIN_PIXELS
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
