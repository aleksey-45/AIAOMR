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

from aiaomr.kernel.contracts import MeasureBox, System
from aiaomr.score.locate.staff import dots as dots_module
from aiaomr.score.locate.staff.beams import Beam
from aiaomr.score.locate.staff.dots import DotMark, find_dots
from aiaomr.score.locate.staff.flags import FlagMark
from aiaomr.score.locate.staff.heads import NoteHead
from aiaomr.score.locate.staff.rests import RestMark
from aiaomr.score.locate.staff.stems import Stem
from PIL import Image

DOT_FIXTURES = Path(__file__).resolve().parents[3] / "fixtures" / "staff" / "dots"

DEG = 12.0
LINES = [100.0, 112.0, 124.0, 136.0, 148.0]
BOXES = ((80.0, 220.0), (220.0, 360.0), (360.0, 500.0))


def _page(width: int = 520, height: int = 300) -> np.ndarray:
    arr = np.full((height, width), 255, dtype=np.uint8)
    for line in LINES:
        row = int(round(line))
        arr[row : row + 1, :] = 0
    return arr


def _system() -> System:
    boxes = [
        MeasureBox(index=index + 1, printed=None, x0=x0, x1=x1, width=x1 - x0)
        for index, (x0, x1) in enumerate(BOXES)
    ]
    return System(
        id=1,
        page=0,
        y0=LINES[0],
        y1=LINES[-1],
        staffLines=list(LINES),
        tabY0=0.0,
        tabY1=0.0,
        tabLines=[],
        measures=boxes,
        headerX0=0.0,
        headerX1=80.0,
    )


def _head(x: float = 200.0, y: float = 160.0) -> NoteHead:
    return NoteHead(x=x, y=y, width=1.0 * DEG, height=0.95 * DEG, filled=True, score=0.9)


def _dot(arr: np.ndarray, x: int, y: int, size: int = 5) -> None:
    """画一个附点墨块。真图附点边长约 0.35–0.42 格（deg=35.5 时 14–15 px），
    这里按 DEG=12 的等比尺码画 5 px（0.42 格），形状窄带才与真图一致。"""
    arr[y : y + size, x : x + size] = 0


def _stem(arr: np.ndarray, x: int, top: int, bottom: int, thickness: int = 2) -> None:
    arr[top:bottom, x : x + thickness] = 0


def _at(marks: list[DotMark], anchor_index: int = 0) -> DotMark | None:
    for mark in marks:
        if mark.anchor_index == anchor_index:
            return mark
    return None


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


def test_dot_on_left_is_ignored() -> None:
    """符头左侧的墨点是断音点/装饰，不得计入（断音点在头另一侧）。"""
    arr = _page()
    _draw_head(arr, 200.0, 160.0, 1.0 * DEG, 0.95 * DEG)
    _dot(arr, 180, 158)
    assert find_dots(arr, _system(), DEG, [_head()]) == []


def test_two_dots_now_counts_single_dot() -> None:
    """语料（S05）没有双附点样本：本轮禁用第二点，两个墨点也只记 1（不猜双点）。

    旧行为按 0.90 格 gap 硬凑 count=2，在 16/32 分密集组里会把邻点/休止当第二点
    （gallery bars 8/9 实测）。恢复双点时要加"第一点实心圆 + 更小 gap/y 差 + 两点之间
    无其它锚点"的严格条件，而不是放宽本条断言。
    """
    arr = _page()
    _draw_head(arr, 200.0, 160.0, 1.0 * DEG, 0.95 * DEG)
    _dot(arr, 218, 158)
    _dot(arr, 228, 158)
    marks = find_dots(arr, _system(), DEG, [_head()])
    assert len(marks) == 1
    assert marks[0].count == 1


