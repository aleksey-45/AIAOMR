"""class-5 整曲拼页：合成重叠帧 + 多帧一致性 + 真实 4 帧 + 阶段接线与缓存。"""

from __future__ import annotations

import json
from pathlib import Path

import numpy as np
import pytest
from PIL import Image

import aiaomr.cli.stage_input as stage_input_module
import aiaomr.score.class5.stitch as stitch_module
from aiaomr.cli.helpers import file_sha256
from aiaomr.cli.stage_input import stage_class5_stitch
from aiaomr.score.class5.align import PageAssembly, SystemBand, align_frames
from aiaomr.score.class5.consensus import build_consensus, frame_shift
from aiaomr.score.class5.stitch import stitch_pages
from tests.fixtures.fakes import make_ctx, save_png
from tests.fixtures.pages import tall_video_page

REAL_FRAMES = Path(r"E:\Bass Guitar\AIAOMR\打上花火")
GAP = 40

#: 合成 4 帧一致性场景：整页 4 个系统（高 1540），每帧 1200 行、错开 170 行；
#: 屏幕固定半透明水印在每帧第 320–380 行（对齐到谱面后随帧移动）。
_FRAME_HEIGHT = 1200
_FRAME_STARTS = (0, 170, 340, 510)
_PAGE_PAD = 1710
_WATERMARK_ROWS = (320, 380)
_NOISE_SIGMA = 8.0
_PAGE_WIDTH = 1400


def _overlapping_frames(tmp_path: Path) -> list[str]:
    """帧 A = 系统 1–3、帧 B = 系统 2–4（重叠 2 个系统）；输入顺序反过来。"""
    arr, bands = tall_video_page()
    frame_a = arr[0:bands[2][1] + 60, :].copy()
    frame_b = arr[bands[1][0] - 60:bands[3][1] + 60, :].copy()
    later = save_png(tmp_path, frame_b, "b.png")
    earlier = save_png(tmp_path, frame_a, "a.png")
    return [later, earlier]


def _aligned(tmp_path: Path) -> tuple[list[str], PageAssembly]:
    frames = _overlapping_frames(tmp_path)
    return frames, align_frames(frames)


def _pixels(path: str) -> np.ndarray:
    with Image.open(path) as image:
        return np.asarray(image.convert("RGB")).copy()


def _sha(path: Path) -> str:
    return file_sha256([str(path)])


def _ctx(input_class: int, out_dir: Path, pages: list[str]):
    return make_ctx(out_dir=out_dir, pages=list(pages),
                    args={"input_class": input_class})


def _stitch_events(ctx) -> list[dict]:
    return [data for _stage, name, data in ctx.reporter.events
            if name == "class5.stitch.done"]


def _mse(left: np.ndarray, right: np.ndarray) -> float:
    delta = left.astype(np.float64) - right.astype(np.float64)
    return float(np.mean(delta * delta))


def _stitched(out_dir: Path, payload: dict) -> np.ndarray:
    return _pixels(str(out_dir / payload["pages"][0]["path"]))


def _synthetic_page() -> tuple[np.ndarray, list[tuple[int, int]]]:
    """高合成页 + 每系统独有的横条（行投影可区分，跨系统不混）。"""
    arr, records = tall_video_page(n_systems=4)
    for index, (top, _bottom) in enumerate(records):
        for k in range(4):
            row = top + 30 + index * 7 + k * 46
            width = 260 + 120 * index + 60 * k
            arr[row:row + 3, 100:100 + width] = 0
    return arr, records


def _manual_assembly(records: list[tuple[int, int]]) -> PageAssembly:
    """按帧序取来源帧：系统 i 的来源帧 = i+1，band 上下界换到该帧坐标（与 align 同口径）。"""
    bands = []
    for index, (top, bottom) in enumerate(records):
        start = _FRAME_STARTS[index]
        bands.append(SystemBand(
            page=1, system=index + 1, printed_first=None, source_frame=index + 1,
            local_id=f"p{index + 1}s{index + 1}", staff_top=float(top),
            staff_bottom=float(bottom - 156), tab_bottom=float(bottom), x0=0.0,
            x1=float(_PAGE_WIDTH), units=1, tab_lines=4,
            band_top=max(0, top - 48 - start),
            band_bottom=min(_FRAME_HEIGHT, bottom + 48 - start)))
    return PageAssembly(bands=tuple(bands), dedupe=(), frame_order=(1, 2, 3, 4),
                        order_source="synthetic")


