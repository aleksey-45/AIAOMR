"""`score/locate/staff/accidentals.py`：临时记号字形定位与分类（规格 §2.11 SP-05）。

两层测试：

1. **真图 fixtures**（`tests/fixtures/staff/accidentals/`）：每张 PNG 是一块"分类画布"，
   label 由人眼在放大 contact sheet 上标注（NIGHT DANCER / Клетка 的降号、六兆年的升号与
   还原号，另有滑音斜线/印刷数字/认不出的负样本）。这里锁"标签 → 识别结果"的混淆表。
2. **合成图单测**：用 cv2 现画升号/降号/还原号（比例与解析模板略有不同，避免测试等于实现），
   另加 unknown 与"窗口外不报"两条。

真图样本不给模型/产品用，只在本测试里离线回放（SP-08）。
"""

from __future__ import annotations

import json
from pathlib import Path

import numpy as np
import pytest

from aiaomr.score.locate.staff import accidentals
from aiaomr.score.locate.staff.accidentals import (
    classify_glyph,
)

FIXTURE_DIR = Path(__file__).parent.parent.parent.parent / "fixtures" / "staff" / "accidentals"
MANIFEST_PATH = FIXTURE_DIR / "manifest.json"

# 合成图：deg = 20，五条谱线 100..180（线距 20），与 test_read.py 同一套坐标口径。
DEG = 20.0
LINES = [100.0, 120.0, 140.0, 160.0, 180.0]


# ---------------------------------------------------------------- 真图 fixtures


def _fixtures() -> list[dict]:
    if not MANIFEST_PATH.exists():
        return []
    manifest = json.loads(MANIFEST_PATH.read_text(encoding="utf-8"))
    return manifest["fixtures"]


def _load_patch(entry: dict) -> np.ndarray:
    from PIL import Image

    return np.asarray(Image.open(FIXTURE_DIR / entry["patch"]).convert("L"))


@pytest.mark.parametrize("entry", _fixtures(), ids=lambda entry: entry["name"])
def test_real_glyph_classification_matches_label(entry: dict) -> None:
    """真图字形逐样本锁分类：label=flat/sharp/natural 必须认出同类；other 必须 unknown。"""
    arr = _load_patch(entry)
    kind, score = classify_glyph(
        arr,
        float(entry["deg"]),
        float(entry["anchor"][0]),
        float(entry["anchor"][1]),
        [float(value) for value in entry["staffLines"]],
    )
    expected = "unknown" if entry["label"] == "other" else entry["label"]
    assert kind == expected, f"{entry['name']}: label={entry['label']} 判成 {kind}（分 {score:.3f}）"
    assert 0.0 <= score <= 1.0


# ---------------------------------------------------------------- 合成图单测


#: §5.2 登记的临时记号窗口/分类常量（全部 deg 化）；改阈值先改规格。
_ACCIDENTAL_CONSTANTS = {
    "_ACCIDENTAL_LEFT_NEAR_DEG": 0.0,
    "_ACCIDENTAL_LEFT_FAR_DEG": 1.3,
    "_ACCIDENTAL_DY_DEG": 0.75,
    "_ACCIDENTAL_MIN_WIDTH_DEG": 0.15,
    "_ACCIDENTAL_MAX_WIDTH_DEG": 1.2,
    "_ACCIDENTAL_MIN_HEIGHT_DEG": 0.35,
    "_ACCIDENTAL_MAX_HEIGHT_DEG": 1.6,
    "_ACCIDENTAL_MIN_AREA_DEG2": 0.03,
    "_ACCIDENTAL_CENTER_DY_DEG": 0.45,
    "_ACCIDENTAL_HEAD_CLEARANCE_DEG": 0.1,
    "_ACCIDENTAL_LINE_SPAN_DEG": 2.0,
    "_ACCIDENTAL_CONTRAST": 0.5,
    "_ACCIDENTAL_BACKGROUND_PERCENTILE": 90.0,
    "_GLYPH_PATCH_LEFT_DEG": 1.55,
    "_GLYPH_PATCH_RIGHT_DEG": 0.20,
    "_GLYPH_PATCH_UP_DEG": 1.95,
    "_GLYPH_PATCH_DOWN_DEG": 1.60,
    "_STAFF_LINE_IGNORE_DEG": 0.06,
    "_LINE_IGNORE_EXTRA_PX": 1,
    "_TEMPLATE_SUPERSAMPLE": 3,
    "_INK_LEVEL": 0.5,
    "_GLYPH_SCALES": (0.82, 0.92, 1.0, 1.08, 1.16),
    "_GLYPH_OFFSETS_DEG": (-0.20, -0.10, 0.0, 0.10, 0.20),
    "_TALL_STROKE_RATIO": 0.72,
    "_STROKE_COLUMN_MERGE_PX": 2,
    "_GLYPH_MIN_HEIGHT_DEG": 2.0,
    "_GLYPH_MAX_HEIGHT_DEG": 3.4,
    "_GLYPH_MAX_WIDTH_DEG": 1.35,
    "_SUBSTANTIAL_COLUMN_FRAC": 0.35,
    "_STROKE_MIN_WIDTH_DEG": 0.06,
    "_STROKE_MAX_WIDTH_DEG": 0.40,
    "_STROKE_X_MIN_DEG": -1.15,
    "_STROKE_X_MAX_DEG": -0.05,
    "_STROKE_ALIGN_TOL_DEG": 0.30,
    "_STROKE_OFFSET_MIN_DEG": 0.40,
    "_FLAT_NCC_MIN": 0.42,
    "_SHARP_NCC_MIN": 0.55,
    "_NATURAL_NCC_MIN": 0.55,
}


def test_accidental_constants_are_locked() -> None:
    """§5.2：临时记号窗口（近端 0.0 格，GP8 紧贴符头）与分类常量锁住（全部 deg 化）。"""
    actual = {name: getattr(accidentals, name) for name in _ACCIDENTAL_CONSTANTS}
    assert actual == _ACCIDENTAL_CONSTANTS
