"""`locate/staff/beams.py`：横梁段/层候选（规格 §2.1 R-16、§2.11 SP-10）。

合成图：五条 1 px 谱线 + 若干 2 px 宽竖符干 + 7 px 厚横梁（本页梁厚/符干厚 ≈3.5 倍）。
重点测三件事：一条长梁只算一次入射、叠层按层分开、只接一根符干的短段是 beam hook。
"""

from __future__ import annotations

import json
from pathlib import Path

import numpy as np
import pytest

from aiaomr.kernel.contracts import MeasureBox, System
from aiaomr.score.locate.staff import beam_geometry, beam_layers
from aiaomr.score.locate.staff import beams as beams_module
from aiaomr.score.locate.staff.beam_geometry import Segment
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


def test_triple_beam_third_layer_attaches() -> None:
    """32 分复梁（3 层）：第三层中心离自由端约 1.6 格，旧梁带 1.2 格接不上（gallery bar22-25）。"""
    arr = _page()
    xs = (100, 160, 220)
    for x in xs:
        _stem(arr, x)
    _beam(arr, 100, 221, y=57, thickness=5)
    _beam(arr, 100, 221, y=67, thickness=5)
    _beam(arr, 100, 221, y=77, thickness=5)
    stems = _stems_at(*xs)
    beams = find_beams(arr, _system(), DEG, stems)
    assert len(beams) == 3, [(beam.top, beam.bottom, beam.layer) for beam in beams]
    assert incident_counts(stems, beams) == [3, 3, 3]


def test_touching_layers_are_not_guessed_from_thickness() -> None:
    """已知限制：紧贴/1 行间隙的叠层没有白缝证据，不猜层（2026-10-26 删厚度均分后）。

    旧的 `_split_touching_layers` 按"整块厚度 / 期望梁厚"均分，会把单梁拆成两层
    （bar40 的单梁被拆成两层假 16 分）；现在只认列方向"黑-白-黑"证据：没有白缝就
    是单层。真正紧贴的 16 分双梁因此会少算一层——记在这里，防止以后又悄悄变回"按厚度猜"。
    """
    arr = _page()
    for x in (100, 160):
        _stem(arr, x)
    _beam(arr, 100, 161, y=50, thickness=5)
    _beam(arr, 100, 161, y=55, thickness=5)  # 与上一层紧贴
    stems = _stems_at(100, 160)
    beams = find_beams(arr, _system(), DEG, stems)
    assert len(beams) == 1, [(beam.top, beam.bottom, beam.layer) for beam in beams]
    assert incident_counts(stems, beams) == [1, 1]


def test_sparse_white_holes_do_not_add_layers() -> None:
    """白缝证据不足（只有 5/61 列有缝）不能算第二层：旧"最大黑带数"会数成 2 层。"""
    arr = _page()
    for x in (100, 160):
        _stem(arr, x)
    _beam(arr, 100, 161, y=50, thickness=14)  # 厚单梁
    for x in range(120, 125):  # 只在 5 列打穿 4 行白洞（> gap_limit，但支撑 8%）
        arr[56:60, x] = 255
    stems = _stems_at(100, 160)
    beams = find_beams(arr, _system(), DEG, stems)
    assert len(beams) == 1, [(beam.top, beam.bottom, beam.layer) for beam in beams]
    assert incident_counts(stems, beams) == [1, 1]


def test_legal_layer_count_requires_white_support() -> None:
    """30% 的列有白缝才承认双层；29% 不够（阈值 = `BEAM_WHITE_SUPPORT`）。"""
    two = [[[0, 1], [10, 11]]] * 30 + [[[0, 1]]] * 70
    assert beam_layers.legal_layer_count(two) == 2
    below = [[[0, 1], [10, 11]]] * 29 + [[[0, 1]]] * 71
    assert beam_layers.legal_layer_count(below) == 1


