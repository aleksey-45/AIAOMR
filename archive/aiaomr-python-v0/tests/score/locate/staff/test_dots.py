"""`locate/staff/dots.py`：符头/休止附点候选（规格 §2.1 R-18、§2.11 SP-09）。

合成图：五条 1 px 谱线 + 手工构造的 `NoteHead` + 右侧墨点。附点只认右侧（断音点在左侧）。
真图裁片（`tests/fixtures/staff/dots/`）：标定组 = S05 bars 37–39，留出组 = S01 bars 5–9 +
S09 bars 67/70/85；结构墨迹（stems/beams/flags）跟着裁片一起进来做左邻校验。
"""

from __future__ import annotations

import json
from pathlib import Path

import numpy as np
import pytest
from PIL import Image

from aiaomr.kernel.contracts import MeasureBox, System
from aiaomr.score.locate.staff import dots as dots_module
from aiaomr.score.locate.staff.beams import Beam
from aiaomr.score.locate.staff.dots import find_dots
from aiaomr.score.locate.staff.flags import FlagMark
from aiaomr.score.locate.staff.heads import NoteHead
from aiaomr.score.locate.staff.rests import RestMark
from aiaomr.score.locate.staff.stems import Stem
from tests.fixtures.pages import staff_page, staff_system

DOT_FIXTURES = Path(__file__).resolve().parents[3] / "fixtures" / "staff" / "dots"

DEG = 12.0
LINES = [100.0, 112.0, 124.0, 136.0, 148.0]
BOXES = ((80.0, 220.0), (220.0, 360.0), (360.0, 500.0))


def _page(width: int = 520, height: int = 300) -> np.ndarray:
    return staff_page(width, height, lines=LINES)


def _system():
    return staff_system(lines=LINES, boxes=BOXES)


def _head(x: float = 200.0, y: float = 160.0) -> NoteHead:
    return NoteHead(x=x, y=y, width=1.0 * DEG, height=0.95 * DEG, filled=True, score=0.9)


def _dot(arr: np.ndarray, x: int, y: int, size: int = 5) -> None:
    """画一个附点墨块。真图附点边长约 0.35–0.42 格（deg=35.5 时 14–15 px），
    这里按 DEG=12 的等比尺码画 5 px（0.42 格），形状窄带才与真图一致。"""
    arr[y : y + size, x : x + size] = 0


def _draw_head(arr: np.ndarray, x: float, y: float, width: float, height: float) -> None:
    """把符头墨迹画到图上（左邻校验要能在符头 bbox 里抓到墨迹）。"""
    left = int(round(x - width / 2.0))
    right = int(round(x + width / 2.0))
    top = int(round(y - height / 2.0))
    bottom = int(round(y + height / 2.0))
    arr[top:bottom, left:right] = 0


def test_dot_right_of_head_is_detected() -> None:
    """符头右边缘外约 0.7 格画一个 5×5 墨点 → 该符头 count=1。"""
    arr = _page()
    _draw_head(arr, 200.0, 160.0, 1.0 * DEG, 0.95 * DEG)
    _dot(arr, 218, 158)  # 头中心 200、右缘 206；点中心 220 → 距右缘 1.17 格
    marks = find_dots(arr, _system(), DEG, [_head()])
    assert len(marks) == 1
    assert (marks[0].anchor, marks[0].anchor_index, marks[0].count) == ("head", 0, 1)


@pytest.mark.parametrize(
    ("name", "value"),
    [
        ("_DOT_DX_DEG", (0.08, 1.30)),
        ("_DOT_DY_DEG", 0.55),
        ("_DOT_MIN_AREA_DEG2", 0.005),
        ("_DOT_MAX_AREA_DEG2", 0.30),
        ("_DOT_MAX_SIDE_DEG", 0.50),
        ("_DOT_MIN_SIDE_DEG", 0.25),
        ("_DOT_ASPECT", (0.5, 2.0)),
        ("_DOT_FLAG_CLEAR_DEG", 0.12),
        ("_DOT_LINE_ROW_PAD_PX", 1),
        ("_DOT_FILL_MIN", 0.50),
    ],
)
def test_constants_are_locked_to_spec_5_2(name: str, value: object) -> None:
    """§5.2 登记的固定常量必须逐字锁住，改阈值先改规格。"""
    assert getattr(dots_module, name) == value


# ---- 真图裁片回归（标定 = S05 bars 37–39；留出 = S01 bars 5–9 + S09 bars 67/70/85）----


def _dot_cases() -> list[dict]:
    data = json.loads((DOT_FIXTURES / "cases.json").read_text(encoding="utf-8"))
    return [{**case, "degGlobal": data["deg"]} for case in data["cases"]]


def _system_from_case(case: dict) -> System:
    return System(
        id=1,
        page=case["page"],
        y0=case["y0"],
        y1=case["y1"],
        staffLines=list(case["staffLines"]),
        tabY0=case["tabY0"],
        tabY1=case["tabY1"],
        tabLines=list(case["tabLines"]),
        measures=[MeasureBox(index=box["index"], printed=None, x0=box["x0"],
                             x1=box["x1"], width=box["x1"] - box["x0"])
                  for box in case["measures"]],
        headerX0=case["headerX0"],
        headerX1=case["headerX1"],
    )


def _dot_count_map(case: dict) -> list[int]:
    arr = np.asarray(Image.open(DOT_FIXTURES / case["image"]).convert("L"), dtype=np.float32)
    heads = [NoteHead(x=h["x"], y=h["y"], width=h["width"], height=h["height"],
                      filled=h["filled"], score=h["score"]) for h in case["heads"]]
    rests = [RestMark(x=r["x"], y=r["y"], width=r["width"], height=r["height"],
                      kind=r["kind"], hooks=r["hooks"]) for r in case["rests"]]
    stems = [Stem(x=s["x"], top=s["top"], bottom=s["bottom"], thickness=s["thickness"],
                  direction=s["direction"], head_indices=tuple(s["headIndices"]))
             for s in case["stems"]]
    beams = [Beam(x0=b["x0"], x1=b["x1"], top=b["top"], bottom=b["bottom"],
                  layer=1, stems=tuple(b["stems"])) for b in case["beams"]]
    flags = [FlagMark(stem=f["stem"], hooks=f["hooks"], score=1.0,
                      bbox=tuple(f["bbox"])) for f in case["flags"]]
    marks = find_dots(arr, _system_from_case(case), case["degGlobal"], heads, rests,
                      stems, beams, flags)
    counts = [0] * len(heads)
    for mark in marks:
        if mark.anchor == "head":
            counts[mark.anchor_index] += mark.count
    return counts


@pytest.mark.parametrize("case", _dot_cases(), ids=lambda case: case["name"])
def test_real_dot_crops_count_expected_dots(case: dict) -> None:
    """真图裁片：每个头判出的附点数 == 人工标注（标定组/留出组一起跑）。"""
    expected = [int(head["expectedDots"]) for head in case["heads"]]
    actual = _dot_count_map(case)
    assert actual == expected, (case["name"], case["group"], actual, expected)


