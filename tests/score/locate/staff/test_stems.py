"""`locate/staff/stems.py`：符干候选（规格 §2.1 R-15、§2.11 SP-09/SP-10）。

合成图：白底 + 五条 1 px 谱线 + 手工画的竖墨迹；符头用 `NoteHead` 手工构造，不依赖符头检测。
只测「符干在哪、多粗、多长、朝哪、配到哪个头」——时值语义不在这一层（SP-09）。
"""

from __future__ import annotations

import numpy as np
import pytest

from aiaomr.kernel.contracts import MeasureBox, System
from aiaomr.score.locate.staff import stems as stems_module
from aiaomr.score.locate.staff.heads import NoteHead
from aiaomr.score.locate.staff.stems import Stem, find_stems

DEG = 12.0
LINES = [100.0, 112.0, 124.0, 136.0, 148.0]
BOXES = ((80.0, 220.0), (220.0, 360.0), (360.0, 500.0))


def _page(width: int = 520, height: int = 300) -> np.ndarray:
    """白底 + 五条 1 px 谱线。"""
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


def _head(x: float, y: float) -> NoteHead:
    return NoteHead(x=x, y=y, width=1.0 * DEG, height=0.95 * DEG, filled=True, score=0.9)


def _draw_stem(arr: np.ndarray, x: int, top: int, bottom: int, thickness: int = 2) -> None:
    arr[top:bottom, x : x + thickness] = 0


def _draw_stem_skipping_lines(
    arr: np.ndarray, x: int, top: int, bottom: int, thickness: int = 2, hole: int = 2
) -> None:
    """画符干，但在每根谱线行抠掉 `hole` px（模拟真图谱线把符干切断）。"""
    line_rows = {int(round(line)) for line in LINES}
    for row in range(top, bottom):
        if any(row - offset in line_rows for offset in range(hole)):
            continue
        arr[row, x : x + thickness] = 0


def test_attaches_up_stem_to_head() -> None:
    """干在头上方（bottom 贴头中心）→ 一根符干、配对成功、方向 up。"""
    arr = _page()
    _draw_stem(arr, x=200, top=60, bottom=100, thickness=2)
    head = _head(200.0, 100.0)
    stems = find_stems(arr, _system(), DEG, [head])
    assert len(stems) == 1
    assert stems[0].head_index == 0
    assert stems[0].direction == "up"
    assert 3.0 <= (stems[0].bottom - stems[0].top) / DEG <= 4.5


def test_direction_down() -> None:
    """干在头下方（top 贴头中心）→ direction down。"""
    arr = _page()
    _draw_stem(arr, x=200, top=100, bottom=140, thickness=2)
    stems = find_stems(arr, _system(), DEG, [_head(200.0, 100.0)])
    assert len(stems) == 1
    assert stems[0].direction == "down"


def test_bridges_staff_line_gaps() -> None:
    """谱线行把符干抠掉 2 px，仍然只出一根 stem（R-15 的断口桥接）。"""
    arr = _page()
    _draw_stem_skipping_lines(arr, x=200, top=84, bottom=124, thickness=2, hole=2)
    stems = find_stems(arr, _system(), DEG, [])
    assert len(stems) == 1
    assert 3.0 <= (stems[0].bottom - stems[0].top) / DEG <= 3.8


def test_barline_is_not_attached() -> None:
    """贯穿谱表、贴小节框边界的竖线不算符干（不与任何符头配对）。"""
    arr = _page()
    _draw_stem(arr, x=220, top=96, bottom=152, thickness=2)
    stems = find_stems(arr, _system(), DEG, [])
    assert not [stem for stem in stems if abs(stem.x - 220) < 3]


def test_thickness_outside_band_is_rejected() -> None:
    """6 px 粗竖条（deg=12 时 0.5 格）超出符干厚度带，不出候选。"""
    arr = _page()
    _draw_stem(arr, x=200, top=60, bottom=100, thickness=6)
    assert find_stems(arr, _system(), DEG, [_head(200.0, 100.0)]) == []


def test_stem_table_is_deterministic() -> None:
    """同输入调两次，Stem 列表逐字段相等。"""
    arr = _page()
    _draw_stem(arr, x=200, top=60, bottom=100, thickness=2)
    system = _system()
    heads = [_head(200.0, 100.0)]
    assert find_stems(arr, system, DEG, heads) == find_stems(arr, system, DEG, heads)