def _consensus_scene(tmp_path: Path) -> tuple[np.ndarray, list[str], PageAssembly]:
    """4 帧滚动截图：同一高页 + 每帧随机噪声 + 屏幕固定半透明水印。"""
    clean, records = _synthetic_page()
    padded = np.full((_PAGE_PAD, _PAGE_WIDTH), 255, dtype=np.uint8)
    padded[:clean.shape[0]] = clean
    frames = []
    for index, (start, seed) in enumerate(zip(_FRAME_STARTS, (7, 11, 13, 17))):
        gray = padded[start:start + _FRAME_HEIGHT].astype(np.float64)
        gray += np.random.default_rng(seed).normal(0.0, _NOISE_SIGMA, gray.shape)
        wm0, wm1 = _WATERMARK_ROWS
        gray[wm0:wm1] = gray[wm0:wm1] * 0.55 + 90 * 0.45
        frames.append(save_png(tmp_path, np.clip(np.rint(gray), 0, 255).astype(np.uint8),
                               f"frame{index + 1}.png"))
    return clean, frames, _manual_assembly(records)


def _truth_page(clean: np.ndarray, page_bands: list[dict]) -> np.ndarray:
    """按拼页落点从无噪无水印的整页取像素，得到逐像素真值页。"""
    height = int(page_bands[-1]["y"][1]) + int(page_bands[0]["y"][0])
    truth = np.full((height, clean.shape[1], 3), 255, dtype=np.uint8)
    for meta in page_bands:
        source = int(meta["source_frame"]) - 1
        top, bottom = (int(value) for value in meta["source_y"])
        y0, y1 = (int(value) for value in meta["y"])
        truth[y0:y1] = clean[_FRAME_STARTS[source] + top:
                             _FRAME_STARTS[source] + bottom][:, :, None]
    return truth


def test_frame_shift_returns_offset_and_normalized_peak() -> None:
    """一维投影互相关：同内容给出正确位移与接近 1 的峰值，无相关内容峰值低。"""
    rng = np.random.default_rng(5)
    signal = np.convolve(rng.random(160), np.ones(5) / 5, mode="same")
    frame = np.zeros(900, dtype=np.float64)
    frame[137:137 + 160] = signal

    shift, score = frame_shift(signal, frame, min_overlap=1.0)
    assert (shift, round(score, 3)) == (137, 1.0)
    assert frame_shift(signal, frame)[0] == 137  # 默认允许部分重合的路径同样给出正确位移

    unrelated = np.convolve(rng.random(160), np.ones(5) / 5, mode="same")
    _shift, low = frame_shift(unrelated, frame, min_overlap=1.0)
    assert low < 0.5


def test_consensus_suppresses_moving_watermark_and_noise(tmp_path: Path) -> None:
    """4 帧合成：水印/噪声被中值压掉，边缘单帧覆盖带逐像素回退，几何与旧拼页一致。"""
    clean, frames, assembly = _consensus_scene(tmp_path)
    old_dir = tmp_path / "old"
    baseline_payload = stitch_pages(assembly, frames, old_dir, consensus=False)
    payload = stitch_pages(assembly, frames, tmp_path / "new", consensus=True)

    baseline = _stitched(old_dir, baseline_payload)
    consensus = _stitched(tmp_path / "new", payload)
    truth = _truth_page(clean, payload["bands"])
    stats = payload["consensus"]

    assert stats["used"] is True
    assert baseline.shape == consensus.shape == truth.shape
    assert payload["bands"] == baseline_payload["bands"]
    assert payload["pages"] == baseline_payload["pages"]
    assert [item["samples"] for item in stats["bands"]] == [1, 2, 4, 3]
    assert stats["bands"][0]["fallback"] is True
    for item in stats["bands"][1:]:
        assert item["fallback"] is False and item["agreement"] >= 0.85

    first_y = payload["bands"][0]["y"]
    assert np.array_equal(consensus[first_y[0]:first_y[1]],
                          baseline[first_y[0]:first_y[1]])

    baseline_mse, consensus_mse = _mse(baseline, truth), _mse(consensus, truth)
    assert consensus_mse < 0.5 * baseline_mse
    wm0, wm1 = _FRAME_STARTS[2] + _WATERMARK_ROWS[0], _FRAME_STARTS[2] + _WATERMARK_ROWS[1]
    assert _mse(consensus[wm0:wm1], truth[wm0:wm1]) < 0.1 * _mse(
        baseline[wm0:wm1], truth[wm0:wm1])
    third_y = payload["bands"][3]["y"]
    assert _mse(consensus[third_y[0]:third_y[1]], truth[third_y[0]:third_y[1]]) < 0.7 * _mse(
        baseline[third_y[0]:third_y[1]], truth[third_y[0]:third_y[1]])


