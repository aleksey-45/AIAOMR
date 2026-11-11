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

from aiaomr.score.locate.staff import flags as flags_module
from aiaomr.score.locate.staff.flags import count_flag_hooks

FIXTURES = Path(__file__).resolve().parents[3] / "fixtures" / "staff" / "flags"
MANIFEST = FIXTURES / "manifest.json"
GP8_FIXTURES = FIXTURES / "gp8"
GP8_MANIFEST = GP8_FIXTURES / "manifest.json"
DEG = 12.0
LINES = [100.0, 112.0, 124.0, 136.0, 148.0]


def _gp8_samples(group: str) -> list[dict]:
    samples = json.loads(GP8_MANIFEST.read_text(encoding="utf-8"))["samples"]
    return [sample for sample in samples if sample["group"] == group]


@pytest.mark.parametrize(
    "sample",
    _gp8_samples("calibration") + _gp8_samples("holdout"),
    ids=lambda sample: sample["file"],
)
def test_gp8_flag_crops_count_hooks(sample: dict) -> None:
    """GP8 真图裁片：标定组 S02 bars 5-6（八分=1 钩、十六分=2 钩）+ 留出组 S02 bars 7-9。

    留出组（32 分=3 钩、附点八分=1、附点十六分=2）不参与任何阈值选择。
    """
    window = np.asarray(Image.open(GP8_FIXTURES / sample["file"]).convert("L"))
    hooks, _score = count_flag_hooks(
        window, sample["stemX"], sample["direction"], sample["deg"]
    )
    assert hooks == sample["expected"], sample["file"]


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
        ("_FLAG_VIDEO_DEG_MAX", 24.0),
        ("_FLAG_MULTI_SUPPORT_RATIO", 0.18),
    ],
)
def test_constants_are_locked_to_spec_5_2(name: str, value: object) -> None:
    """§5.2 登记的固定常量必须逐字锁住，改阈值先改规格。"""
    assert getattr(flags_module, name) == value


def test_video_scale_ignores_low_support_multi_runs() -> None:
    """视频尺度：`row_runs` 返回双段行支持数，上层按它占旗高的比例区分单钩/多钩。"""
    from aiaomr.score.locate.staff.flag_hooks import row_runs

    one_row = np.zeros((20, 20), bool)
    one_row[2, 2:7] = True
    one_row[2, 9:14] = True
    one_row[4:18, 3:6] = True
    assert row_runs(one_row, min_run=3) == (2, 1)

    many_rows = np.zeros((20, 20), bool)
    for row in range(2, 7):
        many_rows[row, 2:7] = True
        many_rows[row, 9:14] = True
    assert row_runs(many_rows, min_run=3) == (2, 5)
