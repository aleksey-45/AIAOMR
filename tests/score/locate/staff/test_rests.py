"""`locate/staff/rests.py`：休止字形候选（规格 §2.1 R-19、§2.11 SP-09）。

用真图窗格测：22 个休止字形（钩/四分/半休止）+ 2 个多小节休止条，以及 6 类负样本
（符头、符干、横梁、临时记号、谱面文字、连音弧）——后者不许产生休止候选。
休止候选先于符头生成（rest-first）：`find_rests` 只做候选生成与字形分类，不接收符头/
符干/横梁；冲突裁决在 `settle_rests`（bar 保留、rect 结构否决、squiggle/hook 符头否决、
unknown 两者都做）。
另有合成图测"像休止但认不出 → unknown""贴梁的短矩形片 → 不是半休止"两条上下文判据。
"""

from __future__ import annotations

import inspect
import json
from pathlib import Path

import cv2
import numpy as np
import pytest
from PIL import Image

from aiaomr.kernel.contracts import MeasureBox, System
from aiaomr.score.locate.staff.beams import Beam
from aiaomr.score.locate.staff.heads import NoteHead
from aiaomr.score.locate.staff import rests as rests_module
from aiaomr.score.locate.staff.rests import RestMark, find_rests, settle_rests

FIXTURES = Path(__file__).resolve().parents[3] / "fixtures" / "staff" / "rests"
MANIFEST = FIXTURES / "manifest.json"
DEG = 12.0
LINES = [100.0, 112.0, 124.0, 136.0, 148.0]


def _page(width: int = 320, height: int = 180) -> np.ndarray:
    arr = np.full((height, width), 255, np.uint8)
    for line in LINES:
        arr[int(line), :] = 0
    return arr


def _synthetic_system() -> System:
    return System(
        id=1,
        page=0,
        y0=float(LINES[0]),
        y1=float(LINES[-1]),
        staffLines=list(LINES),
        tabY0=0.0,
        tabY1=0.0,
        tabLines=[],
        measures=[MeasureBox(index=1, printed=None, x0=0.0, x1=320.0, width=320.0)],
        headerX0=0.0,
        headerX1=0.0,
    )


def _block(arr: np.ndarray, x0: int, y0: int, width: int, height: int) -> None:
    arr[y0:y0 + height, x0:x0 + width] = 0


def _glyph(x0: float, y0: float, width: float, height: float):
    ys, xs = np.mgrid[0:int(height), 0:int(width)]
    return rests_module._Glyph(
        ys=ys.ravel().astype(np.float64) + y0,
        xs=xs.ravel().astype(np.float64) + x0,
    )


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


def test_bar_rest_must_lie_inside_staff_or_tab() -> None:
    """多小节休止条只画在谱表/TAB 行带内：谱表上方边距的细长墨线（连音弧/残留谱线）不是休止条。

    class-5 视频帧 deg≈17 时谱线有 1–2 px 抗锯齿残留，残留行会横跨一个小节宽（w/h≈40），
    曾被 `bar` 判据收成假多小节休止（打上花火第 1 页 m48）。
    """
    inside = _page()
    _block(inside, 20, 118, 200, 8)  # 谱表内：中间带一条实心横条
    marks = find_rests(inside, _synthetic_system(), DEG)
    assert [mark.kind for mark in marks] == ["bar"]

    outside = _page()
    _block(outside, 20, 94, 200, 2)  # 谱表上方 6 px、只有 2 px 厚的残留墨线（仍在检测带内）
    assert find_rests(outside, _synthetic_system(), DEG) == []


def test_classifier_does_not_invent_rests_on_non_rest_glyphs() -> None:
    """负样本（符头/符干/横梁/临时记号/谱面文字/连音弧）不许产生任何休止候选。

    明显不是休止的块直接丢掉；`unknown` 只留给"像休止但认不准"的字形（见下两个合成测试）。
    """
    for sample in _negatives():
        marks = _run(sample)
        assert marks == [], (sample["file"], [(mark.kind, mark.x) for mark in marks])


def test_classify_unknown_for_rest_like_but_unrecognized_shape() -> None:
    """尺寸/面积像休止、但不是矩形/四分/钩：`_classify` 给 unknown，交由上层 abstain。"""
    glyph = _glyph(200.0, 110.0, 20.0, 17.0)  # 1.42 格高：低于四分休止的 2 格下限
    assert rests_module._classify(glyph, list(LINES), DEG) == ("unknown", None)


