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
from aiaomr.score.locate.staff import beams as beams_module
from aiaomr.score.locate.staff.beams import find_beams, incident_counts
from aiaomr.score.locate.staff.stems import Stem

DEG = 12.0
LINES = [100.0, 112.0, 124.0, 136.0, 148.0]
BOXES = ((80.0, 220.0), (220.0, 360.0), (360.0, 500.0))
BEAM_THICKNESS = 7
STEM_TOP = 60
STEM_BOTTOM = 160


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
        ("_BEAM_PARTIAL_LAYER_VIDEO_DEG_MAX", 24.0),
    ],
)
def test_constants_are_locked_to_spec_5_2(name: str, value: object) -> None:
    """§5.2 登记的固定常量必须逐字锁住，改阈值先改规格。"""
    assert getattr(beams_module, name) == value


def _partial_layer_pixels() -> tuple[np.ndarray, System, list[Stem]]:
    """主梁跨 3 干、短第二梁只跨后 2 干：左半段是单带列（视频尺度端点裁剪同型）。"""
    arr = np.full((200, 200), 255, dtype=np.float32)
    arr[56:63, 38:123] = 0.0
    arr[66:73, 78:123] = 0.0
    for x in (40, 80, 120):
        arr[63:160, x:x + 2] = 0.0
    system = System(
        id=1, page=0, y0=100.0, y1=148.0,
        staffLines=[100.0, 112.0, 124.0, 136.0, 148.0],
        tabY0=0.0, tabY1=0.0, tabLines=[],
        measures=[MeasureBox(index=1, printed=None, x0=0.0, x1=200.0, width=200.0)],
        headerX0=0.0, headerX1=0.0,
    )
    stems = [
        Stem(x=float(x) + 1.0, top=63.0, bottom=160.0, thickness=2.0,
             direction="up", head_index=None)
        for x in (40, 80, 120)
    ]
    return arr, system, stems


def test_video_scale_recovers_single_band_columns_to_primary_layer() -> None:
    """m77/m79 型：单带列属于被截短的主梁，丢了会让组首音无梁（读成 quarter）。"""
    arr, system, stems = _partial_layer_pixels()

    beams = find_beams(arr, system, DEG, stems)

    assert len(beams) == 2, beams
    primary = min(beams, key=lambda beam: beam.x0)
    secondary = max(beams, key=lambda beam: beam.x0)
    assert primary.stems == (0, 1, 2) and primary.layer == 1
    assert secondary.stems == (1, 2) and secondary.layer == 2
    assert incident_counts(stems, beams) == [1, 2, 2]


def _system_with(width: int = 200, height: int = 200) -> tuple[System, list[Stem]]:
    system = System(
        id=1, page=0, y0=100.0, y1=148.0,
        staffLines=[100.0, 112.0, 124.0, 136.0, 148.0],
        tabY0=0.0, tabY1=0.0, tabLines=[],
        measures=[MeasureBox(index=1, printed=None, x0=0.0, x1=float(width),
                             width=float(width))],
        headerX0=0.0, headerX1=0.0,
    )
    stems = [
        Stem(x=41.0, top=100.0, bottom=160.0, thickness=2.0,
             direction="up", head_index=None),
        Stem(x=121.0, top=100.0, bottom=160.0, thickness=2.0,
             direction="up", head_index=None),
    ]
    return system, stems


def _slide_mark_image() -> tuple[np.ndarray, System, list[Stem]]:
    """主梁 + 高位细斜线（m64 slide）：斜线单端、背向自由端 22px、离主梁 25px。"""
    arr = np.full((200, 200), 255, dtype=np.float32)
    arr[100:107, 38:123] = 0.0
    arr[74:82, 25:46] = 0.0
    system, stems = _system_with()
    return arr, system, stems


def _second_layer_image() -> tuple[np.ndarray, System, list[Stem]]:
    """主梁 + 单端真第二层（m63 反例）：高出自由端 9px，但离主梁只有 12px。"""
    arr = np.full((200, 200), 255, dtype=np.float32)
    arr[100:107, 38:123] = 0.0
    arr[88:95, 38:113] = 0.0
    system, stems = _system_with()
    return arr, system, stems


def test_video_scale_drops_slide_mark_misread_as_second_layer() -> None:
    """m64：高位细斜线（单端、背向自由端超一个梁厚、离同 stem 主梁 >3 个梁厚）不是梁层。"""
    arr, system, stems = _slide_mark_image()

    beams = find_beams(arr, system, DEG, stems)

    assert len(beams) == 1, beams
    assert beams[0].stems == (0, 1)
    assert incident_counts(stems, beams) == [1, 1]


def test_slide_mark_filter_is_video_scale_gated() -> None:
    """class-3 尺度不让行新判据：同一批 raw beam 候选在 deg=30 原样返回。"""
    from aiaomr.score.locate.staff.beam_geometry import Segment
    from aiaomr.score.locate.staff.beam_layers import drop_decorative_single_beams

    _arr, _system, stems = _slide_mark_image()
    primary = Segment(ys=np.concatenate([np.arange(100.0, 107.0)] * 85),
                      xs=np.concatenate([np.arange(38.0, 123.0)] * 7), slope=0.0)
    slide = Segment(ys=np.concatenate([np.arange(74.0, 82.0)] * 21),
                    xs=np.concatenate([np.arange(25.0, 46.0)] * 8), slope=0.0)
    raw = [
        {"segment": primary, "stems": (0, 1), "mean_distance": 3.0},
        {"segment": slide, "stems": (0,), "mean_distance": 22.5},
    ]

    assert len(drop_decorative_single_beams(raw, stems, 7.0, DEG)) == 1
    assert drop_decorative_single_beams(raw, stems, 7.0, 30.0) == raw


def test_video_scale_keeps_true_single_stem_second_layer() -> None:
    """m63 反例：单端真第二层离主梁只有 ~12px（<3 个梁厚），必须保留。"""
    arr, system, stems = _second_layer_image()

    beams = find_beams(arr, system, DEG, stems)

    assert len(beams) == 2, beams
    assert sorted(beam.stems for beam in beams) == [(0,), (0, 1)]
    assert incident_counts(stems, beams) == [2, 1]


def test_partial_layer_recovery_is_video_scale_only() -> None:
    """class-3 尺度（deg>24）保持旧口径：单带列不并回层，主梁 x 不延伸到组首。"""
    from aiaomr.score.locate.staff.beam_geometry import Segment
    from aiaomr.score.locate.staff.beam_layers import column_stroke_layers

    arr, _system, _stems = _partial_layer_pixels()
    ys, xs = np.nonzero(arr < 128)
    segment = Segment(ys=ys.astype(np.float64), xs=xs.astype(np.float64), slope=0.0)
    line_rows: set[int] = set()

    video = column_stroke_layers(segment, 12.0, line_rows, 4.0, 9.0)
    class3 = column_stroke_layers(segment, 30.0, line_rows, 4.0, 9.0)

    assert len(video) == 2 and len(class3) == 2
    assert min(video[0][1]) <= 39.0  # 主梁并回左半段
    assert min(class3[0][1]) >= 78.0  # 旧口径：只保留层数齐全的右半段