def test_left_neighbour_foreign_stem_is_not_a_dot() -> None:
    """候选点左邻紧挨的是"别人的符干"（没配到任何头）→ 不是附点。

    用户规则：候选点前面必须能抓到符头/休止（或它自己的符干/符尾）；落在别人的结构墨迹上
    一律当假附点。旧实现只看"dx 窗口内有锚点"，会把它算给 2 格外的符头。
    """
    arr = _page()
    _draw_head(arr, 200.0, 160.0, 1.0 * DEG, 0.95 * DEG)
    _stem(arr, 209, 120, 175)  # 头与点之间的符干（不属于任何头，在点中心行也有墨）
    _dot(arr, 215, 158)
    foreign_stem = Stem(x=210.0, top=120.0, bottom=175.0, thickness=2.0,
                        direction="down", head_indices=())
    marks = find_dots(arr, _system(), DEG, [_head()], stems=[foreign_stem])
    assert marks == []


def test_left_neighbour_stem_of_own_head_is_kept() -> None:
    """候选点左邻是自己音符的符干（stem 已配到该头）→ 仍算附点（真图和弦/密集组实测）。"""
    arr = _page()
    _draw_head(arr, 200.0, 160.0, 1.0 * DEG, 0.95 * DEG)
    _stem(arr, 209, 120, 160)
    _dot(arr, 218, 158)
    own_stem = Stem(x=210.0, top=120.0, bottom=160.0, thickness=2.0,
                    direction="down", head_indices=(0,))
    marks = find_dots(arr, _system(), DEG, [_head()], stems=[own_stem])
    assert len(marks) == 1
    assert (marks[0].anchor, marks[0].anchor_index, marks[0].count) == ("head", 0, 1)


def test_close_dot_after_wide_hollow_head_is_detected() -> None:
    """宽空心符头（1.9 格）的附点离头 bbox 右缘只有 0.12 格：R-18 下限要放到能收到它。

    gallery bar37 的附点二分音符：真点 bbox 到符头 bbox 右缘 0.118 格，旧下限 0.35 格漏检。
    """
    arr = _page()
    wide_hollow = NoteHead(x=200.0, y=160.0, width=1.9 * DEG, height=0.98 * DEG,
                           filled=False, score=0.85)
    _draw_head(arr, wide_hollow.x, wide_hollow.y, wide_hollow.width, wide_hollow.height)
    right = wide_hollow.x + wide_hollow.width / 2.0
    _dot(arr, int(round(right + 0.12 * DEG)), 157)
    marks = find_dots(arr, _system(), DEG, [wide_hollow])
    assert len(marks) == 1
    assert (marks[0].anchor, marks[0].anchor_index, marks[0].count) == ("head", 0, 1)


def test_ledger_line_tip_is_not_a_dot() -> None:
    """加线穿过符头、右端留在头右侧：整条加线是一个大连通域或长条，不许把右端当点。

    gallery bars 67/70 的假点就是"head 掩膜把加线切断后的右端残片"；找点前不抹符头区域、
    只按原图独立小块取候选，这类残片不会成为候选。
    """
    arr = _page()
    head = _head(200.0, 160.0)
    _draw_head(arr, head.x, head.y, head.width, head.height)
    arr[159:161, 180:236] = 0  # 穿过符头的加线（与符头连成一个连通域）
    assert find_dots(arr, _system(), DEG, [head]) == []


def test_dot_must_be_an_independent_small_block() -> None:
    """与符干/横梁相连的墨迹碎片不是附点（先掩膜再找会把结构切成碎块）。"""
    arr = _page()
    head = _head(200.0, 160.0)
    _draw_head(arr, head.x, head.y, head.width, head.height)
    _stem(arr, 206, 118, 176)          # 符干穿过符头右缘
    arr[156:162, 206:213] = 0          # 粘在符干上的小突起（形状像点但连在结构上）
    assert find_dots(arr, _system(), DEG, [head]) == []


def test_far_or_too_big_blob_is_not_a_dot() -> None:
    """离头 2.2 格的墨点、超过 0.5 格的大块都不是附点（尺寸/距离过滤）。"""
    far = _page()
    _draw_head(far, 200.0, 160.0, 1.0 * DEG, 0.95 * DEG)
    _dot(far, 237, 158)  # 点中心 239 → 距右缘 33 px = 2.75 格
    assert find_dots(far, _system(), DEG, [_head()]) == []

    big = _page()
    _draw_head(big, 200.0, 160.0, 1.0 * DEG, 0.95 * DEG)
    _dot(big, 214, 155, size=8)  # 0.67 格，超过附点最大边长
    assert find_dots(big, _system(), DEG, [_head()]) == []