def test_find_rests_emits_unknown_for_unrecognized_glyph(monkeypatch) -> None:
    """认不准的候选必须以 `unknown` 交出去，不能当"没有休止"（SP-11 的 rest_unknown 来源）。"""
    arr = _page()
    _block(arr, 200, 110, 20, 4)
    _block(arr, 200, 118, 20, 4)  # 两横条：bbox 高 12 px，不像杠/钩
    monkeypatch.setattr(rests_module, "_classify", lambda *args, **kwargs: ("unknown", None))
    monkeypatch.setattr(rests_module, "_has_stem_column", lambda *args, **kwargs: False)
    marks = find_rests(arr, _synthetic_system(), DEG)
    assert [mark.kind for mark in marks] == ["unknown"], marks


def test_find_rests_needs_no_heads() -> None:
    """rest-first：`find_rests` 只做候选生成 + 字形分类，不接收 heads/stems/beams（R-19）。"""
    assert set(inspect.signature(find_rests).parameters) == {"arr", "system", "deg"}
    arr = _page()
    _block(arr, 100, 115, 18, 7)  # 18×7 px、下沿贴中线 → 独立的合成半休止
    assert [mark.kind for mark in find_rests(arr, _synthetic_system(), DEG)] == ["rect_sits"]


def test_settle_rests_drops_rest_candidate_near_beam() -> None:
    """rect 类高置信候选碰到已检出横梁（外扩 0.30 格相交）丢掉：贴着梁的块是梁片不是独立字形。"""
    mark = RestMark(x=100.0, y=115.0, width=18.0, height=7.0, kind="rect_sits", hooks=None)
    beam = Beam(x0=90.0, x1=200.0, top=100.0, bottom=112.0, layer=1, stems=())
    assert settle_rests([mark], [], [], [beam], DEG) == []


def test_settle_rests_keeps_confident_rest_when_head_overlaps() -> None:
    """冲突时休止优先：bar/rect 类休止与符头重叠也不丢（符头由 `find_noteheads(exclude=)` 让路）。"""
    mark = RestMark(x=100.0, y=120.0, width=20.0, height=10.0, kind="rect_sits", hooks=None)
    head = NoteHead(x=110.0, y=125.0, width=18.0, height=12.0, filled=True, score=0.9)
    assert settle_rests([mark], [head], [], [], DEG) == [mark]


def test_settle_rests_drops_unknown_rest_conflicting_with_head() -> None:
    """认不准的休止仍让位给符头（旧口径：中心距 <0.70 格或 bbox 相交）；远处不冲突的保留。"""
    mark = RestMark(x=100.0, y=120.0, width=20.0, height=20.0, kind="unknown", hooks=None)
    head = NoteHead(x=110.0, y=128.0, width=18.0, height=12.0, filled=True, score=0.9)
    assert settle_rests([mark], [head], [], [], DEG) == []
    far = NoteHead(x=300.0, y=100.0, width=18.0, height=12.0, filled=True, score=0.9)
    assert settle_rests([mark], [far], [], [], DEG) == [mark]


def test_short_rect_fragment_near_beam_is_not_half_rest() -> None:
    """贴着横梁的短矩形片（36×17 那类梁碎块）不许被认成半休止（R-19 的上下文排除）。"""
    arr = _page()
    _block(arr, 100, 115, 18, 7)  # 18×7 px、下沿贴中线 → 孤立时会被认成 rect_sits
    marks = find_rests(arr, _synthetic_system(), DEG)
    assert [mark.kind for mark in marks] == ["rect_sits"]
    beam = Beam(x0=90.0, x1=200.0, top=100.0, bottom=112.0, layer=1, stems=())
    assert settle_rests(marks, [], [], [beam], DEG) == []


def test_rect_rest_must_snap_to_its_own_line() -> None:
    """矩形块只认"坐中线/挂第 4 线"；贴在别的线（如最上线）上不是休止。"""
    arr = _page()
    _block(arr, 100, 94, 18, 7)  # 下沿贴上边线 100
    assert find_rests(arr, _synthetic_system(), DEG) == []


def test_rest_mark_has_no_duration_semantics() -> None:
    """SP-09：`locate/` 只交字形类别与几何，不许出现时值/音高语义。"""
    assert set(RestMark.__dataclass_fields__) == {
        "x", "y", "width", "height", "kind", "hooks", "dots"
    }


def test_narrow_flag_stroke_is_not_unknown_rest() -> None:
    """旗样的窄笔画（宽 0.5 格 < 0.6 格下限）不是休止字形，不能报 unknown（ND m25/27/48 的假拍）。"""
    lines = [float(v) for v in LINES]
    glyph = _glyph(100.0, 110.0, 6.0, 20.0)  # 6×20 px：宽 0.5 格、高 1.67 格，钩数为 0
    kind, hooks = rests_module._classify(glyph, lines, DEG)
    assert (kind, hooks) == (None, None)


