"""`locate/page.py` + `locate/staff/headers.py`：谱号区右界（headerX1）定位。

真实谱页（NIGHT DANCER / gallery 导出，deg = 35.5）的谱号区 = 谱号 + 调号 + 首系统拍号，
实测宽 6.7–9.4 格；旧公式 `headerX0 + clamp(4×deg, 40, 100)` 会取到系统起始竖线，
把谱号上半当符头（gallery 30 个系统各多 1 个假符头）。这里用合成图（矩形块当字形）
测"覆盖到最后一个 header 字形右侧、且不越过第一个内容字形"以及无字形时的回退。
"""

from __future__ import annotations

import os
import subprocess
import sys
from pathlib import Path

import numpy as np
import pytest
from PIL import Image, ImageOps

from aiaomr.kernel.contracts import MeasureBox, System
from aiaomr.score.locate import page, preprocess
from aiaomr.score.locate.staff import headers

DEG = 20.0
LINES = [100.0, 120.0, 140.0, 160.0, 180.0]
BOX_X0 = 80.0
BOX_X1 = 680.0


def _page(width: int = 700, height: int = 280) -> np.ndarray:
    """白底 + 五条谱线（从系统边线 BOX_X0 开始画到盒右界附近）。"""
    arr = np.full((height, width), 255, dtype=np.uint8)
    for line in LINES:
        row = int(round(line))
        arr[row : row + 1, int(BOX_X0) : int(BOX_X1)] = 0
    return arr


def _block(arr: np.ndarray, x0: float, y0: float, x1: float, y1: float) -> None:
    """画一个实心矩形块当字形（用 deg 换算外围坐标，不写绝对像素魔数）。"""
    arr[int(round(y0)) : int(round(y1)), int(round(x0)) : int(round(x1))] = 0


def _system() -> System:
    return System(
        id=1,
        page=0,
        y0=LINES[0],
        y1=LINES[-1],
        staffLines=list(LINES),
        tabY0=0.0,
        tabY1=0.0,
        tabLines=[],
        measures=[MeasureBox(index=1, printed=None, x0=BOX_X0, x1=BOX_X1, width=BOX_X1 - BOX_X0)],
        headerX0=BOX_X0,
        headerX1=BOX_X1,
    )


def _draw_header_glyphs(arr: np.ndarray) -> tuple[float, float]:
    """画 谱号(1.0–2.0 格) + 调号(2.2–2.9) + 拍号(3.1–4.5) + 第一个内容字形(8.0–9.0)。

    返回 (最后一个 header 字形的右缘, 第一个内容字形的左缘)，供断言用。
    """
    x0 = BOX_X0
    _block(arr, x0 + 1.0 * DEG, LINES[0] - 0.3 * DEG, x0 + 2.0 * DEG, LINES[-1] + 0.3 * DEG)
    _block(arr, x0 + 2.2 * DEG, LINES[0] + 0.5 * DEG, x0 + 2.9 * DEG, LINES[-1] - 0.5 * DEG)
    _block(arr, x0 + 3.1 * DEG, LINES[0] - 0.3 * DEG, x0 + 4.5 * DEG, LINES[-1] + 0.3 * DEG)
    header_right = x0 + 4.5 * DEG
    content_left = x0 + 8.0 * DEG
    _block(arr, content_left, LINES[0] + 0.5 * DEG, x0 + 9.0 * DEG, LINES[-1] - 0.5 * DEG)
    return header_right, content_left


def test_header_x1_covers_header_glyphs_but_not_first_content() -> None:
    """headerX1 落在"最后一个 header 字形右缘（含小 pad）"与"第一个内容字形"之间。"""
    arr = _page()
    header_right, content_left = _draw_header_glyphs(arr)

    detected = headers.find_header_x1(arr, _system(), DEG)

    assert detected is not None
    assert header_right <= detected <= header_right + 1.0 * DEG, detected
    assert detected < content_left, detected


