"""G3a：CuPy 符头批量 NCC 后端与 Candidate 重建（不接线，spec §1.8）。

口径：
- GPU `compute_peaks` 与 CPU `scan_band` 的 **非退化 peak 集合/顺序/重建 Candidate 逐字段一致**
  （score 差 ≤1e-5；两跑逐元素相同）；
- `_COND_STD=0.02` 只作用于 GPU 路径：近零方差窗口不产出候选（CPU 路径不读它）；
- 无 GPU/缺包/显式关闭 → `available()==False`、`create_backend` 抛 ImportError/RuntimeError，
  `compute_peaks` 抛可捕获的 `GpuUnavailable`/`GpuOOM`（G3b 据此回落 CPU，不崩主链路）；
- 模块导入与 `available()` 都不 import cupy（只有真正建后端/算 peaks 才 import）。
"""

from __future__ import annotations

import os
import subprocess
import sys
from pathlib import Path

import numpy as np
import pytest

from aiaomr.score.locate import compute
from aiaomr.score.locate.staff import gpu_backend
from aiaomr.score.locate.staff.head_scan import Band, local_maxima, scan_band
from aiaomr.score.locate.staff.head_templates import HEAD_PEAK_WIN_DEG, templates
from aiaomr.score.locate.staff.raster import ink

ROOT = Path(__file__).resolve().parents[3]
FIXTURES = ROOT / "tests/fixtures/staff"
GPU_PROTO_BANDS = ROOT / "out/tmp/gpu-proto/bands"
ROKUNEN = ROOT / "out/tmp/bench-base/rokunen"
HANABI = ROOT / "out/p1/打上花火"
GALLERY = FIXTURES / "gallery/export/page01.png"


def _gpu_ready() -> bool:
    """测试用 GPU 就绪检查：显式关闭/无 cupy/无设备都返回 False（不抛）。"""
    value = os.environ.get("AIAOMR_GPU")
    if value is not None and value.strip().lower() in {"0", "false", "no", "off"}:
        return False
    try:
        import cupy

        if cupy.cuda.runtime.getDeviceCount() <= 0:
            return False
        cupy.zeros(2, dtype=cupy.float32)
        return True
    except Exception:  # noqa: BLE001 - 无 GPU 一律 skip
        return False


_GPU_READY = _gpu_ready()
gpu = pytest.mark.skipif(not _GPU_READY, reason="no CUDA GPU backend")


# --- 真实 band 构造（与生产同源：band_index + ink） ---------------------------


def _band_from_gray(gray: np.ndarray, system, deg: float) -> tuple[np.ndarray, int, int]:
    from aiaomr.score.locate.staff.head_scan import band_index

    y0, y1, x0, x1 = band_index(system, deg, gray.shape)
    return ink(gray[y0:y1, x0:x1]).astype(np.float32), int(x0), int(y0)


def _band_from_pageset(pageset_path: Path, system_index: int,
                       input_dir: Path | None = None) -> tuple[np.ndarray, int, int, float]:
    from PIL import Image, ImageOps

    from aiaomr.kernel.contracts import PageSet

    pageset = PageSet.model_validate_json(pageset_path.read_text(encoding="utf-8"))
    system_pairs = [(page_index, system) for page_index, page in enumerate(pageset.pages)
                    for system in page.systems]
    page_index, system = system_pairs[system_index]
    image = ImageOps.exif_transpose(Image.open(pageset.pages[page_index].path)).convert("L")
    gray = np.asarray(image, dtype=np.uint8)
    deg = (system.y1 - system.y0) / 4.0
    band, x0, y0 = _band_from_gray(gray, system, deg)
    return band, x0, y0, deg


def _case_names() -> list[str]:
    """真实 band 用例名（只做存在性检查，重活留给测试体内做，CI 无 GPU 时全 skip）。"""
    names = ["nd-fixture:1", "nd-fixture:3"]
    for name in ("band0.npy", "band2.npy"):
        if (GPU_PROTO_BANDS / name).exists():
            names.append(f"nd-proto:{name}")
    if (ROKUNEN / "pageset.json").exists():
        names.append("rokunen:p1s3")
    if (HANABI / "pageset.json").exists():
        names.append("hanabi:p1s1")
    if GALLERY.exists():
        names.append("gallery:p1s1")
    return names


