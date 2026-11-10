"""class-5 整曲拼页：合成重叠帧 + 真实 4 帧 + 阶段接线与缓存。"""

from __future__ import annotations

import json
from pathlib import Path
from types import SimpleNamespace

import numpy as np
import pytest
from PIL import Image

import aiaomr.cli.stage_input as stage_input_module
from aiaomr.cli.helpers import file_sha256
from aiaomr.cli.stage_input import stage_class5_stitch
from aiaomr.score.class5.align import PageAssembly, align_frames
from aiaomr.score.class5.stitch import stitch_pages
from tests.fixtures.pages import page_with_systems

REAL_FRAMES = Path(r"E:\Bass Guitar\AIAOMR\打上花火")
GAP = 40


def _tall_page(n_systems: int = 5, width: int = 1400, deg: int = 12):
    """一张高合成页：每系统 5+4 条线，逐系统不同的小节线相位与符头块（补丁可区分）。"""
    height = 60 + n_systems * 320 + 200
    arr = page_with_systems(n_systems, width=width, height=height, deg=deg)
    bands: list[tuple[int, int]] = []
    y = 60
    for index in range(n_systems):
        tab_top = y + 4 * deg + 54
        tab_bottom = tab_top + 3 * 18
        bands.append((y, tab_bottom))
        for x in range(100 + (index * 23) % 80, width - 100, 200):
            arr[y:tab_bottom + 1, x] = 0
        for k in range(6):
            left = 150 + 200 * k + (index * 13) % 40
            top = y + int(1.2 * deg)
            arr[top:top + 8, left:left + 26] = 0
        y = tab_bottom + 160
    return arr, bands


def _save(tmp_path: Path, name: str, arr: np.ndarray) -> str:
    path = tmp_path / name
    Image.fromarray(arr).convert("RGB").save(path)
    return str(path)


def _overlapping_frames(tmp_path: Path) -> list[str]:
    """帧 A = 系统 1–3、帧 B = 系统 2–4（重叠 2 个系统）；输入顺序反过来。"""
    arr, bands = _tall_page()
    frame_a = arr[0:bands[2][1] + 60, :].copy()
    frame_b = arr[bands[1][0] - 60:bands[3][1] + 60, :].copy()
    later = _save(tmp_path, "b.png", frame_b)
    earlier = _save(tmp_path, "a.png", frame_a)
    return [later, earlier]


def _aligned(tmp_path: Path) -> tuple[list[str], PageAssembly]:
    frames = _overlapping_frames(tmp_path)
    return frames, align_frames(frames)


def _pixels(path: str) -> np.ndarray:
    with Image.open(path) as image:
        return np.asarray(image.convert("RGB")).copy()


def _sha(path: Path) -> str:
    return file_sha256([str(path)])


def test_synthetic_overlapping_frames_stitch_in_band_order(tmp_path: Path) -> None:
    """合成重叠帧：首带保留帧顶、其余带按装配顺序堆叠，白缝 40，像素不改，两次逐字节相同。"""
    frames, assembly = _aligned(tmp_path)
    assert len(assembly.bands) == 4

    payload = stitch_pages(assembly, frames, tmp_path / "out")
    page_path = tmp_path / "out" / payload["pages"][0]["path"]
    stitched = _pixels(str(page_path))
    tops = [0] + [band.band_top for band in assembly.bands[1:]]
    heights = [band.band_bottom - top
               for band, top in zip(assembly.bands, tops)]
    width = max(_pixels(path).shape[1] for path in frames)
    assert stitched.shape[:2] == (sum(heights) + GAP * (len(heights) + 1), width)
    assert payload["systems"] == 4 and payload["frames"] == 2
    assert payload["gapPx"] == GAP
    assert [item["source_frame"] for item in payload["bands"]] == [
        band.source_frame for band in assembly.bands]

    sources = {index + 1: _pixels(path) for index, path in enumerate(frames)}
    first = assembly.bands[0]
    assert (stitched[:GAP] == 255).all() and (stitched[-GAP:] == 255).all()
    # 帧顶条（tempo 标题区）必须原样出现在首带里。
    assert np.array_equal(stitched[GAP:GAP + first.band_top],
                          sources[first.source_frame][:first.band_top])
    assert payload["bands"][0]["source_y"] == [0, first.band_bottom]
    assert payload["bands"][1]["source_y"] == [
        assembly.bands[1].band_top, assembly.bands[1].band_bottom]
    y = GAP
    for band, top, height in zip(assembly.bands, tops, heights):
        assert np.array_equal(stitched[y:y + height],
                              sources[band.source_frame][top:band.band_bottom])
        y += height
        assert (stitched[y:y + GAP] == 255).all()
        y += GAP

    again = stitch_pages(assembly, frames, tmp_path / "again")
    assert _sha(tmp_path / "again" / again["pages"][0]["path"]) == _sha(page_path)


