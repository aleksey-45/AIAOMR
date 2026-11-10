"""`locate/page.py` + `locate/staff/headers.py`：谱号区右界（headerX1）定位。

真实谱页（NIGHT DANCER / gallery 导出，deg = 35.5）的谱号区 = 谱号 + 调号 + 首系统拍号，
实测宽 6.7–9.4 格；旧公式 `headerX0 + clamp(4×deg, 40, 100)` 会取到系统起始竖线，
把谱号上半当符头（gallery 30 个系统各多 1 个假符头）。这里用合成图（矩形块当字形）
测"覆盖到最后一个 header 字形右侧、且不越过第一个内容字形"以及无字形时的回退。
"""

from __future__ import annotations

from pathlib import Path

import numpy as np
import pytest
from PIL import Image, ImageOps

from aiaomr.kernel.contracts import MeasureBox
from aiaomr.score.locate import page
from aiaomr.score.locate.staff import headers
from tests.fixtures.pages import paint_block, staff_page, staff_system

DEG = 20.0
LINES = [100.0, 120.0, 140.0, 160.0, 180.0]
BOX_X0 = 80.0
BOX_X1 = 680.0


def _page(width: int = 700, height: int = 280) -> np.ndarray:
    return staff_page(width, height, lines=LINES, x_range=(BOX_X0, BOX_X1))


def _system():
    return staff_system(lines=LINES, boxes=((BOX_X0, BOX_X1),),
                        header_x0=BOX_X0, header_x1=BOX_X1)


def _draw_header_glyphs(arr: np.ndarray) -> tuple[float, float]:
    """画 谱号(1.0–2.0 格) + 调号(2.2–2.9) + 拍号(3.1–4.5) + 第一个内容字形(8.0–9.0)。

    返回 (最后一个 header 字形的右缘, 第一个内容字形的左缘)，供断言用。
    """
    x0 = BOX_X0
    paint_block(arr, x0 + 1.0 * DEG, LINES[0] - 0.3 * DEG, x0 + 2.0 * DEG, LINES[-1] + 0.3 * DEG)
    paint_block(arr, x0 + 2.2 * DEG, LINES[0] + 0.5 * DEG, x0 + 2.9 * DEG, LINES[-1] - 0.5 * DEG)
    paint_block(arr, x0 + 3.1 * DEG, LINES[0] - 0.3 * DEG, x0 + 4.5 * DEG, LINES[-1] + 0.3 * DEG)
    header_right = x0 + 4.5 * DEG
    content_left = x0 + 8.0 * DEG
    paint_block(arr, content_left, LINES[0] + 0.5 * DEG, x0 + 9.0 * DEG, LINES[-1] - 0.5 * DEG)
    return header_right, content_left


def test_header_x1_covers_header_glyphs_but_not_first_content() -> None:
    """headerX1 落在"最后一个 header 字形右缘（含小 pad）"与"第一个内容字形"之间。"""
    arr = _page()
    header_right, content_left = _draw_header_glyphs(arr)

    detected = headers.find_header_x1(arr, _system(), DEG)

    assert header_right <= detected <= header_right + 1.0 * DEG, detected
    assert detected < content_left, detected


def test_header_x1_ignores_text_above_staff() -> None:
    """谱表上方的印刷小节号/段落文字不是 header 字形：y 带只取谱线上下各半格。"""
    arr = _page()
    header_right, content_left = _draw_header_glyphs(arr)
    # 谱线上方一格以上的文字块，x 紧挨 header 右缘：不许并进 header 串。
    paint_block(arr, header_right + 0.2 * DEG, LINES[0] - 1.5 * DEG,
           header_right + 1.2 * DEG, LINES[0] - 0.7 * DEG)

    detected = headers.find_header_x1(arr, _system(), DEG)

    assert detected is not None
    assert detected <= header_right + 1.0 * DEG, detected
    assert detected < content_left, detected


def test_locate_page_sets_header_x1_from_detected_glyphs(
    monkeypatch: pytest.MonkeyPatch,
) -> None:
    """page.py 用 header 字形串的右缘当 headerX1，且不越过第一个内容字形。"""
    arr = _page()
    header_right, content_left = _draw_header_glyphs(arr)
    system = _system()
    monkeypatch.setattr(page, "load_page", lambda path: (Image.new("RGB", (700, 280), "white"), arr))
    monkeypatch.setattr(page, "find_systems", lambda *args, **kwargs: [system])
    monkeypatch.setattr(
        page, "find_bars",
        lambda arr, system, deg, **kwargs: [MeasureBox(index=1, printed=None,
                                                       x0=BOX_X0, x1=BOX_X1,
                                                       width=BOX_X1 - BOX_X0)],
    )

    located, _image = page.locate_page("synthetic.png")

    assert located.systems[0].headerX0 == BOX_X0
    assert header_right <= located.systems[0].headerX1 <= header_right + 1.0 * DEG
    assert located.systems[0].headerX1 < content_left