def test_consensus_falls_back_when_frames_do_not_match(tmp_path: Path) -> None:
    """帧内容互不相同：匹配分数低 → 全部回退来源帧像素，拼页与旧路径逐像素一致。"""
    _clean, records = _synthetic_page()
    assembly = _manual_assembly(records)
    rng = np.random.default_rng(23)
    frames = [save_png(tmp_path, rng.integers(80, 240, size=(_FRAME_HEIGHT, _PAGE_WIDTH),
                                              dtype=np.uint8), f"noise{index + 1}.png")
              for index in range(4)]

    old_dir, new_dir = tmp_path / "old", tmp_path / "new"
    baseline_payload = stitch_pages(assembly, frames, old_dir, consensus=False)
    payload = stitch_pages(assembly, frames, new_dir, consensus=True)
    stats = payload["consensus"]

    assert stats["used"] is True
    assert stats["consensusBands"] == 0
    assert stats["fallbackBands"] == len(assembly.bands)
    assert np.array_equal(_stitched(new_dir, payload), _stitched(old_dir, baseline_payload))


def test_build_consensus_requires_matching_band_metadata(tmp_path: Path) -> None:
    """拼页落点与装配系统带数量不一致 → 抛错（由 stitch 捕获后回退旧拼页）。"""
    _clean, _frames, assembly = _consensus_scene(tmp_path)
    page_bands = [{"source_frame": 1, "source_y": [0, 264], "y": [40, 304]}]
    with pytest.raises(ValueError):
        build_consensus(assembly, _frames, page_bands)


def _raising_consensus(*_args, **_kwargs):
    raise RuntimeError("boom")


def test_stitch_falls_back_to_old_path_when_consensus_raises(
        tmp_path: Path, monkeypatch) -> None:
    """多帧一致性抛异常：拼页照旧写出、像素与旧路径一致，载荷记降级原因（不阻断）。"""
    frames, assembly = _aligned(tmp_path)
    old_dir, new_dir = tmp_path / "old", tmp_path / "new"
    baseline_payload = stitch_pages(assembly, frames, old_dir, consensus=False)
    monkeypatch.setattr(stitch_module, "build_consensus", _raising_consensus)

    payload = stitch_pages(assembly, frames, new_dir, consensus=True)

    assert payload["consensus"]["used"] is False
    assert payload["consensus"]["error"] == "RuntimeError"
    assert np.array_equal(_stitched(new_dir, payload), _stitched(old_dir, baseline_payload))


def test_stage_warns_but_keeps_going_when_consensus_degrades(
        tmp_path: Path, monkeypatch) -> None:
    """一致性拼页降级只发 warning：输入阶段仍成功、拼页照常落盘。"""
    frames, assembly = _aligned(tmp_path)
    out_dir = tmp_path / "out"
    ctx = _ctx(5, out_dir, frames)
    ctx.sha = "sha-degraded"
    ctx.class5_alignment = assembly
    monkeypatch.setattr(stage_input_module, "_CONSENSUS_ENABLED", True)
    monkeypatch.setattr(stitch_module, "build_consensus", _raising_consensus)

    assert stage_class5_stitch(ctx) is True

    degraded = [data for _stage, name, data in ctx.reporter.events
                if name == "class5.stitch.consensus.degraded"]
    assert degraded and degraded[0]["level"] == "warn" and degraded[0]["error"] == "RuntimeError"
    assert ctx.pages == [str(out_dir / "class5-pages" / "page01.png")]
    assert Path(ctx.pages[0]).exists()
    assert _stitch_events(ctx) == [
        {"cached": False, "frames": 2, "pages": 1, "systems": 4}]