def test_header_x1_ignores_text_above_staff() -> None:
    """谱表上方的印刷小节号/段落文字不是 header 字形：y 带只取谱线上下各半格。"""
    arr = _page()
    header_right, content_left = _draw_header_glyphs(arr)
    # 谱线上方一格以上的文字块，x 紧挨 header 右缘：不许并进 header 串。
    _block(arr, header_right + 0.2 * DEG, LINES[0] - 1.5 * DEG,
           header_right + 1.2 * DEG, LINES[0] - 0.7 * DEG)

    detected = headers.find_header_x1(arr, _system(), DEG)

    assert detected is not None
    assert detected <= header_right + 1.0 * DEG, detected
    assert detected < content_left, detected


def test_header_x1_returns_none_without_header_glyphs() -> None:
    """谱号区里什么字形都没有时返回 None，交给 page.py 回退旧公式（不许抛异常）。"""
    assert headers.find_header_x1(_page(), _system(), DEG) is None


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


def test_locate_page_ignores_colored_vertical_line_in_tab_band(tmp_path) -> None:
    """穿过 TAB 带的彩色竖线（播放器进度条）不能把小节切错。"""
    from PIL import Image

    from aiaomr.kernel.contracts import System
    from aiaomr.score.locate.page import locate_page
    from tests.fixtures.pages import one_system_page, system_of

    arr, bands = one_system_page(bars=(60, 500, 940, 1380))
    system = system_of(bands, tab_spacing=18)
    rgb = np.stack([arr, arr, arr], axis=2).copy()
    for y in range(int(bands[1]), int(bands[3])):
        rgb[y, 300] = (146, 184, 196)  # 彩色竖线，不是黑墨
    path = tmp_path / "colored_cursor.png"
    Image.fromarray(rgb).save(path)

    page, _image = locate_page(str(path))

    assert len(page.systems) == 1
    boxes = page.systems[0].measures
    assert len(boxes) == 3
    assert [round(box.x0) for box in boxes] == [60, 500, 940]


REAL_PAGE = Path(__file__).resolve().parents[3] / "tests/fixtures/staff/gallery/export/page01.png"


def _legacy_ptp_detection_gray(image: Image.Image) -> np.ndarray:
    """修复前的旧实现：彩度用 `np.ptp(rgb, axis=2)` 沿末轴归约（34.8 MP 页上 1.37–1.42 s）。"""
    rgb = np.asarray(image.convert("RGB"))
    chroma = np.ptp(rgb, axis=2)
    gray = np.asarray(image.convert("L")).copy()
    gray[chroma > page._CHROMA_MAX] = 255
    return gray


def _random_rgb_image() -> Image.Image:
    """随机彩页 + 无彩下半页 + 彩度 40/41 边界像素（覆盖阈值比较的两侧）。"""
    rng = np.random.default_rng(20261109)
    rgb = rng.integers(0, 256, size=(40, 30, 3), dtype=np.uint8)
    rgb[20:] = np.repeat(rgb[20:, :, :1], 3, axis=2)
    rgb[0, 0] = (100, 140, 140)    # 彩度 40：仍算墨迹（阈值用 >）
    rgb[0, 1] = (100, 141, 140)    # 彩度 41：当彩色覆盖物
    rgb[0, 2] = (0, 0, 0)          # 纯黑
    rgb[0, 3] = (255, 255, 255)    # 纯白
    return Image.fromarray(rgb, mode="RGB")


def _real_page_image() -> Image.Image:
    """真实谱页（RGBA，4960×7015 = 34.8 MP）：生产口径的逐位等价证据。"""
    return Image.open(REAL_PAGE)


@pytest.mark.parametrize(
    "factory",
    [
        pytest.param(_random_rgb_image, id="random-rgb"),
        pytest.param(_real_page_image, id="real-page", marks=pytest.mark.slow),
    ],
)
def test_detection_gray_matches_legacy_formula(factory) -> None:
    """新通道式 `maximum/minimum` 归约必须与旧 `np.ptp` 逐像素相等（随机彩页 + 真图）。"""
    image = factory()

    modern = page.detection_gray(image)
    legacy = _legacy_ptp_detection_gray(image)

    assert modern.dtype == np.uint8
    assert np.array_equal(modern, legacy)