def _load_case(name: str) -> tuple[np.ndarray, float]:
    """按用例名构造真实 band（只在 GPU 测试体内调用）。"""
    kind, label = name.split(":", 1)
    if kind == "nd-fixture":
        from PIL import Image

        gray = np.asarray(Image.open(FIXTURES / f"nd_p1_sys{label}.png").convert("L"),
                          dtype=np.uint8)
        band, _x0, _y0 = _band_from_gray(gray, _synthetic_system_for_band(gray), 35.5)
        return band, 35.5
    if kind == "nd-proto":
        return np.load(GPU_PROTO_BANDS / label).astype(np.float32), 35.5
    if kind == "rokunen":
        band, _x0, _y0, deg = _band_from_pageset(ROKUNEN / "pageset.json", 3)
        return band, deg
    if kind == "hanabi":
        # class-5 页 1 的帧 pageset（f1 / fullband）才有 staffLines；生产 pageset 里没有。
        for base in (ROOT / "out/preview/hanabi/f1",
                     ROOT / "out/preview/hanabi/fullband", HANABI):
            path = base / "pageset.json"
            if not path.exists():
                continue
            try:
                band, _x0, _y0, deg = _band_from_pageset(path, 0)
                return band, deg
            except Exception:  # noqa: BLE001 - 该帧不可用就试下一个
                continue
        pytest.skip("class-5 band 构造失败（缺帧 pageset/图）")
    _pageset, band, deg = _gallery_band()
    if band is None:
        pytest.skip("gallery 真图 band 构造失败")
    return band, deg


def _synthetic_system_for_band(gray: np.ndarray):
    """fixture 是系统条带：默认第 1 条谱线在 30px、线距 12px，覆盖整条带。"""
    from aiaomr.kernel.contracts import MeasureBox, System

    lines = [30.0, 42.0, 54.0, 66.0, 78.0]
    return System(
        id=1, page=0, y0=lines[0], y1=lines[-1], staffLines=lines,
        tabY0=0.0, tabY1=0.0, tabLines=[],
        measures=[MeasureBox(index=1, printed=None, x0=0.0, x1=float(gray.shape[1]),
                             width=float(gray.shape[1]))],
        headerX0=0.0, headerX1=0.0,
    )


def _gallery_band() -> tuple[object, np.ndarray | None, float]:
    from PIL import Image, ImageOps

    from aiaomr.score.locate.page import locate

    try:
        pageset, _images = locate([str(GALLERY)], 3)
    except Exception:  # noqa: BLE001
        return None, None, 0.0
    system = pageset.pages[0].systems[0]
    image = ImageOps.exif_transpose(Image.open(GALLERY)).convert("L")
    gray = np.asarray(image, dtype=np.uint8)
    deg = (system.y1 - system.y0) / 4.0
    band, _x0, _y0 = _band_from_gray(gray, system, deg)
    return pageset, band, deg


# --- CPU 参考：逐模板 scan_band 的 peak 与 Candidate --------------------------


def _cpu_template_peaks(band: np.ndarray, tpls, window: int) -> list[np.ndarray]:
    """CPU 参考：逐模板 cv2.matchTemplate + local_maxima（与 scan_band 同口径）。"""
    import cv2

    peaks: list[np.ndarray] = []
    for _filled, template, floor in tpls:
        height, width = template.shape
        if height >= band.shape[0] or width >= band.shape[1]:
            peaks.append(np.empty((0, 3), np.float32))
            continue
        response = cv2.matchTemplate(band, template, cv2.TM_CCOEFF_NORMED)
        peaks.append(local_maxima(response, window, floor))
    return peaks


