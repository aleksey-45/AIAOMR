"""`locate/staff/beams.py`：横梁段/层候选（规格 §2.1 R-16、§2.11 SP-10）。

合成图：五条 1 px 谱线 + 若干 2 px 宽竖符干 + 7 px 厚横梁（本页梁厚/符干厚 ≈3.5 倍）。
重点测三件事：一条长梁只算一次入射、叠层按层分开、只接一根符干的短段是 beam hook。
"""

from __future__ import annotations

import numpy as np
import pytest

from aiaomr.kernel.contracts import MeasureBox, System
from aiaomr.score.locate.staff import beams as beams_module
from aiaomr.score.locate.staff.beams import Beam, find_beams, incident_counts
from aiaomr.score.locate.staff.stems import Stem

DEG = 12.0
LINES = [100.0, 112.0, 124.0, 136.0, 148.0]
BOXES = ((80.0, 220.0), (220.0, 360.0), (360.0, 500.0))
BEAM_THICKNESS = 7
STEM_TOP = 60
STEM_BOTTOM = 160


def _page(width: int = 520, height: int = 300) -> np.ndarray:
    arr = np.full((height, width), 255, dtype=np.uint8)
    for line in LINES:
        row = int(round(line))
        arr[row : row + 1, :] = 0
    return arr


def _system() -> System:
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
        headerX1=80.0,
    )


def _stem(arr: np.ndarray, x: int) -> None:
    arr[STEM_TOP:STEM_BOTTOM, x : x + 2] = 0


def _stems_at(*xs: int, direction: str = "up") -> list[Stem]:
    """符干朝上：自由端（梁所在端）是 top。"""
    return [
        Stem(x=float(x), top=float(STEM_TOP), bottom=float(STEM_BOTTOM),
             thickness=2.0, direction=direction, head_index=None)
        for x in xs
    ]


def _beam(
    arr: np.ndarray, x0: int, x1: int, y: int, slope: float = 0.0,
    thickness: int = BEAM_THICKNESS,
) -> None:
    """按斜率画一条梁：每个 x 列涂 y+slope·(x−x0) 起的 thickness 行。"""
    for x in range(x0, x1 + 1):
        top = int(round(y + slope * (x - x0)))
        arr[top : top + thickness, x] = 0


def test_single_beam_two_stems() -> None:
    arr = _page()
    for x in (100, 160):
        _stem(arr, x)
    _beam(arr, 100, 161, y=55)
    beams = find_beams(arr, _system(), DEG, _stems_at(100, 160))
    assert len(beams) == 1
    assert (beams[0].layer, beams[0].stems) == (1, (0, 1))
    assert incident_counts(_stems_at(100, 160), beams) == [1, 1]


def test_double_beam_counts_two_layers() -> None:
    arr = _page()
    for x in (100, 160):
        _stem(arr, x)
    _beam(arr, 100, 161, y=55)
    _beam(arr, 100, 161, y=64)
    stems = _stems_at(100, 160)
    beams = find_beams(arr, _system(), DEG, stems)
    assert len(beams) == 2
    assert {beam.layer for beam in beams} == {1, 2}
    assert all(beam.stems == (0, 1) for beam in beams)
    assert incident_counts(stems, beams) == [2, 2]


def test_stacked_double_beams_with_touching_layers() -> None:
    """两层梁紧贴（间隙 0）：不许被当成“一层厚梁”整段丢掉，必须仍是两层、入射 2。"""
    arr = _page()
    for x in (100, 160):
        _stem(arr, x)
    _beam(arr, 100, 161, y=50, thickness=5)
    _beam(arr, 100, 161, y=55, thickness=5)  # 与上一层紧贴
    stems = _stems_at(100, 160)
    beams = find_beams(arr, _system(), DEG, stems)
    assert len(beams) == 2, [(beam.top, beam.bottom, beam.layer) for beam in beams]
    assert {beam.layer for beam in beams} == {1, 2}
    assert all(beam.stems == (0, 1) for beam in beams)
    assert incident_counts(stems, beams) == [2, 2]