def test_locate_page_falls_back_to_old_strip_formula(
    monkeypatch: pytest.MonkeyPatch,
) -> None:
    """找不到 header 字形时不抛异常，回退旧公式：min(box.x1, headerX0 + clamp(4deg,40,100))。"""
    arr = _page()  # 只有谱线，没有 header 字形
    system = _system()
    monkeypatch.setattr(page, "load_page", lambda path: (Image.new("RGB", (700, 280), "white"), arr))
    monkeypatch.setattr(page, "find_systems", lambda *args, **kwargs: [system])
    monkeypatch.setattr(
        page, "find_bars",
        lambda arr, system, deg, **kwargs: [MeasureBox(index=1, printed=None,
                                                       x0=BOX_X0, x1=BOX_X1,
                                                       width=BOX_X1 - BOX_X0)],
    )

    located, _image = page.locate_page("synthetic.png")

    strip = min(100.0, max(40.0, 4.0 * DEG))
    assert located.systems[0].headerX0 == BOX_X0
    assert located.systems[0].headerX1 == pytest.approx(min(BOX_X1, BOX_X0 + strip))


@pytest.mark.parametrize(
    ("name", "value"),
    [
        ("_HEADER_BAND_PAD_DEG", 0.5),
        ("_HEADER_MAX_DEG", 10.5),
        ("_HEADER_START_GAP_DEG", 2.0),
        ("_HEADER_JOIN_GAP_DEG", 1.1),
        ("_HEADER_END_PAD_DEG", 0.4),
        ("_HEADER_MIN_AREA_DEG2", 0.02),
        ("_HEADER_LINE_ROW_PAD_PX", 1),
    ],
)
def test_header_constants_are_locked(name: str, value: object) -> None:
    """§5.2 登记的固定常量必须逐字锁住，改阈值先改规格。"""
    assert getattr(headers, name) == value


def test_detection_gray_ignores_colored_overlays() -> None:
    """视频进度条/高亮底色是有彩度的覆盖物，不能当墨迹；黑色谱线保留。"""
    from PIL import Image

    from aiaomr.score.locate.page import detection_gray

    image = Image.new("RGB", (60, 40), (255, 255, 255))
    pixels = image.load()
    for x in range(60):
        pixels[x, 20] = (0, 0, 0)          # 黑谱线
    for y in range(40):
        pixels[10, y] = (146, 184, 196)    # 蓝色进度条（彩度 50）
    for x in range(30, 50):
        for y in range(0, 15):
            pixels[x, y] = (238, 238, 190)  # 黄色高亮底色（彩度 48）

    gray = detection_gray(image)

    assert gray[20, 0] < 60          # 黑线仍是墨
    assert gray[5, 10] == 255        # 蓝线不是墨
    assert gray[5, 35] == 255        # 高亮底色不是墨


REAL_PAGE = Path(__file__).resolve().parents[3] / "tests/fixtures/staff/gallery/export/page01.png"


def _write_synthetic_pages(tmp_path, count: int = 3) -> list[str]:
    """写 count 张同构的合成单系统页（每页 3 个小节），供多页 locate 对比。"""
    from tests.fixtures.pages import one_system_page

    paths: list[str] = []
    for index in range(count):
        arr, _bands = one_system_page(bars=(60, 500, 940, 1380))
        path = tmp_path / f"synthetic_{index}.png"
        Image.fromarray(arr).save(path)
        paths.append(str(path))
    return paths


def test_parallel_locate_matches_serial(tmp_path, monkeypatch: pytest.MonkeyPatch) -> None:
    """多页并行与串行必须逐字段一致：页顺序、page_index、跨页小节编号都不许变。"""
    paths = _write_synthetic_pages(tmp_path)
    serial_pageset, serial_images = page._locate_serial(paths, 3)

    used: list[object] = []
    real_pool = page.ThreadPoolExecutor

    class RecordingPool(real_pool):  # type: ignore[misc, valid-type]
        def __init__(self, *args, **kwargs):
            used.append(args)
            super().__init__(*args, **kwargs)

    monkeypatch.setattr(page, "ThreadPoolExecutor", RecordingPool)
    parallel_pageset, parallel_images = page.locate(paths, 3)

    assert used, "多页时必须走并行路径，而不是静默回退串行"
    assert parallel_pageset.model_dump() == serial_pageset.model_dump()
    assert len(parallel_images) == len(serial_images) == len(paths)


# --- T12：PNG 快解（imagecodecs 懒加载，像素以 PIL 为准） --------------------

ROOT = Path(__file__).resolve().parents[3]


def _pil_rgb(path: Path) -> Image.Image:
    return ImageOps.exif_transpose(Image.open(path)).convert("RGB")


@pytest.mark.slow
def test_png_decode_matches_pil_pixels() -> None:
    """真图：imagecodecs 快解与 PIL 路径逐像素相等（RGB 与 L 全链路）。"""
    fast = page._fast_png_image(str(REAL_PAGE))
    assert fast is not None, "PNG 快解路径没生效（缺包/回落会掩盖等价性）"

    image, gray = page.load_page(str(REAL_PAGE))
    reference = _pil_rgb(REAL_PAGE)

    assert np.array_equal(np.asarray(image), np.asarray(reference))
    assert np.array_equal(gray, page.detection_gray(reference))
    assert np.array_equal(np.asarray(image.convert("L")), np.asarray(reference.convert("L")))