def test_detection_gray_handles_rgb_input() -> None:
    """mode=RGB 输入不再多做一次 `convert("RGB")` 拷贝：结果与转换路径逐字节一致。"""
    image = _random_rgb_image()
    assert image.mode == "RGB"

    direct = page.detection_gray(image)
    converted = page.detection_gray(image.convert("RGB"))

    assert np.array_equal(direct, converted)
    assert np.array_equal(direct, _legacy_ptp_detection_gray(image))


def test_detection_gray_avoids_slow_ptp_reduction(monkeypatch: pytest.MonkeyPatch) -> None:
    """性能守卫：彩度不许再用 `np.ptp` 沿末轴归约（34.8 MP 上 1.37–1.42 s，通道式 0.105–0.114 s）。"""
    image = _random_rgb_image()
    expected = _legacy_ptp_detection_gray(image)

    def forbidden(*args, **kwargs):
        raise AssertionError("detection_gray 又用了慢的 np.ptp 末轴归约")

    monkeypatch.setattr(np, "ptp", forbidden)
    assert np.array_equal(page.detection_gray(image), expected)


def test_locate_page_computes_adaptive_cut_once(
    tmp_path, monkeypatch: pytest.MonkeyPatch
) -> None:
    """一页只算一次行分割阈值：locate 把它传给系统/小节/谱号区三步（不许每系统重算）。"""
    from tests.fixtures.pages import one_system_page

    arr, _bands = one_system_page(bars=(60, 500, 940, 1380))
    path = tmp_path / "one_system.png"
    Image.fromarray(arr).save(path)
    calls: list[tuple[int, ...]] = []
    real_cut = preprocess.adaptive_cut

    def counting_cut(image: np.ndarray) -> float:
        calls.append(image.shape)
        return real_cut(image)

    monkeypatch.setattr(preprocess, "adaptive_cut", counting_cut)
    located, _image = page.locate_page(str(path))

    assert located.systems, "合成页必须定位出系统，否则计数没有意义"
    assert len(calls) == 1, f"locate_page 一页应只算一次 adaptive_cut，实际 {len(calls)} 次"


def test_cut_parameter_is_equivalent_to_internal_default() -> None:
    """传 `cut` 与不传（函数内部自算）必须得到同一结果：缓存阈值不改变定位语义。"""
    from aiaomr.score.locate.system import find_systems
    from aiaomr.score.locate.tab.bars import find_bars
    from tests.fixtures.pages import one_system_page, system_of

    arr, bands = one_system_page(bars=(60, 500, 940, 1380))
    cut = preprocess.adaptive_cut(arr)

    assert preprocess.line_runs(arr, cut=cut) == preprocess.line_runs(arr)
    assert preprocess.ink_extents(arr, cut=cut) == preprocess.ink_extents(arr)
    assert find_systems(arr, arr.shape[1], cut=cut) == find_systems(arr, arr.shape[1])

    system = system_of(bands, tab_spacing=18)
    assert find_bars(arr, system, deg=12.0, cut=cut) == find_bars(arr, system, deg=12.0)

    system.measures = find_bars(arr, system, deg=12.0)
    assert headers.find_header_x1(
        arr, system, 12.0, cut=cut
    ) == headers.find_header_x1(arr, system, 12.0)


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


def test_locate_falls_back_when_parallel_fails(
    tmp_path, monkeypatch: pytest.MonkeyPatch
) -> None:
    """线程池启动失败时回退串行：结果仍正确，不抛异常、不半途失败。"""
    paths = _write_synthetic_pages(tmp_path)
    expected, expected_images = page._locate_serial(paths, 3)

    def broken_pool(*args, **kwargs):
        raise RuntimeError("线程池不可用")

    monkeypatch.setattr(page, "ThreadPoolExecutor", broken_pool)
    actual, actual_images = page.locate(paths, 3)

    assert actual.model_dump() == expected.model_dump()
    assert len(actual_images) == len(expected_images) == len(paths)