def test_one_dot_belongs_to_one_head() -> None:
    """两个符头的右缘都在 dx 窗口里：配给最近的那个（左邻=最近的头），不重复计数。"""
    arr = _page()
    _draw_head(arr, 200.0, 160.0, 1.0 * DEG, 0.95 * DEG)
    _draw_head(arr, 209.0, 160.0, 1.0 * DEG, 0.95 * DEG)
    _dot(arr, 222, 158)  # 点中心 224：右缘 206 / 215 → 距 18 / 9 px
    heads = [_head(200.0), _head(209.0)]
    marks = find_dots(arr, _system(), DEG, heads)
    assert len(marks) == 1
    assert marks[0].anchor_index == 1


def test_dot_right_of_rest_anchor_is_detected() -> None:
    """休止字形右侧的附点：anchor="rest"，anchor_index 指向 rests 列表下标（R-18）。"""
    arr = _page()
    rest = RestMark(x=100.0, y=120.0, width=38.0, height=106.0, kind="squiggle", hooks=None)
    arr[120:226, 100:138] = 0  # 休止字形墨迹
    _dot(arr, 150, 170)  # 点中心 152：距休止右缘 138 为 14 px = 1.17 格
    marks = find_dots(arr, _system(), DEG, [], rests=[rest])
    assert len(marks) == 1
    assert (marks[0].anchor, marks[0].anchor_index, marks[0].count) == ("rest", 0, 1)


def test_dot_high_on_tall_rest_is_detected() -> None:
    """高休止字形（八分休止 1.6 格高）的附点画在字形上端旁边，不居中：按休止外接框判纵向。

    六兆年 m38 的附点八分休止：点 y 距休止中心 0.65 格 > 符头的 0.55 格窗口，
    旧规则漏点 → 几何少 240 tick、小节 underfilled。
    """
    arr = _page()
    rest = RestMark(x=100.0, y=140.0, width=30.0, height=60.0, kind="hook", hooks=1)
    arr[140:200, 100:130] = 0
    _dot(arr, 134, 147)  # 点中心 136.5、y=149.5：离休止中心（170）2.1 格
    marks = find_dots(arr, _system(), DEG, [], rests=[rest])
    assert len(marks) == 1
    assert (marks[0].anchor, marks[0].anchor_index, marks[0].count) == ("rest", 0, 1)


def test_thin_arc_fragment_is_not_a_dot() -> None:
    """细弧碎片（连音/滑音弧被擦线切断的端头）不是附点：填充率低。

    六兆年 m57 的假附点来自 16 分音符右侧连音弧端头（11×9 px、填充 0.21），
    被当成附点后 16 分变附点 16 分、小节 overfilled 120 tick。
    """
    arr = _page()
    _draw_head(arr, 200.0, 160.0, 1.0 * DEG, 0.95 * DEG)
    # 4×3 的低填充斜碎片（y 与符头同高）：填充 4/12≈0.33，尺寸仍在附点尺寸带内
    arr[157, 210] = 0
    arr[158, 211] = 0
    arr[158, 212] = 0
    arr[159, 213] = 0
    assert find_dots(arr, _system(), DEG, [_head()]) == []


def test_dot_dataclass_has_no_duration_semantics() -> None:
    """SP-09：`locate/` 只交几何候选，不许出现时值/音高语义。"""
    assert set(DotMark.__dataclass_fields__) == {"anchor", "anchor_index", "count", "bbox"}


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


def test_flag_tip_fragment_near_line_is_not_a_dot() -> None:
    """跨谱线处被擦线切断的符尾端头（贴着符尾墨迹 + 紧贴被擦行）会被 R-18 当附点，须丢。"""
    arr = _page()
    _stem(arr, 196, 60, 112, thickness=2)
    _dot(arr, 210, 109)  # 行 109–113：行 112 是谱线，擦线后剩 3 px 碎片、紧贴被擦行
    flags = [FlagMark(stem=0, hooks=1, score=1.0,
                      bbox=(190.0, 100.0, 240.0, 140.0),
                      ink_bbox=(206.0, 113.0, 220.0, 140.0))]
    marks = find_dots(
        arr, _system(), DEG, [_head(y=112.0)], rests=(),
        stems=[Stem(x=196.0, top=60.0, bottom=112.0, thickness=2.0,
                    direction="up", head_indices=(0,))],
        beams=(), flags=flags,
    )
    assert marks == [], marks


