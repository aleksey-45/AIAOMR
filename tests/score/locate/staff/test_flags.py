"""`locate/staff/flags.py`：符尾钩数候选（规格 §2.1 R-17、§2.11 SP-10）。

三组样本分开锁：
- NIGHT DANCER 真图裁片：20 个八分音符（expected=1）+ 20 个反例（四分/连梁干端，expected=0），
  窗口里既有谱线也有横梁，锁"别把谱线/梁当符尾"；
- GP8（gallery）真图裁片：标定组 S02 bars 5-6（八分=1 钩、十六分=2 钩），留出组 S02 bars 7-9
  （三十二分=3 钩、附点八分=1 钩、附点十六分=2 钩）——留出组不参与任何阈值选择；
- 合成字形：GP8 风格"叠起来的波浪笔画"（行方向同时压中多段）要能数出 2/3 钩。
"""

from __future__ import annotations

import json
from pathlib import Path

import numpy as np
import pytest
from PIL import Image

from aiaomr.kernel.contracts import MeasureBox, System
from aiaomr.score.locate.staff import flags as flags_module
from aiaomr.score.locate.staff.beams import Beam
from aiaomr.score.locate.staff.flags import FlagMark, count_flag_hooks, find_flags
from aiaomr.score.locate.staff.stems import Stem

FIXTURES = Path(__file__).resolve().parents[3] / "fixtures" / "staff" / "flags"
MANIFEST = FIXTURES / "manifest.json"
GP8_FIXTURES = FIXTURES / "gp8"
GP8_MANIFEST = GP8_FIXTURES / "manifest.json"
DEG = 12.0
LINES = [100.0, 112.0, 124.0, 136.0, 148.0]


def _synthetic_page() -> np.ndarray:
    arr = np.full((120, 200), 255, dtype=np.uint8)
    arr[20:80, 50:52] = 0        # 符干
    arr[22:41, 56:59] = 0        # 自由端右侧的符尾钩
    return arr


def _synthetic_system() -> System:
    return System(
        id=1, page=0, y0=100.0, y1=148.0, staffLines=list(LINES),
        tabY0=0.0, tabY1=0.0, tabLines=[],
        measures=[MeasureBox(index=1, printed=None, x0=0.0, x1=200.0, width=200.0)],
        headerX0=0.0, headerX1=0.0,
    )


def _synthetic_stem() -> Stem:
    return Stem(x=50.0, top=20.0, bottom=80.0, thickness=2.0, direction="up", head_index=0)


def _samples() -> list[dict]:
    return json.loads(MANIFEST.read_text(encoding="utf-8"))["samples"]


def test_fixture_manifest_has_positive_and_negative_samples() -> None:
    samples = _samples()
    assert sum(1 for sample in samples if sample["expected"] == 1) == 20
    assert sum(1 for sample in samples if sample["expected"] == 0) == 20
    assert any(sample["beamed"] for sample in samples)


def test_flag_mark_records_ink_bbox() -> None:
    """FlagMark 除搜索窗外还须记**符尾墨迹**外接框，供 R-18 排除被误当附点的符尾端头。"""
    marks = find_flags(_synthetic_page(), _synthetic_system(), DEG, [_synthetic_stem()], [])
    assert len(marks) == 1
    flag = marks[0]
    assert flag.ink_bbox is not None
    x0, y0, x1, y1 = flag.ink_bbox
    assert 54 <= x0 <= 57 and 20 <= y0 <= 23, flag.ink_bbox
    assert 56 <= x1 <= 60 and 38 <= y1 <= 42, flag.ink_bbox
    assert flag.bbox[0] <= x0 and x1 <= flag.bbox[2]
    assert flag.bbox[1] <= y0 and y1 <= flag.bbox[3]


@pytest.mark.parametrize("sample", _samples(), ids=lambda sample: sample["file"])
def test_real_flag_fixtures_classify(sample: dict) -> None:
    """真图窗口：八分音符的符尾数 = 1；四分/连梁干端 = 0（谱线与横梁不得算成符尾）。"""
    window = np.asarray(Image.open(FIXTURES / sample["file"]).convert("L"))
    hooks, _score = count_flag_hooks(
        window, sample["stemX"], sample["direction"], sample["deg"]
    )
    assert hooks == sample["expected"], sample["file"]


def test_tiny_square_blob_is_not_a_flag() -> None:
    """自由端旁的 5×5 px 小方点（0.42 格高）不是符尾钩（gallery bar38 的假钩）。"""
    arr = np.full((120, 200), 255, dtype=np.uint8)
    arr[20:80, 50:52] = 0      # 符干
    arr[22:27, 54:59] = 0      # 自由端右侧 5×5 方点
    window = arr[10:90, 46:70]
    hooks, _score = count_flag_hooks(window, 50 - 46, "up", DEG)
    assert hooks == 0


def test_window_without_ink_returns_none() -> None:
    """全白窗口（连符干都没有）→ (None, 0.0)：判不出，不猜。"""
    window = np.full((60, 60), 255, dtype=np.uint8)
    assert count_flag_hooks(window, 10, "up", 12.0) == (None, 0.0)


def _gp8_samples(group: str) -> list[dict]:
    samples = json.loads(GP8_MANIFEST.read_text(encoding="utf-8"))["samples"]
    return [sample for sample in samples if sample["group"] == group]