def test_diagonal_slash_stroke_is_not_rest() -> None:
    """滑弦/连音用的细直斜标（R-19 负样本）：bbox 像 16 分休止钩，但主体是 45° 直斜线。

    六兆年多个小节把斜标误判成 16 分休止候选，造成小节时值假 overfilled
    （如 m31 的 quarter.+quarter.+[假16r]+quarter = 4080 ≠ 3840）。
    """
    arr = _page()
    cv2.line(arr, (100, 110), (113, 123), 0, 3)  # 3 px 粗、约 45° 的短斜线（1.1 格见方）
    marks = find_rests(arr, _synthetic_system(), DEG)
    assert marks == [], [(mark.kind, mark.x, mark.width, mark.height) for mark in marks]


def _composite(*parts: tuple[float, float, float, float]):
    """多个实心块拼成一个 `_Glyph`（块坐标 x0/y0/宽/高，单位 px）。"""
    ys: list[np.ndarray] = []
    xs: list[np.ndarray] = []
    for x0, y0, width, height in parts:
        yy, xx = np.mgrid[0:int(height), 0:int(width)]
        ys.append(yy.ravel().astype(np.float64) + y0)
        xs.append(xx.ravel().astype(np.float64) + x0)
    return rests_module._Glyph(ys=np.concatenate(ys), xs=np.concatenate(xs))


def test_slash_filter_keeps_vertical_hook_rest() -> None:
    """竖直方向的钩形休止（八分休止形体）不受斜线判据影响。"""
    lines = [float(v) for v in LINES]
    glyph = _composite((104.0, 110.0, 8.0, 16.0), (98.0, 110.0, 6.0, 5.0))
    kind, hooks = rests_module._classify(glyph, lines, DEG)
    assert (kind, hooks) == ("hook", 1)


def test_whole_rest_wider_rect_classifies() -> None:
    """全休止矩形实测宽高比 1.9（ND p3 全休止 40×21 px），旧阈值 2.0 会把整小节休止漏掉。"""
    lines = [float(v) for v in LINES]
    glyph = _glyph(100.0, lines[1], 13.0, 7.0)  # 13/7≈1.86，挂在第 4 线（从下数第 4 线 = 从上数第 2 线）
    kind, hooks = rests_module._classify(glyph, lines, DEG)
    assert (kind, hooks) == ("rect_hangs", None)


def test_whole_rest_lower_fill_classifies() -> None:
    """整小节休止的 bbox 含被擦谱线行，填充率实测 0.845；旧阈值 0.85 只差 0.005 就漏检。"""
    lines = [float(v) for v in LINES]
    rows, cols = np.mgrid[0:7, 0:13]
    keep = np.ones((7, 13), dtype=bool)
    keep[3, :] = False      # 被擦谱线行整行缺
    keep[5, :2] = False     # 抗锯齿边再缺 2 px → 填充 76/91≈0.835
    glyph = rests_module._Glyph(
        ys=rows[keep].ravel().astype(np.float64) + lines[1],
        xs=cols[keep].ravel().astype(np.float64) + 100.0,
    )
    kind, hooks = rests_module._classify(glyph, lines, DEG)
    assert (kind, hooks) == ("rect_hangs", None)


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
    ],
)
def test_constants_are_locked_to_spec_5_2(name: str, value: object) -> None:
    """§5.2 登记的固定常量必须逐字锁住，改阈值先改规格。"""
    assert getattr(rests_module, name) == value


def _reference_components(mask: np.ndarray, y0: int, x0: int) -> list:
    """重构前口径：逐 label 全图 nonzero（性能参考实现，只用在测试里）。"""
    count, labels = cv2.connectedComponents(mask, connectivity=8)
    glyphs = []
    for index in range(1, count):
        ys, xs = np.nonzero(labels == index)
        glyphs.append(rests_module._Glyph(
            ys=ys.astype(np.float64) + y0, xs=xs.astype(np.float64) + x0))
    return glyphs


