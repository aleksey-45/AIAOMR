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

import cv2
import numpy as np
import pytest

from aiaomr.kernel.contracts import MeasureBox, System
from aiaomr.score.locate.staff import accidentals
from aiaomr.score.locate.staff.accidentals import (
    AccidentalMark,
    classify_glyph,
    find_accidentals,
)
from tests.fixtures.pages import draw_notehead

FIXTURE_DIR = Path(__file__).parent.parent.parent.parent / "fixtures" / "staff" / "accidentals"
MANIFEST_PATH = FIXTURE_DIR / "manifest.json"

# 合成图：deg = 20，五条谱线 100..180（线距 20），与 test_read.py 同一套坐标口径。
DEG = 20.0
LINES = [100.0, 120.0, 140.0, 160.0, 180.0]


def _synthetic_page(width: int = 560, height: int = 300) -> np.ndarray:
    arr = np.full((height, width), 255, dtype=np.uint8)
    for line in LINES:
        row = int(round(line))
        arr[row : row + 2, :] = 0
    return arr


def _system(width: int = 560) -> System:
    return System(
        id=1,
        page=0,
        y0=LINES[0],
        y1=LINES[-1],
        staffLines=list(LINES),
        tabY0=0.0,
        tabY1=0.0,
        tabLines=[],
        measures=[MeasureBox(index=1, printed=None, x0=80.0, x1=float(width), width=width - 80.0)],
        headerX0=0.0,
        headerX1=80.0,
    )


def _draw_flat(arr: np.ndarray, right_x: float, pitch_y: float, deg: float) -> None:
    """画降号：竖笔 + 弧肚（外椭圆填、内椭圆挖）。比例与产品模板略有不同（高 2.55 格、宽 0.87 格）。"""
    stem_x = right_x - 0.76 * deg
    cv2.rectangle(
        arr,
        (int(round(stem_x - 0.09 * deg)), int(round(pitch_y - 1.75 * deg))),
        (int(round(stem_x + 0.09 * deg)), int(round(pitch_y + 0.72 * deg))),
        0, -1,
    )
    cv2.ellipse(
        arr,
        (int(round(right_x - 0.42 * deg)), int(round(pitch_y))),
        (int(round(0.40 * deg)), int(round(0.60 * deg))),
        0, 0, 360, 0, -1,
    )
    cv2.ellipse(
        arr,
        (int(round(right_x - 0.46 * deg)), int(round(pitch_y))),
        (int(round(0.19 * deg)), int(round(0.38 * deg))),
        0, 0, 360, 255, -1,
    )


def _draw_sharp(arr: np.ndarray, right_x: float, pitch_y: float, deg: float) -> None:
    """画升号：两条平行竖笔 + 两条右上翘横笔（高 2.5 格、宽 0.78 格，横笔斜率 0.3）。"""
    for center in (-0.64, -0.20):
        x = right_x + center * deg
        cv2.rectangle(
            arr,
            (int(round(x - 0.06 * deg)), int(round(pitch_y - 1.20 * deg))),
            (int(round(x + 0.06 * deg)), int(round(pitch_y + 1.20 * deg))),
            0, -1,
        )
    x_left, x_right = right_x - 0.78 * deg, right_x - 0.04 * deg
    rise = 0.30 * (x_right - x_left) / 2.0
    for y_center in (-0.46, 0.46):
        cv2.line(
            arr,
            (int(round(x_left)), int(round(pitch_y + y_center * deg + rise))),
            (int(round(x_right)), int(round(pitch_y + y_center * deg - rise))),
            0,
            max(1, int(round(0.20 * deg))),
        )


