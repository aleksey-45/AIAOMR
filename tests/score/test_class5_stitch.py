"""class-5 整曲拼页：合成重叠帧 + 真实 4 帧 + 阶段接线与缓存。"""

from __future__ import annotations

import json
from pathlib import Path

import numpy as np
import pytest
from PIL import Image

import aiaomr.cli.stage_input as stage_input_module
from aiaomr.cli.helpers import file_sha256
from aiaomr.cli.stage_input import stage_class5_stitch
from aiaomr.score.class5.align import PageAssembly, align_frames
from aiaomr.score.class5.stitch import stitch_pages
from tests.fixtures.fakes import make_ctx, save_png
from tests.fixtures.pages import tall_video_page

REAL_FRAMES = Path(r"E:\Bass Guitar\AIAOMR\打上花火")
GAP = 40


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


def _ctx(input_class: int, out_dir: Path, pages: list[str]):
    return make_ctx(out_dir=out_dir, pages=list(pages),
                    args={"input_class": input_class})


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