def test_flag_ink_near_but_off_line_keeps_dot() -> None:
    """对照（gallery bar8 的附点八分）：离符尾墨迹近、但点在间里离谱线行远 → 仍是真附点。"""
    arr = _page()
    _stem(arr, 196, 120, 160, thickness=2)
    _dot(arr, 210, 158)
    flags = [FlagMark(stem=0, hooks=1, score=1.0,
                      bbox=(190.0, 100.0, 240.0, 170.0),
                      ink_bbox=(206.0, 164.0, 220.0, 190.0))]
    marks = find_dots(
        arr, _system(), DEG, [_head()], rests=(),
        stems=[Stem(x=196.0, top=120.0, bottom=160.0, thickness=2.0,
                    direction="up", head_indices=(0,))],
        beams=(), flags=flags,
    )
    assert [(mark.anchor, mark.anchor_index, mark.count) for mark in marks] == [("head", 0, 1)]


def test_dot_far_from_flag_ink_is_kept() -> None:
    """对照：附点离符尾墨迹足够远时仍要判出来（新排除规则不许误伤真附点）。"""
    arr = _page()
    _stem(arr, 196, 120, 160, thickness=2)
    _dot(arr, 210, 158)
    flags = [FlagMark(stem=0, hooks=1, score=1.0,
                      bbox=(190.0, 100.0, 240.0, 170.0),
                      ink_bbox=(300.0, 200.0, 320.0, 240.0))]
    marks = find_dots(
        arr, _system(), DEG, [_head()], rests=(),
        stems=[Stem(x=196.0, top=120.0, bottom=160.0, thickness=2.0,
                    direction="up", head_indices=(0,))],
        beams=(), flags=flags,
    )
    assert [(mark.anchor, mark.anchor_index, mark.count) for mark in marks] == [("head", 0, 1)]


def test_nd_m48_flag_tip_is_not_a_dot() -> None:
    """真图回归（ND p3 m48）：八分音符符尾端头被误当附点 → 第一拍多附点、小节 overfilled。"""
    arr = np.asarray(Image.open(DOT_FIXTURES / "nd_m48_flagtip.png").convert("L"), dtype=np.float32)
    lines = [30.0, 66.0, 102.0, 136.0, 172.0]
    system = System(
        id=1, page=0, y0=lines[0], y1=lines[-1], staffLines=lines,
        tabY0=0.0, tabY1=0.0, tabLines=[],
        measures=[MeasureBox(index=1, printed=None, x0=0.0, x1=200.0, width=200.0)],
        headerX0=0.0, headerX1=0.0,
    )
    head = NoteHead(x=61.0, y=83.5, width=46.0, height=34.0, filled=True, score=0.9)
    stem = Stem(x=42.5, top=84.0, bottom=207.0, thickness=5.0,
                direction="down", head_indices=(0,))
    flag = FlagMark(stem=0, hooks=1, score=0.7,
                    bbox=(31.0, 96.0, 94.0, 260.0),
                    ink_bbox=(48.0, 103.0, 87.0, 206.0))
    marks = find_dots(arr, system, 35.5, [head], rests=(), stems=[stem],
                      beams=(), flags=[flag])
    assert marks == [], marks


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


def test_real_dot_crops_groups_are_listed() -> None:
    """裁片分组固定：3 张标定（S05 37–39）+ 7 张留出（S01 5–9、S09 67/70/85）。"""
    cases = _dot_cases()
    calibration = [case["name"] for case in cases if case["group"] == "calibration"]
    holdout = [case["name"] for case in cases if case["group"] == "holdout"]
    assert len(calibration) == 3
    assert len(holdout) == 7
    assert sum(len(case["heads"]) for case in cases) >= 60