def _draw_natural(arr: np.ndarray, right_x: float, pitch_y: float, deg: float) -> None:
    """画还原号：两根上下错位的竖笔 + 两条右上翘横笔（宽 0.62 格、上下错位 0.6 格）。"""
    cv2.rectangle(
        arr,
        (int(round(right_x - 0.66 * deg)), int(round(pitch_y - 1.30 * deg))),
        (int(round(right_x - 0.54 * deg)), int(round(pitch_y + 0.70 * deg))),
        0, -1,
    )
    cv2.rectangle(
        arr,
        (int(round(right_x - 0.16 * deg)), int(round(pitch_y - 0.70 * deg))),
        (int(round(right_x - 0.04 * deg)), int(round(pitch_y + 1.30 * deg))),
        0, -1,
    )
    x_left, x_right = right_x - 0.66 * deg, right_x - 0.04 * deg
    rise = 0.30 * (x_right - x_left) / 2.0
    for y_center in (-0.44, 0.44):
        cv2.line(
            arr,
            (int(round(x_left)), int(round(pitch_y + y_center * deg + rise))),
            (int(round(x_right)), int(round(pitch_y + y_center * deg - rise))),
            0,
            max(1, int(round(0.20 * deg))),
        )


def _page_with_accidental(draw, right_offset_deg: float = -0.36) -> np.ndarray:
    """合成页：一个符头 + 它左侧一个临时记号字形。返回灰度图。

    字形右边缘放在符头左边缘外 0.35 格：真图降号实测是 0.42 格这个量级；再往左字形
    就会顶到 SP-05 窗口的远端边界（0.2–1.3 格）而被当成"被切了一半的邻音"丢掉。
    """
    arr = _synthetic_page()
    draw_notehead(arr, 200.0, 160.0, DEG, filled=True)
    head_left = 200.0 - 1.2 * DEG / 2.0
    right_x = head_left + right_offset_deg * DEG
    draw(arr, right_x, 160.0, DEG)
    return arr


# ---------------------------------------------------------------- 真图 fixtures


def _fixtures() -> list[dict]:
    if not MANIFEST_PATH.exists():
        return []
    manifest = json.loads(MANIFEST_PATH.read_text(encoding="utf-8"))
    return manifest["fixtures"]


def _load_patch(entry: dict) -> np.ndarray:
    from PIL import Image

    return np.asarray(Image.open(FIXTURE_DIR / entry["patch"]).convert("L"))


def test_real_glyph_fixtures_are_present() -> None:
    """fixtures 必须真的在：三类真图字形各至少一个，降号 ≥3 个，还有负样本。"""
    fixtures = _fixtures()
    assert fixtures, "缺少 tests/fixtures/staff/accidentals/manifest.json"
    by_label: dict[str, int] = {}
    for entry in fixtures:
        by_label[entry["label"]] = by_label.get(entry["label"], 0) + 1
        assert (FIXTURE_DIR / entry["patch"]).exists(), entry["name"]
        assert entry["deg"] > 0 and len(entry["staffLines"]) == 5
        assert len(entry["anchor"]) == 2
        assert entry["source"]["page"] >= 1
    assert by_label.get("flat", 0) >= 3
    assert by_label.get("sharp", 0) >= 1
    assert by_label.get("natural", 0) >= 1
    assert by_label.get("other", 0) >= 1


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


def test_synthetic_flat_is_recognized() -> None:
    arr = _page_with_accidental(_draw_flat)

    marks = find_accidentals(arr, _system(), DEG)

    assert len(marks) == 1
    mark = marks[0]
    assert isinstance(mark, AccidentalMark)
    assert mark.kind == "flat"
    assert mark.score > 0.0
    assert abs(mark.y - 160.0) <= 0.45 * DEG
    # 外接框覆盖字形区域，且整体在符头左侧。
    left, top, right, bottom = mark.bbox
    assert left < right and top < bottom
    assert right <= 200.0 - 1.2 * DEG / 2.0


def test_synthetic_sharp_is_recognized() -> None:
    arr = _page_with_accidental(_draw_sharp)

    marks = find_accidentals(arr, _system(), DEG)

    assert len(marks) == 1
    assert marks[0].kind == "sharp"


def test_synthetic_natural_is_recognized() -> None:
    arr = _page_with_accidental(_draw_natural)

    marks = find_accidentals(arr, _system(), DEG)

    assert len(marks) == 1
    assert marks[0].kind == "natural"