def test_stage_writes_page_and_cache_then_resume_hits(tmp_path: Path, monkeypatch) -> None:
    """输入阶段：拼页 + `_cache` 信封；`--resume` 命中不重拼、不重写图，事件标 cached。"""
    frames, assembly = _aligned(tmp_path)
    out_dir = tmp_path / "out"
    ctx = _ctx(5, out_dir, frames)
    ctx.sha = "sha-A"
    ctx.class5_alignment = assembly
    monkeypatch.setattr(stage_input_module, "_CONSENSUS_ENABLED", True)

    assert stage_class5_stitch(ctx) is True

    page = out_dir / "class5-pages" / "page01.png"
    payload = json.loads((out_dir / "class5-stitch.json").read_text(encoding="utf-8"))
    meta = payload["_cache"]
    assert page.exists() and meta["version"] == 4
    assert meta["inputSha256"] == "sha-A" and len(meta["frameShas"]) == 2
    assert payload["systems"] == 4 and payload["frames"] == 2
    assert "consensus" in payload and payload["consensus"]["used"] is True
    assert len(payload["pages"]) == 1 and meta["pageShas"] == [_sha(page)]
    assert ctx.pages == [str(page)] and ctx.sha == _sha(page)
    assert _stitch_events(ctx) == [
        {"cached": False, "frames": 2, "pages": 1, "systems": 4}]

    changed = page.stat().st_mtime_ns
    monkeypatch.setattr(stage_input_module, "stitch_pages",
                        lambda *_a, **_k: pytest.fail("命中缓存不应重拼"))
    second = _ctx(5, out_dir, frames)
    second.sha = "sha-A"
    second.args.resume = True
    second.args.force = []

    assert stage_class5_stitch(second) is True
    assert page.stat().st_mtime_ns == changed
    assert second.pages == [str(page)] and second.sha == _sha(page)
    assert _stitch_events(second) == [
        {"cached": True, "frames": 2, "pages": 1, "systems": 4}]


@pytest.mark.slow
def test_real_hanabi_four_frames_stitch_to_one_page(tmp_path: Path) -> None:
    """真实 4 帧：13 系统拼成 1 页，宽等于帧宽、高超过单帧。"""
    if not all((REAL_FRAMES / f"{index}.png").exists() for index in (1, 2, 3, 4)):
        pytest.skip(f"缺少真实帧：{REAL_FRAMES}")
    frames = [str(REAL_FRAMES / f"{index}.png") for index in (1, 2, 3, 4)]

    assembly = align_frames(frames)
    payload = stitch_pages(assembly, frames, tmp_path / "out")

    assert len(assembly.bands) == 13
    assert payload["systems"] == 13 and payload["frames"] == 4
    assert len(payload["pages"]) == 1
    assert payload["consensus"]["used"] is True
    first = assembly.bands[0]
    old_height = (sum(band.band_bottom - band.band_top for band in assembly.bands)
                  + GAP * (len(assembly.bands) + 1))
    expected_height = old_height + first.band_top  # 首带保留帧顶，多出 band_top 行
    page = tmp_path / "out" / payload["pages"][0]["path"]
    frame_height, frame_width = _pixels(frames[0]).shape[:2]
    stitched = _pixels(str(page))
    assert stitched.shape[:2] == (expected_height, frame_width)
    assert payload["pages"][0]["height"] == expected_height > frame_height
    assert payload["bands"][0]["source_y"] == [0, first.band_bottom]
    assert np.array_equal(stitched[GAP:GAP + first.band_top],
                          _pixels(frames[first.source_frame - 1])[:first.band_top])


def test_scroll_stitch_composes_five_shifted_frames(tmp_path: Path) -> None:
    """5 帧以上优先用图像级滚动拼页：只靠行投影/白缝，不依赖系统带。"""
    import numpy as np
    from PIL import Image

    from aiaomr.score.class5.align import PageAssembly
    from aiaomr.score.class5.stitch import stitch_pages

    rng = np.random.default_rng(7)
    tall = np.full((1400, 900), 245, np.uint8)
    for row in range(40, 1360, 37):
        tall[row:row + 3, 80:820] = 30
        tall[row + 8:row + 11, 150 + int(rng.integers(0, 300)):600] = 60
    frames = []
    for index in range(5):
        path = tmp_path / f"frame{index}.png"
        Image.fromarray(tall[index * 150:index * 150 + 600]).save(path)
        frames.append(str(path))
    assembly = PageAssembly(bands=(), dedupe=(), frame_order=(1, 2, 3, 4, 5),
                            order_source="input")
    payload = stitch_pages(assembly, frames, tmp_path / "out")
    page = tmp_path / "out" / "class5-pages" / "page01.png"
    assert page.exists()
    assert payload["mode"] == "scroll"
    assert payload["scrollOffsets"] == [0, 150, 300, 450, 600]
    assert payload["pages"][0]["height"] > 600
