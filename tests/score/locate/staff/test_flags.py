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

from aiaomr.kernel.contracts import MeasureBox, System
from aiaomr.score.locate.staff import flags as flags_module
from aiaomr.score.locate.staff.beams import Beam
from aiaomr.score.locate.staff.flags import FlagMark, count_flag_hooks, find_flags
from aiaomr.score.locate.staff.stems import Stem

FIXTURES = Path(__file__).resolve().parents[3] / "fixtures" / "staff" / "flags"
MANIFEST = FIXTURES / "manifest.json"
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
        ("_FLAG_STEM_MARGIN_DEG", 0.30),
    ],
)
def test_constants_are_locked_to_spec_5_2(name: str, value: object) -> None:
    """§5.2 登记的固定常量必须逐字锁住，改阈值先改规格。"""
    assert getattr(flags_module, name) == value