@pytest.mark.parametrize(
    ("draw", "kind"),
    [(_draw_flat, "flat"), (_draw_sharp, "sharp"), (_draw_natural, "natural")],
    ids=["flat", "sharp", "natural"],
)
def test_synthetic_accidental_touching_the_head_is_recognized(draw, kind: str) -> None:
    """GP8 导出的临时记号紧贴符头：字形右缘离符头外接框左缘只有 ~0.25 格也要能定位并分类。

    旧窗口近端 0.2 格会把这块字形切在窗口右边界上，被"被切了一半的邻音"守卫丢掉。
    """
    arr = _page_with_accidental(draw, right_offset_deg=-0.25)

    marks = find_accidentals(arr, _system(), DEG)

    assert len(marks) == 1, marks
    assert marks[0].kind == kind
    assert marks[0].score > 0.0


def test_neighboring_notehead_inside_the_window_is_not_an_accidental() -> None:
    """放宽近端后，落在窗口里的左邻符头不能被当成临时记号（块与任何符头重叠就弃）。"""
    arr = _synthetic_page()
    draw_notehead(arr, 200.0, 160.0, DEG, filled=True)
    draw_notehead(arr, 200.0 - 0.9 * DEG, 160.0, DEG, filled=True)  # 距 0.9 格：落在窗口里

    assert find_accidentals(arr, _system(), DEG) == []


def test_synthetic_unrecognized_blob_is_unknown() -> None:
    """像墨迹块但形状认不出：必须交 unknown（调用方 abstain），不许猜一个类别。"""
    arr = _synthetic_page()
    draw_notehead(arr, 200.0, 160.0, DEG, filled=True)
    head_left = 200.0 - 1.2 * DEG / 2.0
    # 一块实心窄高矩形：尺寸落在 SP-05 墨迹块的允许范围里，但没有升降号的笔画结构。
    cv2.rectangle(
        arr,
        (int(round(head_left - 1.1 * DEG)), int(round(160.0 - 0.6 * DEG))),
        (int(round(head_left - 0.55 * DEG)), int(round(160.0 + 0.6 * DEG))),
        0, -1,
    )

    marks = find_accidentals(arr, _system(), DEG)

    assert len(marks) == 1
    assert marks[0].kind == "unknown"


def test_synthetic_accidental_outside_window_is_not_reported() -> None:
    """窗口外（更靠左 / y 偏出）的墨迹不算临时记号：一个 mark 都不报。"""
    arr = _synthetic_page()
    draw_notehead(arr, 200.0, 160.0, DEG, filled=True)
    head_left = 200.0 - 1.2 * DEG / 2.0
    _draw_flat(arr, head_left - 2.2 * DEG, 160.0, DEG)  # 离左边缘 2.2 格：窗口 0.2–1.3 格外

    assert find_accidentals(arr, _system(), DEG) == []


def test_mark_is_not_reported_for_plain_page() -> None:
    """普通页（只有符头）不能报临时记号：本页 51 个音一个都不能被误判。"""
    arr = _synthetic_page()
    for x in (140.0, 200.0, 260.0, 320.0, 380.0):
        draw_notehead(arr, x, 160.0, DEG, filled=True)

    assert find_accidentals(arr, _system(), DEG) == []


def test_classify_glyph_returns_unknown_for_blank_canvas() -> None:
    """什么都没有的画布：unknown，不许硬分一个类别。"""
    arr = np.full((300, 560), 255, dtype=np.uint8)

    kind, score = classify_glyph(arr, DEG, 200.0, 160.0, list(LINES))

    assert kind == "unknown"


