"""class-5 帧对齐/去重/拼页（C2）：合成重叠帧 + 真实 4 帧 + input 阶段接线。"""

from __future__ import annotations

from pathlib import Path

import pytest

from aiaomr.cli.stage_input import ALIGN_ARTIFACT, stage_class5_align
from aiaomr.score.class5.align import (
    DedupeRecord,
    PageAssembly,
    SystemBand,
    align_frames,
)
from tests.fixtures.fakes import make_ctx, save_png
from tests.fixtures.pages import tall_video_page

REAL_FRAMES = Path(r"E:\Bass Guitar\AIAOMR\打上花火")


def _overlapping_frames(tmp_path: Path) -> tuple[str, str]:
    """帧 A = 系统 1–3，帧 B = 系统 2–4（重叠 2 个系统）；B 比 A 后滚动。"""
    arr, bands = tall_video_page()
    frame_a = arr[0:bands[2][1] + 60, :].copy()
    frame_b = arr[bands[1][0] - 60:bands[3][1] + 60, :].copy()
    return save_png(tmp_path, frame_b, "b.png"), save_png(tmp_path, frame_a, "a.png")


def test_synthetic_overlapping_frames_get_ordered_and_deduped(tmp_path: Path) -> None:
    """合成重叠帧（重叠 2 系统）：输入顺序反过来也能按重叠方向恢复帧序并去重。"""
    later_path, earlier_path = _overlapping_frames(tmp_path)

    assembly = align_frames([later_path, earlier_path])

    assert assembly.frame_order == (2, 1)  # 输入 1=后滚动帧，2=先滚动帧
    assert len(assembly.bands) == 4  # 3 + 3 − 2 个重复
    assert len(assembly.dedupe) == 2
    deduped_pairs = {frozenset((record.kept, *record.dropped))
                     for record in assembly.dedupe}
    assert deduped_pairs == {frozenset(("p2s2", "p1s1")), frozenset(("p2s3", "p1s2"))}
    assert [band.page for band in assembly.bands][0] == 1


def _ctx(input_class: int, out_dir: Path, pages: list[str]):
    return make_ctx(out_dir=out_dir, pages=list(pages),
                    args={"input_class": input_class})


def _two_band_assembly() -> PageAssembly:
    """带完整 SystemBand 字段 + 多段 dedupe/warnings 的装配结果（缓存往返要逐字段）。"""
    bands = (
        SystemBand(page=1, system=1, printed_first=1, source_frame=1, local_id="p1s1",
                   staff_top=100.5, staff_bottom=148.25, tab_bottom=250.75,
                   x0=50.0, x1=1200.0, units=7, tab_lines=4, band_top=60, band_bottom=290),
        SystemBand(page=1, system=2, printed_first=None, source_frame=2, local_id="p2s1",
                   staff_top=410.0, staff_bottom=458.0, tab_bottom=560.0,
                   x0=48.5, x1=1198.0, units=6, tab_lines=4, band_top=370, band_bottom=600),
    )
    return PageAssembly(
        bands=bands,
        dedupe=(DedupeRecord(kept="p1s2", dropped=("p2s2", "p3s1"), reason="跨帧重复"),),
        frame_order=(1, 2), order_source="printed_chain", warnings=("测试告警",),
    )


def _frame_files(tmp_path: Path, count: int = 2) -> list[str]:
    """真实存在的小文件（缓存键要算逐帧 sha；帧内容本身由 align_frames 替身消费）。"""
    paths: list[str] = []
    for index in range(count):
        path = tmp_path / f"frame{index}.png"
        path.write_bytes(b"frame-%d" % index)
        paths.append(str(path))
    return paths


def _align_calls(monkeypatch: pytest.MonkeyPatch, assembly: PageAssembly) -> list[list[str]]:
    calls: list[list[str]] = []

    def fake_align(paths):
        calls.append(list(paths))
        return assembly

    monkeypatch.setattr("aiaomr.cli.stage_input.align_frames", fake_align)
    return calls


def test_class5_align_resume_skips_frames(tmp_path: Path, monkeypatch) -> None:
    """`--resume` 命中 `class5-align.json` 时不再跑帧对齐，读回装配结果逐字段等于现算。"""
    import json

    frames = _frame_files(tmp_path)
    assembly = _two_band_assembly()
    calls = _align_calls(monkeypatch, assembly)
    out_dir = tmp_path / "out"

    first = _ctx(5, out_dir, frames)
    first.sha = "sha-A"
    assert stage_class5_align(first) is True
    assert len(calls) == 1

    payload = json.loads((out_dir / ALIGN_ARTIFACT).read_text(encoding="utf-8"))
    meta = payload["_cache"]
    assert meta["version"] == 1 and meta["inputSha256"] == "sha-A"
    assert len(meta["frameShas"]) == len(frames)
    assert payload["systems"] == 2 and payload["frameOrder"] == [1, 2]  # 摘要正文保持原字段

    second = _ctx(5, out_dir, frames)
    second.sha = "sha-A"
    second.args.resume = True
    second.args.force = []
    assert stage_class5_align(second) is True

    assert len(calls) == 1  # 命中：没有再调用 align_frames
    assert second.class5_alignment == assembly  # bands/dedupe/frame_order/order_source/warnings 全等
    event = [item for item in second.reporter.events if item[1] == "class5.align.done"]
    assert len(event) == 1
    assert event[0][2]["cached"] is True
    assert event[0][2]["systems"] == 2 and event[0][2]["orderSource"] == "printed_chain"


def test_class5_align_corrupt_or_old_cache_rebuilds(tmp_path: Path, monkeypatch) -> None:
    """损坏 JSON / 旧格式（无 `_cache` 信封）都当没有缓存：重算并重写成新信封。"""
    import json

    frames = _frame_files(tmp_path)
    assembly = _two_band_assembly()
    calls = _align_calls(monkeypatch, assembly)
    out_dir = tmp_path / "out"

    first = _ctx(5, out_dir, frames)
    first.sha = "sha-A"
    stage_class5_align(first)
    assert len(calls) == 1
    payload = json.loads((out_dir / ALIGN_ARTIFACT).read_text(encoding="utf-8"))

    artifact = out_dir / ALIGN_ARTIFACT
    artifact.write_text("{not json", encoding="utf-8")  # 损坏
    second = _ctx(5, out_dir, frames)
    second.sha = "sha-A"
    second.args.resume = True
    second.args.force = []
    stage_class5_align(second)
    assert len(calls) == 2
    assert json.loads(artifact.read_text(encoding="utf-8"))["_cache"]["inputSha256"] == "sha-A"

    old = {key: value for key, value in payload.items() if key not in ("_cache", "assembly")}
    artifact.write_text(json.dumps(old, ensure_ascii=False), encoding="utf-8")  # 旧格式
    third = _ctx(5, out_dir, frames)
    third.sha = "sha-A"
    third.args.resume = True
    third.args.force = []
    stage_class5_align(third)
    assert len(calls) == 3
    assert third.class5_alignment == assembly