def test_line_erased_gap_is_bridged_not_white_band() -> None:
    """缝里的行全在已知谱线行集合 → 被擦线切开的同一根梁，桥接回 1 层。"""
    cols = np.repeat(np.arange(20, dtype=np.float64), 10)
    upper = np.tile(np.arange(10, 20, dtype=np.float64), 20)
    lower = np.tile(np.arange(30, 40, dtype=np.float64), 20)
    segment = Segment(
        ys=np.concatenate([upper, lower]),
        xs=np.concatenate([cols, cols]),
        slope=0.0,
    )
    line_set = set(range(20, 30))
    layers = beam_layers.column_stroke_layers(segment, DEG, line_set, 4.0, 20.0)
    assert layers == []


def test_parallel_white_band_gives_two_layers() -> None:
    """黑-白-黑：两条平行黑带 + 真实白缝 → 2 层，每层厚度各自在带内。"""
    cols = np.repeat(np.arange(20, dtype=np.float64), 10)
    upper = np.tile(np.arange(10, 20, dtype=np.float64), 20)
    lower = np.tile(np.arange(30, 40, dtype=np.float64), 20)
    segment = Segment(
        ys=np.concatenate([upper, lower]),
        xs=np.concatenate([cols, cols]),
        slope=0.0,
    )
    layers = beam_layers.column_stroke_layers(segment, DEG, set(), 4.0, 20.0)
    assert len(layers) == 2
    assert [round(layer[2], 1) for layer in layers] == [10.0, 10.0]


def test_steep_single_stem_stripe_is_not_a_beam() -> None:
    """只接 1 根符干的陡斜笔画是符尾，不是梁（ND p1 实测符尾斜率 0.57-1.20，真梁连 ≥2 根符干）。"""
    arr = _page()
    _stem(arr, 100)
    _beam(arr, 100, 131, y=44, slope=0.6, thickness=7)
    stems = _stems_at(100)
    beams = find_beams(arr, _system(), DEG, stems)
    assert beams == [], [(beam.x0, beam.x1, beam.stems) for beam in beams]