def test_real_page_find_accidentals_reports_m13_flat() -> None:
    """真图整条定位链：NIGHT DANCER p1 系统 3 只有 1 个临时记号（m13 的降号）。

    这是 `find_accidentals` 的公开接口测试：它必须自己找到符头、找到字形、给出 flat；
    同时不许在别处虚报（本系统 4 个音里只有 m13 那个带降号）。
    """
    from tests.fixtures.staff import load_cases

    cases = {case.name: case for case in load_cases()}
    case = cases.get("nd_p1_sys3")
    if case is None:
        pytest.skip("缺少真图样本 tests/fixtures/staff/")

    marks = find_accidentals(case.arr, case.system, case.deg)

    assert len(marks) == 1, marks
    mark = marks[0]
    assert mark.kind == "flat"
    # G2 是最下线：裁片坐标 y = 242（见 manifest 平移后的 staffLines）。
    assert abs(mark.y - 242.0) <= 1.0
    assert mark.score >= accidentals._FLAT_NCC_MIN


def test_accidental_constants_are_locked() -> None:
    """§5.2：临时记号窗口（近端 0.0 格，GP8 紧贴符头）与分类常量锁住（全部 deg 化）。"""
    assert accidentals._ACCIDENTAL_LEFT_NEAR_DEG == 0.0
    assert accidentals._ACCIDENTAL_LEFT_FAR_DEG == 1.3
    assert accidentals._ACCIDENTAL_DY_DEG == 0.75
    assert accidentals._ACCIDENTAL_MIN_WIDTH_DEG == 0.15
    assert accidentals._ACCIDENTAL_MAX_WIDTH_DEG == 1.2
    assert accidentals._ACCIDENTAL_MIN_HEIGHT_DEG == 0.35
    assert accidentals._ACCIDENTAL_MAX_HEIGHT_DEG == 1.6
    assert accidentals._ACCIDENTAL_MIN_AREA_DEG2 == 0.03
    assert accidentals._ACCIDENTAL_CENTER_DY_DEG == 0.45
    assert accidentals._ACCIDENTAL_HEAD_CLEARANCE_DEG == 0.1
    assert accidentals._ACCIDENTAL_LINE_SPAN_DEG == 2.0
    assert accidentals._ACCIDENTAL_CONTRAST == 0.5
    assert accidentals._ACCIDENTAL_BACKGROUND_PERCENTILE == 90.0
    assert accidentals._GLYPH_PATCH_LEFT_DEG == 1.55
    assert accidentals._GLYPH_PATCH_RIGHT_DEG == 0.20
    assert accidentals._GLYPH_PATCH_UP_DEG == 1.95
    assert accidentals._GLYPH_PATCH_DOWN_DEG == 1.60
    assert accidentals._STAFF_LINE_IGNORE_DEG == 0.06
    assert accidentals._LINE_IGNORE_EXTRA_PX == 1
    assert accidentals._TEMPLATE_SUPERSAMPLE == 3
    assert accidentals._INK_LEVEL == 0.5
    assert accidentals._GLYPH_SCALES == (0.82, 0.92, 1.0, 1.08, 1.16)
    assert accidentals._GLYPH_OFFSETS_DEG == (-0.20, -0.10, 0.0, 0.10, 0.20)
    assert accidentals._TALL_STROKE_RATIO == 0.72
    assert accidentals._STROKE_COLUMN_MERGE_PX == 2
    assert accidentals._GLYPH_MIN_HEIGHT_DEG == 2.0
    assert accidentals._GLYPH_MAX_HEIGHT_DEG == 3.4
    assert accidentals._GLYPH_MAX_WIDTH_DEG == 1.35
    assert accidentals._SUBSTANTIAL_COLUMN_FRAC == 0.35
    assert accidentals._STROKE_MIN_WIDTH_DEG == 0.06
    assert accidentals._STROKE_MAX_WIDTH_DEG == 0.40
    assert accidentals._STROKE_X_MIN_DEG == -1.15
    assert accidentals._STROKE_X_MAX_DEG == -0.05
    assert accidentals._STROKE_ALIGN_TOL_DEG == 0.30
    assert accidentals._STROKE_OFFSET_MIN_DEG == 0.40
    assert accidentals._FLAT_NCC_MIN == 0.42
    assert accidentals._SHARP_NCC_MIN == 0.55
    assert accidentals._NATURAL_NCC_MIN == 0.55