def test_locate_single_page_skips_thread_pool(
    tmp_path, monkeypatch: pytest.MonkeyPatch
) -> None:
    """只有一页时线程池没有收益，直接走串行（不创建线程池）。"""
    paths = _write_synthetic_pages(tmp_path, count=1)
    expected, _images = page._locate_serial(paths, 3)

    def broken_pool(*args, **kwargs):
        raise AssertionError("单页不该创建线程池")

    monkeypatch.setattr(page, "ThreadPoolExecutor", broken_pool)
    actual, _actual_images = page.locate(paths, 3)

    assert actual.model_dump() == expected.model_dump()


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


@pytest.mark.parametrize("mode", ["RGB", "RGBA", "L"])
def test_fast_png_decode_matches_pil_for_modes(tmp_path, mode: str) -> None:
    """8 位 RGB/RGBA/L PNG：快解数组与 PIL 解码逐像素相等，转 RGB 后也相等。"""
    shape = (37, 29) if mode == "L" else (37, 29, len(mode))
    array = np.random.default_rng(20261109).integers(0, 256, size=shape, dtype=np.uint8)
    path = tmp_path / f"page_{mode}.png"
    Image.fromarray(array).save(path)

    fast = page._fast_png_image(str(path))
    assert fast is not None
    assert np.array_equal(np.asarray(fast), np.asarray(Image.open(path)))
    assert np.array_equal(
        np.asarray(page.load_rgb_image(str(path))), np.asarray(_pil_rgb(path)))


def test_png_decode_falls_back_to_pil_without_imagecodecs(
    tmp_path, monkeypatch: pytest.MonkeyPatch
) -> None:
    """缺包（import 失败）回落 PIL：不抛异常、像素与 PIL 路径一致。"""
    monkeypatch.setitem(sys.modules, "imagecodecs", None)
    array = np.random.default_rng(1).integers(0, 256, size=(25, 19, 3), dtype=np.uint8)
    path = tmp_path / "page.png"
    Image.fromarray(array).save(path)

    assert page._fast_png_image(str(path)) is None
    assert np.array_equal(
        np.asarray(page.load_rgb_image(str(path))), np.asarray(_pil_rgb(path)))


def test_png_with_exif_uses_pil_path(tmp_path) -> None:
    """PNG 带 EXIF 方向时不用快解（方向语义以 PIL 的 `exif_transpose` 为准）。"""
    exif = Image.Exif()
    exif[0x0112] = 6
    path = tmp_path / "exif.png"
    Image.new("RGB", (30, 20), "white").save(path, exif=exif)

    assert page._fast_png_image(str(path)) is None
    assert np.array_equal(
        np.asarray(page.load_rgb_image(str(path))), np.asarray(_pil_rgb(path)))


def test_imagecodecs_import_is_lazy() -> None:
    """启动链（cli.run/stage_locate）不 import imagecodecs；第一次 PNG 解码才 import。"""
    code = (
        "import sys\n"
        "import aiaomr.cli.run\n"
        "import aiaomr.cli.stage_locate\n"
        "before = 'imagecodecs' in sys.modules\n"
        "from aiaomr.score.locate.page import load_page\n"
        "after_import = 'imagecodecs' in sys.modules\n"
        "load_page(sys.argv[1])\n"
        "print(before, after_import, 'imagecodecs' in sys.modules)\n"
    )
    env = dict(os.environ)
    env["PYTHONPATH"] = str(ROOT / "src") + os.pathsep + env.get("PYTHONPATH", "")
    result = subprocess.run(
        [sys.executable, "-c", code, str(REAL_PAGE)],
        cwd=str(ROOT), capture_output=True, text=True, timeout=180, env=env)

    assert result.returncode == 0, result.stderr[-800:]
    assert result.stdout.split() == ["False", "False", "True"], result.stdout