def _window_std(band: np.ndarray, height: int, width: int) -> np.ndarray:
    """每个 valid 位置的模板窗口 population std（0..1 灰度口径）。"""
    band64 = band.astype(np.float64)
    rows = band.shape[0] - height + 1
    cols = band.shape[1] - width + 1
    ii1 = np.zeros((band.shape[0] + 1, band.shape[1] + 1))
    ii2 = np.zeros_like(ii1)
    ii1[1:, 1:] = np.cumsum(np.cumsum(band64, axis=0), axis=1)
    ii2[1:, 1:] = np.cumsum(np.cumsum(band64 * band64, axis=0), axis=1)
    s1 = (ii1[height:height + rows, width:width + cols] - ii1[0:rows, width:width + cols]
          - ii1[height:height + rows, 0:cols] + ii1[0:rows, 0:cols])
    s2 = (ii2[height:height + rows, width:width + cols] - ii2[0:rows, width:width + cols]
          - ii2[height:height + rows, 0:cols] + ii2[0:rows, 0:cols])
    variance = np.maximum(s2 - s1 * s1 / (height * width), 0.0) / (height * width)
    return np.sqrt(variance)


def _non_degenerate_cpu_peaks(
    peaks: np.ndarray, band: np.ndarray, template: np.ndarray
) -> np.ndarray:
    """CPU 峰里"窗口标准差不低于 `_COND_STD`"的子集（与 GPU 过滤后可比的那一批）。"""
    if len(peaks) == 0:
        return peaks
    std = _window_std(band, *template.shape)
    ys = peaks[:, 1].astype(int)
    xs = peaks[:, 0].astype(int)
    keep = std[ys, xs] >= gpu_backend._COND_STD
    return peaks[keep]


def _to_candidate_tuple(candidate) -> tuple:
    return (round(candidate.x, 4), round(candidate.y, 4), candidate.template_width,
            candidate.template_height, candidate.filled, round(candidate.score, 5),
            candidate.band)


# --- CPU 可跑（无 GPU 也必跑） -----------------------------------------------


def test_lazy_import_keeps_cupy_out_of_startup_chain() -> None:
    """import 启动链 + gpu_backend + 一次 available() 都不许 import cupy（懒加载门）。"""
    code = (
        "import sys\n"
        "import aiaomr.cli.run\n"
        "from aiaomr.score.locate.staff import gpu_backend\n"
        "import aiaomr.score.locate.compute\n"
        "before = 'cupy' in sys.modules\n"
        "ready = gpu_backend.available()\n"
        "after = 'cupy' in sys.modules\n"
        "print('lazy', before, after, ready)\n"
    )
    env = dict(os.environ)
    env["AIAOMR_GPU"] = "0"
    env["PYTHONPATH"] = str(ROOT / "src") + os.pathsep + env.get("PYTHONPATH", "")
    result = subprocess.run([sys.executable, "-c", code], cwd=str(ROOT),
                            capture_output=True, text=True, timeout=180, env=env)

    assert result.returncode == 0, result.stderr[-800:]
    assert result.stdout.split()[:3] == ["lazy", "False", "False"]


@pytest.mark.parametrize("value", ["0", "false", "no", "off", "OFF"])
def test_available_disabled_by_env(monkeypatch, value: str) -> None:
    monkeypatch.setenv("AIAOMR_GPU", value)

    assert gpu_backend.available() is False


def test_available_disabled_by_visible_devices(monkeypatch) -> None:
    monkeypatch.delenv("AIAOMR_GPU", raising=False)
    monkeypatch.setenv("CUDA_VISIBLE_DEVICES", "-1")

    assert gpu_backend.available() is False


def test_available_false_when_cupy_missing(monkeypatch) -> None:
    monkeypatch.delenv("AIAOMR_GPU", raising=False)
    monkeypatch.delenv("CUDA_VISIBLE_DEVICES", raising=False)
    monkeypatch.setattr(gpu_backend, "_device_visible", lambda: True)
    monkeypatch.setattr(gpu_backend, "_cupy_installed", lambda: False)

    assert gpu_backend.available() is False


def test_create_backend_raises_import_error_without_cupy(monkeypatch) -> None:
    monkeypatch.setitem(sys.modules, "cupy", None)  # import 抛 ImportError
    monkeypatch.setattr(gpu_backend, "_backend_singleton", None)
    monkeypatch.setattr(gpu_backend, "_cupy_module", None)

    with pytest.raises(ImportError):
        gpu_backend.create_backend()


