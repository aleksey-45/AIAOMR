"""`locate/staff/rests.py`：休止字形候选（规格 §2.1 R-19、§2.11 SP-09）。

用真图窗格测：22 个休止字形（钩/四分/半休止）+ 2 个多小节休止条，以及 6 类负样本
（符头、符干、横梁、临时记号、谱面文字、连音弧）——后者不许产生休止候选。
休止候选先于符头生成（rest-first）：`find_rests` 只做候选生成与字形分类，不接收符头/
符干/横梁；冲突裁决在 `settle_rests`（bar 保留、rect 结构否决、squiggle/hook 符头否决、
unknown 两者都做）。
另有合成图测"像休止但认不出 → unknown""贴梁的短矩形片 → 不是半休止"两条上下文判据。
"""

from __future__ import annotations

import json
from pathlib import Path

import numpy as np
import pytest
from PIL import Image

from aiaomr.kernel.contracts import MeasureBox, System
from aiaomr.score.locate.staff import rests as rests_module
from aiaomr.score.locate.staff.rests import RestMark, find_rests

FIXTURES = Path(__file__).resolve().parents[3] / "fixtures" / "staff" / "rests"
MANIFEST = FIXTURES / "manifest.json"
DEG = 12.0
LINES = [100.0, 112.0, 124.0, 136.0, 148.0]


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
    return find_rests(window, _system(sample, window.shape[1]), sample["deg"])


def _positives() -> list[dict]:
    return [sample for sample in _samples() if sample["kind"] != "unknown"]


@pytest.mark.parametrize("sample", _positives(), ids=lambda sample: sample["file"])
def test_real_rest_fixtures_classify(sample: dict) -> None:
    marks = _run(sample)
    assert len(marks) == 1, [(mark.kind, mark.x) for mark in marks]
    assert marks[0].kind == sample["kind"]
    if sample["kind"] == "hook":
        assert marks[0].hooks == sample["hooks"]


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
        ("_REST_RECT_FILL_MIN", 0.82),
        ("_REST_RECT_ASPECT_MIN", 1.8),
        ("_REST_UNKNOWN_MIN_W_DEG", 0.60),
        ("_REST_SQUIGGLE_H_DEG", 2.0),
        ("_REST_QUARTER_ASPECT_MIN", 1.30),
        ("_REST_HOOK_PROTRUDE", 0.30),
        ("_REST_HEAD_CLEAR_DEG", 0.70),
        ("_REST_BAR_WIDTH_RATIO", 0.50),
        ("_REST_BAR_H_DEG", 2.5),
        ("_REST_STEM_MIN_COLUMNS", 3),
        ("_REST_STEM_COLUMN_FILL", 0.80),
        ("_REST_STEM_ALIGN_PX", 0),
        ("_REST_STRUCTURE_CLEAR_DEG", 0.30),
        ("_REST_INSIDE_PAD_DEG", 0.30),
        ("_REST_HOOK_ROW_GAP_PX", 2),
        ("_REST_LINE_ROW_PAD_PX", 1),
        ("_REST_SLASH_ANGLE_DEG", (30.0, 75.0)),
        ("_REST_SLASH_STRAIGHT_DEG", 0.12),
        ("_REST_SLASH_MIN_LEN_DEG", 0.9),
        ("_REST_SIXTEENTH_H_DEG", (2.1, 2.9)),
        ("_REST_SIXTEENTH_W_DEG", (0.85, 1.55)),
        ("_REST_SIXTEENTH_FILL_MAX", 0.45),
        ("_REST_BULB_MIN_AREA_PX", 8),
        ("_REST_BULB_MAX_AREA_PX", 90),
        ("_REST_BULB_ASPECT_MAX", 1.8),
    ],
)
def test_constants_are_locked_to_spec_5_2(name: str, value: object) -> None:
    """§5.2 登记的固定常量必须逐字锁住，改阈值先改规格。"""
    assert getattr(rests_module, name) == value


def _glyph(x0: int, x1: int, y0: int, y1: int):
    from aiaomr.score.locate.staff.rest_types import Glyph

    xs, ys = np.meshgrid(np.arange(x0, x1 + 1), np.arange(y0, y1 + 1))
    return Glyph(ys=ys.ravel().astype(float), xs=xs.ravel().astype(float))


def test_video_scale_merges_small_x_overlap_fragments() -> None:
    """class-5 视频尺度：抗锯齿让"点+斜钩"只有 ~30% x 重叠，仍应合并；class-3 不改。"""
    first = _glyph(10, 29, 10, 29)
    second = _glyph(24, 43, 28, 47)
    assert len(rests_module._merge_fragments([first, second], 17.0)) == 1
    assert len(rests_module._merge_fragments([first, second], 35.5)) == 2


def _sixteenth_glyph(scale: float):
    """画一个"两个圆点 + 斜干"的 16 分休止字形（视频尺度 deg≈12，`scale` 用来放大到 class-3）。"""
    from aiaomr.score.locate.staff.rest_types import Glyph

    ys: list[int] = []
    xs: list[int] = []
    bulb = max(3, int(round(5 * scale)))
    left = 2
    for top in (int(round(4 * scale)), int(round(14 * scale))):
        for y in range(top, top + bulb):
            for x in range(left, left + bulb):
                ys.append(y)
                xs.append(x)
    height = int(round(30 * scale))
    x_start = int(round(12 * scale))
    for y in range(int(round(2 * scale)), height - 2):
        offset = (y - int(round(2 * scale))) // max(1, int(round(5 * scale)))
        x = x_start - offset
        for x_delta in (0, 1):
            ys.append(y)
            xs.append(x + x_delta)
    return Glyph(ys=np.array(ys, dtype=float), xs=np.array(xs, dtype=float))


def test_video_scale_sixteenth_rest_has_two_bulbs() -> None:
    """视频尺度（deg≈12）：两个圆点 + 斜干 = 16 分休止（hook 2 → rhythm 读成 16th）。"""
    kind, hooks = rests_module._classify(_sixteenth_glyph(1.0), LINES, 12.0)
    assert (kind, hooks) == ("hook", 2)


def test_class3_scale_sixteenth_shape_stays_quarter() -> None:
    """class-3（deg≈35.5）不进入 16 分休止分支：同样形状仍按旧口径读 squiggle。"""
    kind, hooks = rests_module._classify(_sixteenth_glyph(35.5 / 12.0), LINES, 35.5)
    assert kind == "squiggle"