def test_curved_flag_blob_is_not_a_beam() -> None:
    """梁是平行带：上下沿斜率差大的弯钩是符尾，不是梁（ND p1 的 20 个符尾曾被读成梁）。"""
    arr = _page()
    _stem(arr, 100)
    for px in range(100, 132):
        arr[57:63 + (px - 100) // 2, px] = 0   # 下沿每 2 列降 1：两条边不平行（斜率差 0.5）
    stems = _stems_at(100)
    beams = find_beams(arr, _system(), DEG, stems)
    assert beams == [], [(beam.x0, beam.x1, beam.stems) for beam in beams]


def test_steep_beam_with_large_interval_is_found() -> None:
    """大跳音程的梁可以很陡（ND m79/80 实测斜率 1.17），斜率上限会把整条梁滤掉。"""
    arr = _page()
    arr[40:140, 100:102] = 0
    arr[88:188, 160:162] = 0
    _beam(arr, 100, 161, y=36, slope=0.8, thickness=7)
    stems = [
        Stem(x=100.0, top=40.0, bottom=140.0, thickness=2.0, direction="up", head_index=None),
        Stem(x=160.0, top=88.0, bottom=188.0, thickness=2.0, direction="up", head_index=None),
    ]
    beams = find_beams(arr, _system(), DEG, stems)
    assert len(beams) == 1, [(beam.top, beam.bottom) for beam in beams]
    assert beams[0].stems == (0, 1)


def test_thick_compact_blob_is_not_a_beam() -> None:
    """厚度超梁厚带、宽/厚 <2 的紧凑块是符尾/装饰，不是梁（gallery bar7 的假梁把 32 分读成八分）。"""
    ys = np.tile(np.arange(12, dtype=np.float64), 10)
    xs = np.repeat(np.arange(10, dtype=np.float64), 12)
    blob = Segment(ys=ys, xs=xs, slope=0.0)
    assert beam_layers.layer_candidates(blob, DEG, 4.0, 9.0, set()) == []
    ys2 = np.tile(np.arange(10, dtype=np.float64), 40)
    xs2 = np.repeat(np.arange(40, dtype=np.float64), 10)
    long_stroke = Segment(ys=ys2, xs=xs2, slope=0.0)
    assert len(beam_layers.layer_candidates(long_stroke, DEG, 4.0, 9.0, set())) == 1


def test_too_thin_segment_is_not_a_beam() -> None:
    """厚度低于梁厚下限的碎片（文字/杂线）不能靠单层兜底变成梁（gallery 4 根 2→3 的根因）。"""
    cols = np.repeat(np.arange(40, dtype=np.float64), 6)
    ys = np.tile(np.arange(10, 16, dtype=np.float64), 40)
    segment = Segment(ys=ys, xs=cols, slope=0.0)
    layers = beam_layers.layer_candidates(segment, DEG, 8.0, 20.0, set())
    assert layers == []


def test_steep_converged_beams_count_two_layers() -> None:
    """GP8 收敛 16 分双梁：上梁斜率实测到 0.286，旧 0.25 上限会整条漏掉（8 根 2→1 的根因）。"""
    arr = _page()
    arr[60:160, 100:102] = 0
    arr[92:192, 160:162] = 0
    _beam(arr, 100, 161, y=57, slope=0.30)
    _beam(arr, 100, 161, y=71, slope=0.30)
    stems = [
        Stem(x=100.0, top=60.0, bottom=160.0, thickness=2.0, direction="up", head_index=None),
        Stem(x=160.0, top=92.0, bottom=192.0, thickness=2.0, direction="up", head_index=None),
    ]
    beams = find_beams(arr, _system(), DEG, stems)
    assert len(beams) == 2, [(beam.top, beam.bottom) for beam in beams]
    assert incident_counts(stems, beams) == [2, 2]


def test_compact_in_band_blob_is_not_a_beam() -> None:
    """宽/厚比 <2 的紧凑块即使是梁厚带内的厚度也是符尾，不是梁（ND p1 的假梁把符尾读成八分）。"""
    arr = _page()
    _stem(arr, 100)
    _beam(arr, 100, 112, y=56, thickness=7)   # 13×7 px：厚 7 在带内，宽/厚 1.86 <2
    stems = _stems_at(100)
    beams = find_beams(arr, _system(), DEG, stems)
    assert beams == [], [(beam.x0, beam.x1, beam.stems) for beam in beams]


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


BEAM_FIXTURES = Path(__file__).resolve().parents[3] / "fixtures" / "staff" / "beams"
BEAM_MANIFEST = BEAM_FIXTURES / "manifest.json"


def _beam_fixtures() -> list[dict]:
    return json.loads(BEAM_MANIFEST.read_text(encoding="utf-8"))["manifest"]


def _load_beam_fixture(fixture: dict):
    from PIL import Image

    from aiaomr.kernel.contracts import MeasureBox, System
    from aiaomr.score.locate.staff.stems import Stem

    arr = np.asarray(Image.open(BEAM_FIXTURES / fixture["file"]).convert("L"), dtype=np.float32)
    width = float(arr.shape[1])
    system = System(
        id=1, page=0, y0=fixture["staffLines"][0], y1=fixture["staffLines"][-1],
        staffLines=list(fixture["staffLines"]), tabY0=0.0, tabY1=0.0, tabLines=[],
        measures=[MeasureBox(index=1, printed=None, x0=0.0, x1=width, width=width)],
        headerX0=0.0, headerX1=0.0,
    )
    stems = [
        Stem(x=sample["x"], top=sample["top"], bottom=sample["bottom"],
             thickness=sample["thickness"], direction=sample["direction"], head_index=None)
        for sample in fixture["stems"]
    ]
    return arr, system, stems


@pytest.mark.parametrize("fixture", _beam_fixtures(), ids=lambda fixture: fixture["name"])
def test_real_gallery_beam_systems_count_layers(fixture: dict) -> None:
    """gallery 真图裁片：每根带梁符干的入射层数与 task-13 交付时一致（标定/留出分组）。

    这批裁片锁的是"长段+子段同层重复不多算"（over 例）与回归面；个别已知少算样本也在
    `wrong` 里记录，防止修复过程中悄悄变差或数量漂移。
    """
    arr, system, stems = _load_beam_fixture(fixture)
    beams = find_beams(arr, system, fixture["deg"], stems)
    counts = incident_counts(stems, beams)
    wrong = [
        (sample["x"], sample["expected"], got)
        for sample, got in zip(fixture["stems"], counts)
        if sample["expected"] is not None and sample["expected"] != got
    ]
    assert wrong == [tuple(item) for item in fixture["after"]["wrong"]], wrong


def test_collinear_uses_x_union_width_for_merged_thickness() -> None:
    """同一层被谱线切成两段、x 范围互相重叠时，合并厚度按 x 并集算，不再虚高拒合并。"""
    rows = np.arange(30, 42, dtype=np.float64)
    first = beams_module._Segment(
        ys=np.tile(rows, 101), xs=np.repeat(np.arange(100.0, 201.0), 12), slope=0.0
    )
    second = beams_module._Segment(
        ys=np.tile(rows, 101), xs=np.repeat(np.arange(150.0, 251.0), 12), slope=0.0
    )
    # 并集宽度 151：combined = (1212+1212)/151 ≈ 16.1；旧口径 max(width)=101 → 24 > 20 被拒。
    assert beams_module._collinear(first, second, 12.0, 14.0, 20.0) is True
    assert beams_module._collinear(first, second, 12.0, 14.0, 10.0) is False


def test_convergent_double_beam_counts_two_layers() -> None:
    """收敛（非平行）双梁：列方向是 2 段，不能因为剪切后行投影连成一片就数成 1 层。"""
    arr = _page()
    for x in (100, 118):
        _stem(arr, x)
    _beam(arr, 100, 136, y=44, slope=0.12)  # 上梁左低右高
    _beam(arr, 100, 136, y=58, slope=-0.12)  # 下梁左高右低，与上梁只在右端贴合
    stems = _stems_at(100, 118)
    beams = find_beams(arr, _system(), DEG, stems)
    assert len(beams) == 2, [(beam.top, beam.bottom, beam.layer) for beam in beams]
    assert incident_counts(stems, beams) == [2, 2]


def test_same_layer_fragments_counted_once() -> None:
    """同 stem 上中心线差 ≤0.6×期望梁厚的两段 = 同一层，只按 x 更宽那段记一次。"""
    rows = np.arange(30, 42, dtype=np.float64)
    long_segment = beams_module._Segment(
        ys=np.tile(rows, 201), xs=np.repeat(np.arange(100.0, 301.0), 12), slope=0.0
    )
    sub_segment = beams_module._Segment(
        ys=np.tile(rows + 3, 61), xs=np.repeat(np.arange(160.0, 221.0), 12), slope=0.0
    )
    stems = _stems_at(100, 160, 220)
    raw = [
        {"segment": long_segment, "stems": (0, 1, 2), "mean_distance": 1.0},
        {"segment": sub_segment, "stems": (1,), "mean_distance": 4.0},
    ]
    guarded = beams_module._guard_same_layer(raw, stems, 7.0)
    counts = incident_counts(stems, [Beam(
        x0=beam["segment"].x0, x1=beam["segment"].x1,
        top=beam["segment"].top, bottom=beam["segment"].bottom,
        layer=1, stems=beam["stems"],
    ) for beam in guarded])
    assert counts == [1, 1, 1]


@pytest.mark.parametrize(
    ("name", "value"),
    [
        ("_BEAM_GAP_DEG", (0.8, 12.0)),
        ("_BEAM_ROW_GAP_DEG", 0.12),
        ("_BEAM_THICKNESS_RATIO", (2.0, 4.5)),
        ("_BEAM_EXPECTED_THICKNESS_RATIO", 3.5),
        ("_BEAM_ATTACH_TOL_DEG", 0.30),
        ("_BEAM_BAND_DEG", 2.0),
        ("_BEAM_MAX_LAYERS", 3),
        ("_BEAM_STEM_ERASE_DEG", 0.12),
        ("_BEAM_SMOOTH_KERNEL_PX", 3),
        ("_BEAM_MERGE_GAP_DEG", 0.40),
        ("_BEAM_MERGE_OVERLAP", 0.50),
        ("_BEAM_SAME_LAYER_RATIO", 0.6),
        ("_BEAM_WHITE_SUPPORT", 0.30),
        ("_BEAM_MIN_ASPECT_RATIO", 2.0),
        ("_BEAM_EDGE_SLOPE_TOL", 0.30),
        ("_BEAM_SINGLE_SLOPE_MAX", 0.50),
    ],
)
def test_constants_are_locked_to_spec_5_2(name: str, value: object) -> None:
    """§5.2 登记的固定常量必须逐字锁住，改阈值先改规格。"""
    assert getattr(beams_module, name) == value


def _reference_segment_slope(ys: np.ndarray, xs: np.ndarray) -> float:
    """重构前口径：逐列 bool 索引取上沿再最小二乘（测试内性能参考）。"""
    columns = np.unique(xs)
    if len(columns) < 2:
        return 0.0
    tops = np.array([ys[xs == column].min() for column in columns], dtype=np.float64)
    return float(np.polyfit(columns.astype(np.float64), tops, 1)[0])


def _reference_center_line(segment: Segment) -> tuple[float, float]:
    """重构前口径：逐列 bool 索引取列中心再最小二乘（测试内性能参考）。"""
    columns = np.unique(segment.xs)
    centers = np.array(
        [segment.ys[segment.xs == column].mean() for column in columns], dtype=np.float64)
    a, b = np.polyfit(columns.astype(np.float64), centers, 1)
    return float(a), float(b)


def _slanted_beam_pixels(seed: int) -> tuple[np.ndarray, np.ndarray]:
    """带斜率的、每列厚度随机的点集（模拟梁段像素）。"""
    rng = np.random.default_rng(seed)
    slope = float(rng.uniform(-0.25, 0.25))
    ys: list[float] = []
    xs: list[float] = []
    for column in range(24):
        top = int(round(30 + slope * column))
        for row in range(int(rng.integers(1, 5))):
            ys.append(float(top + row))
            xs.append(float(column))
    return np.asarray(ys, dtype=np.float64), np.asarray(xs, dtype=np.float64)


@pytest.mark.parametrize("seed", [1, 2, 3, 5])
def test_center_line_and_slope_match_per_column_reference(seed: int) -> None:
    """`center_line`/`segment_slope` 与逐列 bool 索引参考相等（1e-9 容差）。"""
    ys, xs = _slanted_beam_pixels(seed)
    reference = _reference_center_line(Segment(ys=ys, xs=xs, slope=0.0))
    got = beam_geometry.center_line(Segment(ys=ys, xs=xs, slope=0.0))
    assert got[0] == pytest.approx(reference[0], abs=1e-9)
    assert got[1] == pytest.approx(reference[1], abs=1e-9)
    assert beam_geometry.segment_slope(ys, xs) == pytest.approx(
        _reference_segment_slope(ys, xs), abs=1e-9)


def test_segment_caches_bbox_scalars_at_construction() -> None:
    """Segment 构造时缓存 bbox 标量（旧属性每次访问重跑 min/max，是 merge_similar 的热点）。"""
    segment = Segment(ys=np.array([5.0, 6.0, 5.0]), xs=np.array([2.0, 2.0, 4.0]), slope=0.0)
    expected = {"x0": 2.0, "x1": 4.0, "top": 5.0, "bottom": 6.0, "width": 3.0}
    fields = Segment.__dataclass_fields__
    for name, value in expected.items():
        assert name in fields, name
        assert getattr(segment, name) == value, name


def _reference_collinear(
    first: Segment, second: Segment, deg: float,
    expected_thickness: float, max_thickness: float,
) -> bool:
    """重构前的 `collinear`（用参考 center_line，避免引用被测实现）。"""
    union_width = max(1.0, max(first.x1, second.x1) - min(first.x0, second.x0) + 1)
    combined_thickness = (len(first.xs) + len(second.xs)) / union_width
    if combined_thickness > max_thickness:
        return False
    overlap_lo = max(first.x0, second.x0)
    overlap_hi = min(first.x1, second.x1)
    if overlap_hi >= overlap_lo:
        overlap = overlap_hi - overlap_lo + 1
        if overlap < beam_geometry.BEAM_MERGE_OVERLAP * min(first.width, second.width):
            return False
        columns = np.arange(int(np.ceil(overlap_lo)), int(np.floor(overlap_hi)) + 1,
                            dtype=np.float64)
        first_a, first_b = _reference_center_line(first)
        second_a, second_b = _reference_center_line(second)
        if columns.size == 0:
            return False
        return float(np.median(np.abs(
            (first_a * columns + first_b) - (second_a * columns + second_b)))) <= expected_thickness
    left, right = (first, second) if first.x0 <= second.x0 else (second, first)
    gap = right.x0 - left.x1 - 1
    if gap < 0 or gap > beam_geometry.BEAM_MERGE_GAP_DEG * deg:
        return False
    left_a, left_b = _reference_center_line(left)
    right_a, right_b = _reference_center_line(right)
    return abs(left_a * right.x0 + left_b - right_a * right.x0 - right_b) <= expected_thickness


def _reference_merge_similar(
    segments: list[Segment], deg: float, expected_thickness: float, max_thickness: float,
) -> list[Segment]:
    """重构前的 O(n²) 贪心合并（测试内保留作等价参考）。"""
    merged = list(segments)
    changed = True
    while changed:
        changed = False
        for i in range(len(merged)):
            for j in range(i + 1, len(merged)):
                if not _reference_collinear(
                    merged[i], merged[j], deg, expected_thickness, max_thickness
                ):
                    continue
                first, second = merged[i], merged[j]
                ys = np.concatenate([first.ys, second.ys])
                xs = np.concatenate([first.xs, second.xs])
                merged[i] = Segment(ys=ys, xs=xs, slope=_reference_segment_slope(ys, xs))
                merged.pop(j)
                changed = True
                break
            if changed:
                break
    return merged


def _random_beam_fragments(seed: int) -> list[Segment]:
    """一条斜梁按列切成几段（部分相邻/部分重叠），另加一条远离的杂线。"""
    rng = np.random.default_rng(seed)
    slope = float(rng.uniform(-0.15, 0.15))
    thickness = int(rng.integers(2, 6))
    column_pixels: list[list[tuple[float, float]]] = []
    for column in range(90):
        top = int(round(40 + slope * column))
        column_pixels.append([(float(column), float(top + row)) for row in range(thickness)])
    cuts = sorted(int(value) for value in rng.choice(np.arange(8, 82), size=4, replace=False))
    bounds = [0, *cuts, 90]
    segments: list[Segment] = []
    for index, (left, right) in enumerate(zip(bounds, bounds[1:])):
        start = max(0, left - (2 if index % 2 else 0))
        pixels = [pixel for group in column_pixels[start:right] for pixel in group]
        xs = np.array([pixel[0] for pixel in pixels], dtype=np.float64)
        ys = np.array([pixel[1] for pixel in pixels], dtype=np.float64)
        segments.append(Segment(ys=ys, xs=xs, slope=_reference_segment_slope(ys, xs)))
    stray_xs = np.repeat(np.arange(200.0, 205.0), 3)
    stray_ys = np.tile(np.array([10.0, 11.0, 12.0]), 5)
    segments.append(Segment(ys=stray_ys, xs=stray_xs, slope=0.0))
    return [segments[index] for index in rng.permutation(len(segments))]


@pytest.mark.parametrize("seed", [1, 2, 3, 7])
def test_merge_similar_matches_bruteforce(seed: int) -> None:
    """合并结果（顺序、bbox、像素集合）与重构前的 O(n²) 贪心逐项相等。"""
    segments = _random_beam_fragments(seed)
    expected = _reference_merge_similar(segments, DEG, 7.0, 20.0)
    actual = beam_geometry.merge_similar(segments, DEG, 7.0, 20.0)
    assert len(actual) == len(expected)
    for reference, segment in zip(expected, actual):
        assert (segment.x0, segment.x1, segment.top, segment.bottom) == (
            reference.x0, reference.x1, reference.top, reference.bottom)
        np.testing.assert_array_equal(segment.ys, reference.ys)
        np.testing.assert_array_equal(segment.xs, reference.xs)