def _reference_merge_fragments(glyphs: list, deg: float) -> list:
    """重构前的 O(n²) 贪心合并（测试内保留作等价参考）。"""
    merged = list(glyphs)
    changed = True
    while changed:
        changed = False
        for i in range(len(merged)):
            for j in range(i + 1, len(merged)):
                first, second = merged[i], merged[j]
                overlap = min(first.x1, second.x1) - max(first.x0, second.x0) + 1.0
                if overlap < rests_module._REST_MERGE_OVERLAP * min(first.width, second.width):
                    continue
                gap = max(first.top, second.top) - min(first.bottom, second.bottom) - 1.0
                if gap > rests_module._REST_MERGE_GAP_DEG * deg:
                    continue
                merged[i] = rests_module._Glyph(
                    ys=np.concatenate([first.ys, second.ys]),
                    xs=np.concatenate([first.xs, second.xs]))
                merged.pop(j)
                changed = True
                break
            if changed:
                break
    return merged


def _random_glyphs(seed: int, clusters: int = 8) -> list:
    """成簇的碎片（同簇 x 接近、纵向小间隙），保证既有合并链也有孤立字形。"""
    rng = np.random.default_rng(seed)
    glyphs = []
    x = 10.0
    for _ in range(clusters):
        base_y = float(rng.integers(20, 60))
        for _ in range(int(rng.integers(1, 4))):
            width = int(rng.integers(2, 9))
            height = int(rng.integers(2, 8))
            xs, ys = np.meshgrid(np.arange(width), np.arange(height))
            keep = rng.random(xs.shape) < 0.9
            keep.flat[0] = True
            glyphs.append(rests_module._Glyph(
                ys=ys[keep].astype(np.float64) + base_y,
                xs=xs[keep].astype(np.float64) + x))
            base_y += height + float(rng.integers(-1, 4))
        x += float(rng.integers(6, 18))
    return [glyphs[index] for index in rng.permutation(len(glyphs))]


def test_glyph_caches_bbox_scalars_at_construction() -> None:
    """Glyph 构造时缓存 bbox 标量（旧属性每次访问重跑 min/max，是 find_rests 的热点）。"""
    glyph = _glyph(4.0, 6.0, 3.0, 5.0)
    expected = {"x0": 4.0, "x1": 6.0, "top": 6.0, "bottom": 10.0,
                "width": 3.0, "height": 5.0, "area": 15}
    fields = rests_module._Glyph.__dataclass_fields__
    for name, value in expected.items():
        assert name in fields, name
        assert getattr(glyph, name) == value, name


def test_components_match_full_mask_scan() -> None:
    """`_components` 与逐 label 全图 nonzero 参考逐像素/逐 bbox 相等（含空图/单点/对角连通）。"""
    rng = np.random.default_rng(20261027)
    cases = [
        np.zeros((40, 60), dtype=np.uint8),
        np.ones((1, 1), dtype=np.uint8),
        np.array([[1, 0, 1], [0, 1, 0], [1, 0, 1]], dtype=np.uint8),
        (rng.random((64, 64)) < 0.22).astype(np.uint8),
        (rng.random((9, 7)) < 0.5).astype(np.uint8),
    ]
    for mask in cases:
        expected = _reference_components(mask, 3, 5)
        actual = rests_module._components(mask, 3, 5)
        assert len(actual) == len(expected)
        for reference, glyph in zip(expected, actual):
            for name in ("x0", "x1", "top", "bottom", "width", "height", "area"):
                assert getattr(glyph, name) == getattr(reference, name), name
            np.testing.assert_array_equal(glyph.ys, reference.ys)
            np.testing.assert_array_equal(glyph.xs, reference.xs)


@pytest.mark.parametrize("seed", [1, 2, 3, 7, 11])
def test_merge_fragments_matches_bruteforce(seed: int) -> None:
    """合并结果（顺序、bbox、像素集合）与重构前的 O(n²) 贪心逐项相等。"""
    glyphs = _random_glyphs(seed)
    expected = _reference_merge_fragments(glyphs, DEG)
    actual = rests_module._merge_fragments(glyphs, DEG)
    assert len(actual) == len(expected)
    for reference, glyph in zip(expected, actual):
        assert (glyph.x0, glyph.x1, glyph.top, glyph.bottom) == (
            reference.x0, reference.x1, reference.top, reference.bottom)
        np.testing.assert_array_equal(glyph.ys, reference.ys)
        np.testing.assert_array_equal(glyph.xs, reference.xs)


def test_merge_fragments_keeps_order_without_merges() -> None:
    """互不重叠的字形不许重排（下游按 x 升序取候选）。"""
    glyphs = [_glyph(float(x), 30.0, 2.0, 3.0) for x in (0, 20, 40, 60, 80)]
    actual = rests_module._merge_fragments(glyphs, DEG)
    assert [glyph.x0 for glyph in actual] == [glyph.x0 for glyph in glyphs]
    assert all(got is expected for got, expected in zip(actual, glyphs))