def test_stacked_double_beams_with_one_row_gap() -> None:
    """两层梁只隔 1 行：不许被合并判据粘成一层再丢掉。"""
    arr = _page()
    for x in (100, 160):
        _stem(arr, x)
    _beam(arr, 100, 161, y=50, thickness=5)
    _beam(arr, 100, 161, y=56, thickness=5)  # 间隔 1 行
    stems = _stems_at(100, 160)
    beams = find_beams(arr, _system(), DEG, stems)
    assert len(beams) == 2, [(beam.top, beam.bottom, beam.layer) for beam in beams]
    assert {beam.layer for beam in beams} == {1, 2}
    assert incident_counts(stems, beams) == [2, 2]


def test_partial_beam_hook_counts_one_stem() -> None:
    arr = _page()
    for x in (100, 160):
        _stem(arr, x)
    _beam(arr, 100, 161, y=55)
    _beam(arr, 140, 161, y=64)  # 只盖住右符干的短段 = beam hook
    stems = _stems_at(100, 160)
    beams = find_beams(arr, _system(), DEG, stems)
    assert len(beams) == 2
    assert sorted(beam.stems for beam in beams) == [(0, 1), (1,)]
    assert incident_counts(stems, beams) == [1, 2]


def test_slanted_beam_is_found() -> None:
    arr = _page()
    for x in (100, 160):
        _stem(arr, x)
    _beam(arr, 100, 161, y=55, slope=-0.20)  # 右端高 12 px = 1 格
    beams = find_beams(arr, _system(), DEG, _stems_at(100, 160))
    assert len(beams) == 1
    assert beams[0].stems == (0, 1)


def test_long_beam_counts_each_stem_once() -> None:
    """关键回归：四根符干一条长梁，不能按相邻对重复计数。"""
    arr = _page()
    xs = (100, 160, 220, 280)
    for x in xs:
        _stem(arr, x)
    _beam(arr, 100, 281, y=55)
    stems = _stems_at(*xs)
    beams = find_beams(arr, _system(), DEG, stems)
    assert len(beams) == 1
    assert beams[0].stems == (0, 1, 2, 3)
    assert incident_counts(stems, beams) == [1, 1, 1, 1]


def test_staff_line_is_not_a_beam() -> None:
    """只有谱线、无符干时 find_beams 返回 []。"""
    arr = _page()
    assert find_beams(arr, _system(), DEG, []) == []


def test_beam_gap_outside_band_is_rejected() -> None:
    """两干间距 20 格（>12）的长横条不是横梁。"""
    arr = _page(width=600)
    for x in (100, 340):
        _stem(arr, x)
    _beam(arr, 100, 341, y=55)
    assert find_beams(arr, _system(), DEG, _stems_at(100, 340)) == []


def test_beam_has_no_duration_semantics() -> None:
    """SP-09：`locate/` 只交几何候选，不许出现时值/音高语义。"""
    assert set(Beam.__dataclass_fields__) == {"x0", "x1", "top", "bottom", "layer", "stems"}


@pytest.mark.parametrize(
    ("name", "value"),
    [
        ("_BEAM_GAP_DEG", (0.8, 12.0)),
        ("_BEAM_COVERAGE", 0.80),
        ("_BEAM_ROW_GAP_DEG", 0.12),
        ("_BEAM_THICKNESS_RATIO", (2.0, 4.5)),
        ("_BEAM_EXPECTED_THICKNESS_RATIO", 3.5),
        ("_BEAM_ATTACH_TOL_DEG", 0.30),
        ("_BEAM_BAND_DEG", 1.2),
        ("_BEAM_MAX_LAYERS", 3),
        ("_BEAM_STEM_ERASE_DEG", 0.12),
        ("_BEAM_SMOOTH_KERNEL_PX", 3),
        ("_BEAM_SLOPE_MAX", 0.25),
        ("_BEAM_MERGE_GAP_DEG", 0.40),
        ("_BEAM_MERGE_OVERLAP", 0.50),
        ("_BEAM_LAYER_SPLIT_RATIO", (1.30, 3.20)),
    ],
)
def test_constants_are_locked_to_spec_5_2(name: str, value: object) -> None:
    """§5.2 登记的固定常量必须逐字锁住，改阈值先改规格。"""
    assert getattr(beams_module, name) == value
