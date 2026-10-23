"""`locate/staff/rests.py`：休止字形候选（规格 §2.1 R-19、§2.11 SP-09）。

用真图窗格测：22 个休止字形（钩/四分/半休止）+ 2 个多小节休止条，以及 6 类负样本
（符头、符干、横梁、临时记号、谱面文字、连音弧）——后者一个都不许被认成休止。
"""

from __future__ import annotations

import json
from pathlib import Path

import numpy as np
import pytest
from PIL import Image

from aiaomr.kernel.contracts import MeasureBox, System
from aiaomr.score.locate.staff.heads import NoteHead
from aiaomr.score.locate.staff import rests as rests_module
from aiaomr.score.locate.staff.rests import RestMark, find_rests

FIXTURES = Path(__file__).resolve().parents[3] / "fixtures" / "staff" / "rests"
MANIFEST = FIXTURES / "manifest.json"


def _samples() -> list[dict]:
    return json.loads(MANIFEST.read_text(encoding="utf-8"))["samples"]


def _system(sample: dict, width: int) -> System:
    """用窗格自己的谱线位置重造 `System`；盒放宽到 20 格，免得窄窗格触发 bar 的宽条判据。"""
    deg = sample["deg"]
    lines = [float(line) for line in sample["staffLines"]]
    box_width = 20.0 * deg
    return System(
        id=1,
        page=0,
        y0=lines[0],
        y1=lines[-1],
        staffLines=lines,
        tabY0=0.0,
        tabY1=0.0,
        tabLines=[],
        measures=[MeasureBox(index=1, printed=None, x0=0.0, x1=box_width,
                             width=box_width)],
        headerX0=0.0,
        headerX1=0.0,
    )


def _run(sample: dict) -> list[RestMark]:
    window = np.asarray(Image.open(FIXTURES / sample["file"]).convert("L"))
    heads = []
    measurement = sample.get("measurement") or {}
    if measurement.get("note") == "notehead":
        # 负样本里的符头按真实流水线的输入传进来（符头候选由上层检出后才找休止）。
        left, top = sample["cropBox"][0], sample["cropBox"][1]
        heads = [NoteHead(
            x=measurement["x"] - left,
            y=measurement["y"] - top,
            width=measurement["width"],
            height=measurement["height"],
            filled=True,
            score=0.9,
        )]
    return find_rests(window, _system(sample, window.shape[1]), sample["deg"], heads)


def _positives() -> list[dict]:
    return [sample for sample in _samples() if sample["kind"] != "unknown"]


def _negatives() -> list[dict]:
    return [sample for sample in _samples() if sample["kind"] == "unknown"]


def test_fixture_totals() -> None:
    """R-19 的字形分母：钩 11、四分 8（含 3 个附点四分休止）、半休止 3、休止条 2。"""
    kinds: dict[str, int] = {}
    for sample in _samples():
        kinds[sample["kind"]] = kinds.get(sample["kind"], 0) + 1
    assert kinds["hook"] == 11
    assert kinds["squiggle"] == 8
    assert kinds["rect_sits"] == 3
    assert kinds["bar"] == 2
    assert kinds["unknown"] >= 3


@pytest.mark.parametrize("sample", _positives(), ids=lambda sample: sample["file"])
def test_real_rest_fixtures_classify(sample: dict) -> None:
    marks = _run(sample)
    assert len(marks) == 1, [(mark.kind, mark.x) for mark in marks]
    assert marks[0].kind == sample["kind"]
    if sample["kind"] == "hook":
        assert marks[0].hooks == sample["hooks"]


def test_multi_rest_bar_is_one_rest_mark() -> None:
    bars = [sample for sample in _samples() if sample["kind"] == "bar"]
    assert len(bars) == 2
    for sample in bars:
        marks = _run(sample)
        assert [mark.kind for mark in marks] == ["bar"]


def test_classifier_abstains_on_non_rest_glyphs() -> None:
    """负样本（符头/符干/横梁/临时记号/谱面文字/连音弧）一个都不许认成休止。"""
    for sample in _negatives():
        marks = _run(sample)
        assert not [mark for mark in marks if mark.kind != "unknown"], (sample["file"], marks)


def test_rest_mark_has_no_duration_semantics() -> None:
    """SP-09：`locate/` 只交字形类别与几何，不许出现时值/音高语义。"""
    assert set(RestMark.__dataclass_fields__) == {
        "x", "y", "width", "height", "kind", "hooks", "dots"
    }


@pytest.mark.parametrize(
    ("name", "value"),
    [
        ("_REST_BAND_PAD_DEG", 0.5),
        ("_REST_TAB_PAD_DEG", 1.0),
        ("_REST_H_DEG", (1.0, 3.6)),
        ("_REST_W_DEG", (0.35, 1.7)),
        ("_REST_MIN_AREA_DEG2", 0.02),
        ("_REST_MERGE_OVERLAP", 0.45),
        ("_REST_MERGE_GAP_DEG", 0.60),
        ("_REST_LINE_SNAP_DEG", 0.30),
        ("_REST_RECT_W_DEG", (0.8, 1.6)),
        ("_REST_RECT_H_DEG", (0.18, 0.60)),
        ("_REST_RECT_FILL_MIN", 0.85),
        ("_REST_RECT_ASPECT_MIN", 2.0),
        ("_REST_SQUIGGLE_H_DEG", 2.0),
        ("_REST_QUARTER_ASPECT_MIN", 1.30),
        ("_REST_HOOK_PROTRUDE", 0.30),
        ("_REST_HEAD_CLEAR_DEG", 0.70),
        ("_REST_BAR_WIDTH_RATIO", 0.50),
        ("_REST_BAR_H_DEG", 2.5),
        ("_REST_STEM_MIN_COLUMNS", 3),
        ("_REST_STEM_COLUMN_FILL", 0.80),
        ("_REST_STEM_ALIGN_PX", 0),
    ],
)
def test_constants_are_locked_to_spec_5_2(name: str, value: object) -> None:
    """§5.2 登记的固定常量必须逐字锁住，改阈值先改规格。"""
    assert getattr(rests_module, name) == value
