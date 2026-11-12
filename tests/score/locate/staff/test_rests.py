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


def _natural_sign(scale: float):
    from aiaomr.score.locate.staff.rest_types import Glyph

    ys: list[int] = []
    xs: list[int] = []
    width = int(round(9 * scale))
    height = int(round(33 * scale))
    stroke = max(1, int(round(2 * scale)))
    for x in (int(round(2 * scale)), width - int(round(2 * scale)) - stroke + 1):
        for y in range(int(round(2 * scale)), height - int(round(2 * scale))):
            for delta in range(stroke):
                ys.append(y)
                xs.append(x + delta)
    for y in (int(round(11 * scale)), int(round(20 * scale))):
        for delta in range(stroke):
            for x in range(int(round(2 * scale)), width - int(round(2 * scale))):
                ys.append(y + delta)
                xs.append(x)
    return Glyph(ys=np.array(ys, dtype=float), xs=np.array(xs, dtype=float))


def test_video_quarter_rest_excludes_natural_sign() -> None:
    """视频尺度：♮ 形状（窄、矮、填充高）不再当四分休止；class-3 仍走旧口径。"""
    assert rests_module._classify(_natural_sign(1.0), LINES, 12.0) == (None, None)
    assert rests_module._classify(_natural_sign(35.5 / 12.0), LINES, 35.5)[0] == "squiggle"


def _video_beam_rest_page() -> np.ndarray:
    """视频尺度：16 分休止（两圆点+斜干）与横梁粘连成一块；圆点避开谱线行。"""
    from tests.fixtures.pages import paint_block, staff_page

    arr = staff_page(520, 300, lines=LINES)
    paint_block(arr, 200, 96, 331, 103)    # 主梁（把休止并进同一连通块）
    paint_block(arr, 234, 103, 237, 116)   # 抗锯齿连接（宽 3 px，腐蚀后断开）
    paint_block(arr, 232, 116, 240, 123)   # 上圆点（7×8，腐蚀后 5×6 存活）
    paint_block(arr, 228, 127, 236, 134)   # 下圆点（7×8，避开谱线 124/136）
    for y in range(133, 146):              # 斜干（4 px 宽，腐蚀后消失）
        x = 232 - (y - 133) // 4
        arr[y, x:x + 4] = 0
    return arr


def test_video_bulb_pair_finds_rest_merged_with_beam() -> None:
    """16 分休止与梁粘成大连通块时，靠"两个圆点"补检出来（hook/2 → rhythm 读 16th）。"""
    from aiaomr.score.locate.staff.rests import find_rests
    from tests.fixtures.pages import staff_system

    marks = find_rests(_video_beam_rest_page(),
                       staff_system(lines=LINES, boxes=((80.0, 500.0),)), DEG)
    sixteenth = [mark for mark in marks if mark.kind == "hook" and mark.hooks == 2]
    assert len(sixteenth) == 1
    assert abs(sixteenth[0].x - 228) <= 3


def test_video_bulb_pair_gated_off_for_class3() -> None:
    """class-3（deg≈35.5）不进入圆点补检：同样合成图不产生 hook/2 候选。"""
    from aiaomr.score.locate.staff.rests import find_rests
    from tests.fixtures.pages import staff_system

    marks = find_rests(_video_beam_rest_page(),
                       staff_system(lines=LINES, boxes=((80.0, 500.0),)), 35.5)
    assert not [mark for mark in marks if mark.kind == "hook" and mark.hooks == 2]


_EIGHTH_REST_ROWS = [
    (4, 4), (2, 14), (1, 14), (0, 14), (0, 14), (0, 14), (1, 13), (1, 13),
    (3, 13), None, None, None,
    (9, 12), (8, 11), (8, 11), (8, 11), (7, 11), (7, 10), (7, 10), (6, 10),
    (6, 9), (6, 9), (5, 9), (5, 9),
]


def _swm_eighth_rest(scale: float):
    """SWM 实测八分休止（24×15 px @deg14.75）逐行 left/right 剖面，按 scale 缩放。"""
    from aiaomr.score.locate.staff.rest_types import Glyph

    ys: list[int] = []
    xs: list[int] = []
    for row, edges in enumerate(_EIGHTH_REST_ROWS):
        if edges is None:
            continue
        top = int(round(row * scale))
        bottom = max(top + 1, int(round((row + 1) * scale)))
        left = int(round(edges[0] * scale))
        right = int(round(edges[1] * scale))
        for y in range(top, bottom):
            for x in range(left, right + 1):
                ys.append(y)
                xs.append(x)
    return Glyph(ys=np.array(ys, dtype=float), xs=np.array(xs, dtype=float))


def test_video_eighth_rest_recovers_by_shape() -> None:
    """视频尺度：左凸被抗锯齿压到 0.28 格的八分休止按字形带回收成 hook/1；class-3 旧口径不变。"""
    assert rests_module._classify(_swm_eighth_rest(1.0), LINES, 14.75) == ("hook", 1)
    # class-3（deg≈35.5）不走字形带回收；同一比例字形靠旧钩数判据仍判 hook/1（与基线一致）。
    assert rests_module._classify(
        _swm_eighth_rest(35.5 / 14.75), LINES, 35.5) == ("hook", 1)


_S_QUARTER_ROWS = [
    (1, 3), (1, 4), (1, 5), (2, 6), (3, 6), (3, 7), None, None, None,
    (5, 11), (5, 12), (5, 12), (4, 13), (4, 13), (4, 12), (3, 12), (2, 11),
    (1, 11), (1, 10), (1, 10), None, None, None,
    (3, 9), (4, 9), (5, 9), (6, 9), (6, 10), (6, 11), (2, 11), (1, 12),
    (0, 13), (0, 14), (0, 14), (0, 15), None, None, None,
    (1, 6), (2, 6), (3, 6), (4, 7), (5, 8), (6, 8),
]


def _s_quarter_rest(scale: float):
    """SWM 实测 S 形四分休止（44×16 px @deg14.75）逐行 left/right 剖面，按 scale 缩放。"""
    from aiaomr.score.locate.staff.rest_types import Glyph

    ys: list[int] = []
    xs: list[int] = []
    for row, edges in enumerate(_S_QUARTER_ROWS):
        if edges is None:
            continue
        top = int(round(row * scale))
        bottom = max(top + 1, int(round((row + 1) * scale)))
        left = int(round(edges[0] * scale))
        right = int(round(edges[1] * scale))
        for y in range(top, bottom):
            for x in range(left, right + 1):
                ys.append(y)
                xs.append(x)
    return Glyph(ys=np.array(ys, dtype=float), xs=np.array(xs, dtype=float))


def test_video_s_shaped_quarter_rest() -> None:
    """视频尺度：S 形（右缘近竖直 + 曲率高）在 16 分尺寸带里仍判四分休止（squiggle）。"""
    assert rests_module._classify(_s_quarter_rest(1.0), LINES, 14.75) == ("squiggle", None)


def test_s_shaped_quarter_rest_keeps_class3_behavior() -> None:
    """class-3（deg≈35.5）不进入视频 S 形分支，仍按旧口径判 squiggle。"""
    assert rests_module._classify(_s_quarter_rest(35.5 / 14.75), LINES, 35.5) == (
        "squiggle", None)