def test_finds_stem_far_below_staff() -> None:
    """符头在谱表下方 4 格、干朝上：仍在检测带内（2.5 格带的实现会漏掉）。"""
    arr = _page(height=320)
    head_y = 148.0 + 4.0 * DEG
    _draw_stem(arr, x=200, top=int(head_y) - 40, bottom=int(head_y), thickness=2)
    stems = find_stems(arr, _system(), DEG, [_head(200.0, head_y)])
    assert len(stems) == 1
    assert stems[0].head_index == 0
    assert stems[0].direction == "up"


def test_shared_stem_attaches_all_chord_heads() -> None:
    """同 x 叠置和弦共享一根干：`head_indices` 收下两个头，`head_index` 桥接首个。"""
    arr = _page()
    # 干朝上（自由端在上、下端贴最低头）：两个头都在干的纵向覆盖范围内
    _draw_stem(arr, x=206, top=88, bottom=114, thickness=2)
    heads = [_head(200.0, 100.0), _head(200.0, 114.4)]  # 同 x，y 差 1.2 格

    stems = find_stems(arr, _system(), DEG, heads)

    assert len(stems) == 1
    assert stems[0].head_indices == (0, 1)
    assert stems[0].head_index == 0
    assert stems[0].direction == "up"


def test_long_headed_stem_is_kept_for_chord_span() -> None:
    """和弦共享干比常规 5.5 格长：一端接着符头时允许到 `_STEM_HEADED_MAX_LENGTH_DEG`。"""
    arr = _page(height=400)
    # deg=12：6.3 格 = 76 px，超过常规长度上限 5.5 格；底端接到低音头
    _draw_stem(arr, x=206, top=80, bottom=156, thickness=2)
    heads = [_head(200.0, 92.0), _head(200.0, 152.0)]

    stems = find_stems(arr, _system(), DEG, heads)

    assert len(stems) == 1
    assert stems[0].head_indices == (0, 1)
    assert (stems[0].bottom - stems[0].top) / DEG > 5.5


def test_long_stem_without_head_is_rejected() -> None:
    """没有符头连接的长竖线仍然按常规长度上限拒绝（不整体放宽长度门）。"""
    arr = _page(height=400)
    _draw_stem(arr, x=206, top=80, bottom=156, thickness=2)
    heads = [_head(400.0, 100.0)]  # 远处的头：长竖线配不上任何头

    assert find_stems(arr, _system(), DEG, heads) == []


def test_stem_dataclass_has_no_semantics() -> None:
    """SP-09：`locate/` 只交几何候选，不许出现时值/音高语义。"""
    assert set(Stem.__dataclass_fields__) == {
        "x", "top", "bottom", "thickness", "direction", "head_indices"
    }
    # 向后兼容：旧写法 `head_index=` 仍能构造，属性桥接首个头。
    legacy = Stem(x=1.0, top=2.0, bottom=3.0, thickness=2.0,
                  direction="up", head_index=4)
    assert legacy.head_indices == (4,)
    assert legacy.head_index == 4
    assert Stem(x=1.0, top=2.0, bottom=3.0, thickness=2.0,
                direction=None).head_index is None


@pytest.mark.parametrize(
    ("name", "value"),
    [
        ("_THICKNESS_HIST_DEG", (0.05, 0.40)),
        ("_STEM_THICKNESS_DEG", (0.08, 0.30)),
        ("_STEM_LENGTH_DEG", (1.2, 5.5)),
        ("_STEM_HEADED_MAX_LENGTH_DEG", 12.0),
        ("_STEM_GAP_DEG", 0.10),
        ("_STEM_COL_MERGE_DEG", 0.06),
        ("_STEM_ATTACH_DX_DEG", 0.85),
        ("_STEM_ATTACH_DY_DEG", 0.70),
        ("_STEM_SLOPE_MAX", 0.15),
        ("_STEM_PAGE_THICKNESS_FALLBACK_DEG", 0.14),
        ("_STEM_WIDTH_VS_PAGE", (0.5, 2.0)),
        ("_STEM_WIDE_ROW_FACTOR", 2.0),
        ("_STEM_BAND_PAD_DEG", 6.0),
        ("_LINE_ROW_COVERAGE", 0.70),
        ("_BARLINE_LENGTH_RATIO", 0.90),
        ("_BARLINE_EDGE_DEG", 0.20),
        ("_THICKNESS_HIST_PAD_DEG", 1.0),
        ("_STEM_TAB_PAD_DEG", 1.0),
    ],
)
def test_constants_are_locked_to_spec_5_2(name: str, value: object) -> None:
    """§5.2 登记的固定常量必须逐字锁住，改阈值先改规格。"""
    assert getattr(stems_module, name) == value