@pytest.mark.parametrize(
    "sample", _gp8_samples("calibration"), ids=lambda sample: sample["file"]
)
def test_gp8_calibration_flag_crops_count_hooks(sample: dict) -> None:
    """标定组（S02 bars 5-6）：GP8 的八分=1 钩、十六分=2 钩都要数对。"""
    window = np.asarray(Image.open(GP8_FIXTURES / sample["file"]).convert("L"))
    hooks, _score = count_flag_hooks(
        window, sample["stemX"], sample["direction"], sample["deg"]
    )
    assert hooks == sample["expected"], sample["file"]


@pytest.mark.parametrize(
    "sample", _gp8_samples("holdout"), ids=lambda sample: sample["file"]
)
def test_gp8_holdout_flag_crops_count_hooks(sample: dict) -> None:
    """留出组（S02 bars 7-9，不参与阈值选择）：32 分=3 钩、附点八分=1、附点十六分=2。"""
    window = np.asarray(Image.open(GP8_FIXTURES / sample["file"]).convert("L"))
    hooks, _score = count_flag_hooks(
        window, sample["stemX"], sample["direction"], sample["deg"]
    )
    assert hooks == sample["expected"], sample["file"]


def _stacked_stroke_region(hooks: int) -> np.ndarray:
    """GP8 风格的多钩旗区：左边一条连续竖笔画，右边逐层多露出几条粗笔画。

    相邻笔画之间只留 2 列白缝，逐层之间用一条横向"连接画"连通（真图里各笔画在符干侧
    是连在一起的一团墨迹，所以这里是同一个连通块）。行方向在第 k 层会同时压中 k+1 段。
    """
    region = np.zeros((10 * hooks, 20), dtype=bool)
    region[:, 2:7] = True  # 左侧连续竖笔画
    for band in range(hooks):
        y0 = 10 * band
        for column in range(1, band + 1):
            x0 = 2 + 7 * column
            region[y0 : y0 + 10, x0 : x0 + 4] = True
        if band:
            region[y0, 2 : 2 + 7 * band + 4] = True  # 与上层连通
    return region


@pytest.mark.parametrize("hooks", [2, 3])
def test_gp8_style_stacked_strokes_count_multiple_hooks(hooks: int) -> None:
    """GP8 风格（钩在行方向重叠、行分组并成一段）的 2/3 钩要按笔画层数数出来。"""
    region = _stacked_stroke_region(hooks)
    staff_region = np.zeros_like(region)
    assert flags_module._structural_hooks(region, staff_region, DEG, "up") == hooks


def test_stroke_thresholds_are_deg_based_not_pixels() -> None:
    """R-03：笔画噪声阈值以格表达，随 deg 缩放（同一字形放大 2 倍仍数对钩数）。"""
    # deg=35.5（gallery/ND 的 600dpi）行为与旧像素口径一致：2 行 / 3 列。
    assert flags_module._stroke_min_rows(35.5) == 2
    assert flags_module._stroke_support_cols(35.5) == 3
    # 低分辨率时阈值跟着变小（至少 1），不允许固定像素。
    assert flags_module._stroke_min_rows(17.75) == 1
    assert flags_module._stroke_support_cols(17.75) == 2
    # 高分辨率时阈值跟着变大，而不是固定 2/3。
    assert flags_module._stroke_min_rows(71.0) == 4

    for hooks in (2, 3):
        small = _stacked_stroke_region(hooks)
        large = np.kron(small.astype(np.uint8), np.ones((2, 2), np.uint8)).astype(bool)
        staff_small = np.zeros_like(small)
        staff_large = np.zeros_like(large)
        assert flags_module._structural_hooks(small, staff_small, DEG, "up") == hooks
        assert flags_module._structural_hooks(large, staff_large, DEG * 2, "up") == hooks


def test_find_flags_skips_stems_with_beam_incidence() -> None:
    """有横梁入射的符干不数符尾（SP-10 的"有梁不数尾"；替换语料里那条恒真断言）。"""
    arr = _synthetic_page()
    stem = _synthetic_stem()
    marks = find_flags(arr, _synthetic_system(), DEG, [stem], [])
    assert [(mark.stem, mark.hooks) for mark in marks] == [(0, 1)]
    beam = Beam(x0=40.0, x1=60.0, top=20.0, bottom=30.0, layer=1, stems=(0,))
    assert find_flags(arr, _synthetic_system(), DEG, [stem], [beam]) == []


def test_flag_mark_has_no_duration_semantics() -> None:
    """SP-09：`locate/` 只交几何候选，不许出现时值/音高语义。"""
    assert set(FlagMark.__dataclass_fields__) == {"stem", "hooks", "score", "bbox", "ink_bbox"}


@pytest.mark.parametrize(
    ("name", "value"),
    [
        ("_FLAG_DX_DEG", 0.05),
        ("_FLAG_WINDOW_DEG", 1.40),
        ("_FLAG_DY_DEG", 1.80),
        ("_FLAG_MIN_AREA_DEG2", 0.06),
        ("_FLAG_MIN_WIDTH_DEG", 0.15),
        ("_FLAG_MIN_HEIGHT_DEG", 0.50),
        ("_FLAG_ROW_MERGE_DEG", 0.15),
        ("_FLAG_MAX_HOOKS", 3),
        ("_FLAG_STEM_MARGIN_DEG", 0.30),
        ("_FLAG_FLAG_SIDE_RATIO", 0.90),
        ("_FLAG_STROKE_MIN_ROWS_DEG", 0.056),
        ("_FLAG_STROKE_SUPPORT_COLS_DEG", 0.085),
    ],
)
def test_constants_are_locked_to_spec_5_2(name: str, value: object) -> None:
    """§5.2 登记的固定常量必须逐字锁住，改阈值先改规格。"""
    assert getattr(flags_module, name) == value