def test_candidates_from_peaks_rebuilds_candidate_fields() -> None:
    """共享重建函数（CPU 也可用）：模板序 × row-major、坐标偏置与 band=0。"""
    tpls = [
        (True, np.zeros((4, 6), np.float32), 0.70),
        (False, np.zeros((3, 5), np.float32), 0.65),
    ]
    peaks = gpu_backend.BasePeaks(
        box=(100, 200), window=3, template_count=2,
        template_index=np.array([0, 0, 1], np.int16),
        y=np.array([2, 7, 1], np.int32),
        x=np.array([3, 1, 4], np.int32),
        score=np.array([0.80, 0.75, 0.66], np.float32),
        borderline=np.array([False, True, False]),
    )

    candidates = gpu_backend.candidates_from_peaks(peaks, tpls, x0=100, y0=200)

    assert [_to_candidate_tuple(item) for item in candidates] == [
        (100 + 3 + (6 - 1) / 2, 200 + 2 + (4 - 1) / 2, 6, 4, True, 0.8, 0),
        (100 + 1 + (6 - 1) / 2, 200 + 7 + (4 - 1) / 2, 6, 4, True, 0.75, 0),
        (100 + 4 + (5 - 1) / 2, 200 + 1 + (3 - 1) / 2, 5, 3, False, 0.66, 0),
    ]


def test_candidates_from_peaks_rejects_payload_mismatch() -> None:
    peaks = gpu_backend.BasePeaks(
        box=(0, 0), window=3, template_count=2,
        template_index=np.array([0], np.int16), y=np.array([1], np.int32),
        x=np.array([1], np.int32), score=np.array([0.9], np.float32),
        borderline=np.array([False]),
    )
    with pytest.raises(gpu_backend.GpuBadPayload):
        gpu_backend.candidates_from_peaks(peaks, [(True, np.zeros((4, 4), np.float32), 0.7)])


def test_cond_std_is_locked_at_002() -> None:
    """`_COND_STD=0.02` 是 GPU 候选条件数下限（待 Lead 登记 detectors.md）。"""
    assert gpu_backend._COND_STD == 0.02


def test_compute_reasons_include_bad_payload() -> None:
    assert compute.REASON_BAD_PAYLOAD == "bad_payload"
    assert compute.REASON_BAD_PAYLOAD in compute.REASONS


# --- GPU 等价（无 GPU skip） -------------------------------------------------


@gpu
@pytest.mark.parametrize("case_name", _case_names())
def test_gpu_peaks_and_candidates_match_cpu(case_name: str) -> None:
    """真实 band：GPU 非退化 peak 集合/顺序 + 重建 Candidate 与 CPU 逐字段一致。"""
    name = case_name
    band, deg = _load_case(name)
    tpls = templates(deg)
    window = int(round(HEAD_PEAK_WIN_DEG * deg))
    floors = np.array([floor for _filled, _tpl, floor in tpls], np.float32)

    gpu_peaks = gpu_backend.compute_peaks(band, tpls, floors, window)
    gpu_candidates = gpu_backend.candidates_from_peaks(gpu_peaks, tpls, x0=0, y0=0)
    cpu_peaks = _cpu_template_peaks(band, tpls, window)

    expected: list[tuple] = []
    total_gpu = 0
    for index, ((filled, template, _floor), cpu) in enumerate(zip(tpls, cpu_peaks)):
        selected = _non_degenerate_cpu_peaks(cpu, band, template)
        ys = selected[:, 1].astype(int)
        xs = selected[:, 0].astype(int)
        scores = selected[:, 2].astype(np.float32)
        mask = gpu_peaks.template_index == index
        assert np.array_equal(gpu_peaks.y[mask], ys), f"{name} 模板 {index} peak 顺序/集合不一致"
        assert np.array_equal(gpu_peaks.x[mask], xs), f"{name} 模板 {index} peak 顺序/集合不一致"
        assert np.allclose(gpu_peaks.score[mask], scores, atol=1e-5, rtol=0), name
        total_gpu += int(mask.sum())
        for y, x, score in zip(ys, xs, scores):
            height, width = template.shape
            expected.append((x + (width - 1) / 2.0, y + (height - 1) / 2.0,
                             width, height, bool(filled), float(score), 0))
    assert len(gpu_candidates) == total_gpu == len(expected)
    for got, want in zip(gpu_candidates, expected):
        assert (round(got.x, 4), round(got.y, 4), got.template_width, got.template_height,
                got.filled, got.band) == (round(want[0], 4), round(want[1], 4), want[2],
                                          want[3], want[4], 0)
        assert got.score == pytest.approx(want[5], abs=1e-5)


