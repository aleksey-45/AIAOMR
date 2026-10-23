"""`locate/staff/flags.py`：符尾钩数候选（规格 §2.1 R-17、§2.11 SP-10）。

用真图裁片测：20 个八分音符的符尾（expected=1）与 20 个反例（四分音符干端、连梁干端，
expected=0），窗口里既有谱线也有横梁，用来锁住"别把谱线/梁当符尾"。
"""

from __future__ import annotations

import json
from pathlib import Path

import numpy as np
import pytest
from PIL import Image

from aiaomr.score.locate.staff import flags as flags_module
from aiaomr.score.locate.staff.flags import FlagMark, count_flag_hooks

FIXTURES = Path(__file__).resolve().parents[3] / "fixtures" / "staff" / "flags"
MANIFEST = FIXTURES / "manifest.json"


def _samples() -> list[dict]:
    return json.loads(MANIFEST.read_text(encoding="utf-8"))["samples"]


def test_fixture_manifest_has_positive_and_negative_samples() -> None:
    samples = _samples()
    assert sum(1 for sample in samples if sample["expected"] == 1) >= 8
    assert sum(1 for sample in samples if sample["expected"] == 0) >= 3
    assert any(sample["beamed"] for sample in samples)


@pytest.mark.parametrize("sample", _samples(), ids=lambda sample: sample["file"])
def test_real_flag_fixtures_classify(sample: dict) -> None:
    """真图窗口：八分音符的符尾数 = 1；四分/连梁干端 = 0（谱线与横梁不得算成符尾）。"""
    window = np.asarray(Image.open(FIXTURES / sample["file"]).convert("L"))
    hooks, _score = count_flag_hooks(
        window, sample["stemX"], sample["direction"], sample["deg"]
    )
    assert hooks == sample["expected"], sample["file"]


def test_window_without_ink_returns_none() -> None:
    """全白窗口（连符干都没有）→ (None, 0.0)：判不出，不猜。"""
    window = np.full((60, 60), 255, dtype=np.uint8)
    assert count_flag_hooks(window, 10, "up", 12.0) == (None, 0.0)


def test_flag_mark_has_no_duration_semantics() -> None:
    """SP-09：`locate/` 只交几何候选，不许出现时值/音高语义。"""
    assert set(FlagMark.__dataclass_fields__) == {"stem", "hooks", "score", "bbox"}


@pytest.mark.parametrize(
    ("name", "value"),
    [
        ("_FLAG_DX_DEG", 0.05),
        ("_FLAG_WINDOW_DEG", 1.40),
        ("_FLAG_DY_DEG", 1.80),
        ("_FLAG_MIN_AREA_DEG2", 0.06),
        ("_FLAG_MIN_WIDTH_DEG", 0.15),
        ("_FLAG_MIN_HEIGHT_DEG", 0.30),
        ("_FLAG_ROW_MERGE_DEG", 0.15),
        ("_FLAG_MAX_HOOKS", 3),
        ("_FLAG_LINE_COVERAGE", 0.70),
    ],
)
def test_constants_are_locked_to_spec_5_2(name: str, value: object) -> None:
    """§5.2 登记的固定常量必须逐字锁住，改阈值先改规格。"""
    assert getattr(flags_module, name) == value