class _Recorder:
    def __init__(self) -> None:
        self.events: list[tuple[str, str, dict]] = []

    def emit(self, stage_name: str, event_name: str, level: str = "info", **data) -> None:
        self.events.append((stage_name, event_name, data))


def _ctx(input_class: int, out_dir: Path, pages: list[str]) -> SimpleNamespace:
    return SimpleNamespace(args=SimpleNamespace(input_class=input_class), pages=list(pages),
                           out_dir=out_dir, reporter=_Recorder())


def _stitch_events(ctx) -> list[dict]:
    return [data for _stage, name, data in ctx.reporter.events
            if name == "class5.stitch.done"]


def test_stage_writes_page_and_cache_then_resume_hits(tmp_path: Path, monkeypatch) -> None:
    """输入阶段：拼页 + `_cache` 信封；`--resume` 命中不重拼、不重写图，事件标 cached。"""
    frames, assembly = _aligned(tmp_path)
    out_dir = tmp_path / "out"
    ctx = _ctx(5, out_dir, frames)
    ctx.sha = "sha-A"
    ctx.class5_alignment = assembly

    assert stage_class5_stitch(ctx) is True

    page = out_dir / "class5-pages" / "page01.png"
    payload = json.loads((out_dir / "class5-stitch.json").read_text(encoding="utf-8"))
    meta = payload["_cache"]
    assert page.exists() and meta["version"] == 2
    assert meta["inputSha256"] == "sha-A" and len(meta["frameShas"]) == 2
    assert payload["systems"] == 4 and payload["frames"] == 2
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


def test_cache_invalidates_on_frame_or_input_change(tmp_path: Path, monkeypatch) -> None:
    """帧内容或输入 sha 变了就重拼并刷新信封；之后同一输入再 resume 又能命中。"""
    frames, assembly = _aligned(tmp_path)
    out_dir = tmp_path / "out"
    first = _ctx(5, out_dir, frames)
    first.sha = "sha-A"
    first.class5_alignment = assembly
    stage_class5_stitch(first)

    real = stage_input_module.stitch_pages
    calls: list[int] = []
    monkeypatch.setattr(stage_input_module, "stitch_pages",
                        lambda *args: (calls.append(1), real(*args))[1])

    def run(sha: str) -> SimpleNamespace:
        ctx = _ctx(5, out_dir, frames)
        ctx.sha = sha
        ctx.class5_alignment = assembly
        ctx.args.resume = True
        ctx.args.force = []
        stage_class5_stitch(ctx)
        return ctx

    run("sha-A")
    assert calls == []  # 同样输入：命中，不重拼

    frame = Path(frames[0])
    old_sha = file_sha256([frames[0]])
    frame.write_bytes(frame.read_bytes() + b"\x00")  # 尾部追加，PNG 像素不变
    run("sha-A")
    assert len(calls) == 1
    payload = json.loads((out_dir / "class5-stitch.json").read_text(encoding="utf-8"))
    assert payload["_cache"]["frameShas"][0] == file_sha256([frames[0]]) != old_sha

    run("sha-A")
    assert len(calls) == 1  # 新帧 sha 已写进信封：再次命中
    run("sha-B")
    assert len(calls) == 2  # 输入 sha 变了：重拼


def test_single_image_class3_and_missing_alignment_are_noops(tmp_path: Path) -> None:
    """单图（已是拼页）/其它 class/没有装配结果都 no-op：不改 ctx、不写产物、不发事件。"""
    single = str(tmp_path / "page.png")
    Path(single).write_bytes(b"x")
    out_dir = tmp_path / "out"

    for input_class, pages in ((5, [single]), (3, [single, single])):
        ctx = _ctx(input_class, out_dir, pages)
        ctx.sha = "sha"
        assert stage_class5_stitch(ctx) is False
        assert ctx.pages == pages and ctx.sha == "sha"
        assert ctx.reporter.events == []

    no_alignment = _ctx(5, out_dir, [single, single])
    no_alignment.sha = "sha"
    assert stage_class5_stitch(no_alignment) is False
    assert not (out_dir / "class5-stitch.json").exists()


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