@gpu
def test_gpu_peaks_are_deterministic() -> None:
    band, deg = _load_case(_case_names()[0])
    tpls = templates(deg)
    window = int(round(HEAD_PEAK_WIN_DEG * deg))
    floors = np.array([floor for _filled, _tpl, floor in tpls], np.float32)

    first = gpu_backend.compute_peaks(band, tpls, floors, window)
    second = gpu_backend.compute_peaks(band, tpls, floors, window)

    for field in ("template_index", "y", "x", "score", "borderline"):
        assert np.array_equal(getattr(first, field), getattr(second, field)), field


@gpu
def test_borderline_flag_and_exact_recheck() -> None:
    """borderline 标记 = |score-floor| ≤2e-3；复核函数给出 cv2 精确分数。"""
    band, deg = _load_case(_case_names()[0])
    tpls = templates(deg)
    window = int(round(HEAD_PEAK_WIN_DEG * deg))
    floors = np.array([floor for _filled, _tpl, floor in tpls], np.float32)

    peaks = gpu_backend.compute_peaks(band, tpls, floors, window)
    floor_of = floors[peaks.template_index]
    expected_borderline = np.abs(peaks.score - floor_of) <= 2e-3
    assert np.array_equal(peaks.borderline, expected_borderline)

    exact = gpu_backend.recheck_borderline(band, tpls, peaks, borderline_band=1e9)
    cpu_peaks = _cpu_template_peaks(band, tpls, window)
    cpu_scores = {index: {(int(x), int(y)): float(score)
                          for x, y, score in cpu_peaks[index]}
                  for index in range(len(tpls))}
    for template_index, y, x, score in zip(peaks.template_index, peaks.y, peaks.x, exact):
        want = cpu_scores[int(template_index)][(int(x), int(y))]
        assert score == pytest.approx(want, abs=1e-6)


@gpu
def test_cond_std_rejects_near_zero_variance_noise() -> None:
    """近零方差带：CPU cv2 会因 NCC 病态报峰，GPU 侧 `_COND_STD` 过滤后不产出。"""
    rng = np.random.default_rng(20261109)
    quiet = (0.5 + rng.normal(0.0, 0.01, size=(520, 520))).clip(0, 1).astype(np.float32)
    loud = (0.5 + rng.normal(0.0, 0.05, size=(520, 520))).clip(0, 1).astype(np.float32)
    tpls = [(True, quiet[100:120, 100:130].copy(), 0.30),
            (True, loud[200:220, 200:230].copy(), 0.30)]
    floors = np.array([0.30, 0.30], np.float32)

    quiet_peaks = gpu_backend.compute_peaks(quiet, tpls, floors, window=5)
    loud_peaks = gpu_backend.compute_peaks(loud, tpls, floors, window=5)
    cpu_quiet = _cpu_template_peaks(quiet, tpls, 5)

    assert quiet_peaks.score.size == 0, "近零方差窗口不许产出候选（NCC 病态）"
    assert loud_peaks.score.size > 0
    assert sum(len(peaks) for peaks in cpu_quiet) > 0, "CPU 路径本来会报病态峰（对照组）"


# --- GPU 性能自测（报告用，不算门） ------------------------------------------


@gpu
def test_gpu_peak_matches_g1_band_from_proto() -> None:
    """G1 已核对过的 ND band0：非退化 peak 数与 CPU 一致（111/111 回归）。"""
    path = GPU_PROTO_BANDS / "band0.npy"
    if not path.exists():
        pytest.skip("缺 out/tmp/gpu-proto/bands/band0.npy")
    band = np.load(path).astype(np.float32)
    tpls = templates(35.5)
    window = int(round(HEAD_PEAK_WIN_DEG * 35.5))
    floors = np.array([floor for _filled, _tpl, floor in tpls], np.float32)

    peaks = gpu_backend.compute_peaks(band, tpls, floors, window)
    cpu_peaks = _cpu_template_peaks(band, tpls, window)
    expected = sum(len(_non_degenerate_cpu_peaks(cpu, band, tpl[1]))
                   for cpu, tpl in zip(cpu_peaks, tpls))

    assert peaks.score.size == expected
