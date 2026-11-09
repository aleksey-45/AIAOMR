"""class-5 帧对齐/去重/拼页（C2）：合成重叠帧 + 真实 4 帧 + input 阶段接线。"""

from __future__ import annotations

from pathlib import Path
from types import SimpleNamespace

import numpy as np
import pytest
from PIL import Image

from aiaomr.cli.stage_input import ALIGN_ARTIFACT, stage_class5_align
from aiaomr.score.class5.align import (
    DedupeRecord,
    PageAssembly,
    SystemBand,
    align_frames,
)
from tests.fixtures.pages import page_with_systems

REAL_FRAMES = Path(r"E:\Bass Guitar\AIAOMR\打上花火")


def _tall_page(n_systems: int = 5, width: int = 1400, deg: int = 12):
    """一张高合成页：每系统 5+4 条线、逐系统不同的小节线相位与音符块（补丁可区分）。"""
    height = 60 + n_systems * 320 + 200
    arr = page_with_systems(n_systems, width=width, height=height, deg=deg)
    bands: list[tuple[int, int]] = []
    y = 60
    for index in range(n_systems):
        tab_top = y + 4 * deg + 54
        tab_bottom = tab_top + 3 * 18
        bands.append((y, tab_bottom))
        phase = 100 + (index * 23) % 80
        for x in range(phase, width - 100, 200):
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


def _overlapping_frames(tmp_path: Path) -> tuple[str, str]:
    """帧 A = 系统 1–3，帧 B = 系统 2–4（重叠 2 个系统）；B 比 A 后滚动。"""
    arr, bands = _tall_page()
    frame_a = arr[0:bands[2][1] + 60, :].copy()
    frame_b = arr[bands[1][0] - 60:bands[3][1] + 60, :].copy()
    return _save(tmp_path, "b.png", frame_b), _save(tmp_path, "a.png", frame_a)


def _disjoint_frames(tmp_path: Path) -> tuple[str, str]:
    """两帧各 2 个系统、不重叠（验证不会因版式相似被误合并）。"""
    arr, bands = _tall_page()
    frame_a = arr[0:bands[1][1] + 60, :].copy()
    frame_b = arr[bands[3][0] - 60:bands[4][1] + 60, :].copy()
    return _save(tmp_path, "x.png", frame_a), _save(tmp_path, "y.png", frame_b)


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


def test_disjoint_frames_are_not_merged(tmp_path: Path) -> None:
    """不重叠的两帧：版式相似也不能被当成重叠（墨迹块 IoU 证据拦住）。"""
    first_path, second_path = _disjoint_frames(tmp_path)

    assembly = align_frames([first_path, second_path])

    assert len(assembly.dedupe) == 0
    assert len(assembly.bands) == 4
    assert len({(band.page, band.system) for band in assembly.bands}) == 4


def test_align_module_never_reads_guidance() -> None:
    """guidance 只作验收对照：对齐模块代码不读 guidance 产物（不出现其路径/文件名）。"""
    import aiaomr.score.class5.align as align_module

    source = Path(align_module.__file__).read_text(encoding="utf-8")
    assert "out/analysis" not in source
    assert "guidance.json" not in source


def _fake_assembly() -> PageAssembly:
    band = SystemBand(
        page=1, system=1, printed_first=1, source_frame=1, local_id="p1s1",
        staff_top=100.0, staff_bottom=148.0, tab_bottom=250.0, x0=50.0, x1=1200.0,
        units=7, tab_lines=4, band_top=60, band_bottom=290,
    )
    return PageAssembly(bands=(band,), dedupe=(
        DedupeRecord(kept="p1s1", dropped=("p2s1",), reason="测试"),),
        frame_order=(1, 2), order_source="overlap")


class _Recorder:
    def __init__(self) -> None:
        self.events: list[tuple[str, str, dict]] = []

    def emit(self, stage_name: str, event_name: str, level: str = "info", **data) -> None:
        self.events.append((stage_name, event_name, data))


def _ctx(input_class: int, out_dir: Path, pages: list[str]) -> SimpleNamespace:
    return SimpleNamespace(
        args=SimpleNamespace(input_class=input_class), pages=pages,
        out_dir=out_dir, reporter=_Recorder())


def test_stage_class5_writes_alignment_artifact_and_event(tmp_path, monkeypatch) -> None:
    """class-5 输入阶段：写 class5-align.json、挂 ctx、发一条对齐事件。"""
    monkeypatch.setattr("aiaomr.cli.stage_input.align_frames",
                        lambda paths: _fake_assembly())
    ctx = _ctx(5, tmp_path / "out", ["a.png", "b.png"])

    assert stage_class5_align(ctx) is True

    artifact = tmp_path / "out" / ALIGN_ARTIFACT
    assert artifact.exists()
    payload = __import__("json").loads(artifact.read_text(encoding="utf-8"))
    assert payload["systems"] == 1 and payload["frameOrder"] == [1, 2]
    assert ctx.class5_alignment is not None
    event = [item for item in ctx.reporter.events if item[1] == "class5.align.done"]
    assert len(event) == 1
    data = event[0][2]
    assert data["systems"] == 1 and data["deduped"] == 1
    assert data["orderSource"] == "overlap"


def test_stage_class3_is_a_noop(tmp_path, monkeypatch) -> None:
    """class-3 输入阶段不变：不跑对齐、不写产物、不发事件。"""
    def boom(_paths):
        raise AssertionError("class-3 不该跑帧对齐")

    monkeypatch.setattr("aiaomr.cli.stage_input.align_frames", boom)
    ctx = _ctx(3, tmp_path / "out", ["page.png"])

    assert stage_class5_align(ctx) is False
    assert not (tmp_path / "out" / ALIGN_ARTIFACT).exists()
    assert ctx.reporter.events == []


@pytest.mark.slow
def test_real_hanabi_four_frames_align_to_thirteen_systems() -> None:
    """真实 4 帧：去重后 13 系统；第 1 页前 4 个系统 = 帧1 sys1–3 + 帧2 sys1（24 display units）。"""
    if not all((REAL_FRAMES / f"{index}.png").exists() for index in (1, 2, 3, 4)):
        pytest.skip(f"缺少真实帧：{REAL_FRAMES}")
    paths = [str(REAL_FRAMES / f"{index}.png") for index in (1, 2, 3, 4)]

    assembly = align_frames(paths)

    dropped = sum(len(record.dropped) for record in assembly.dedupe)
    assert len(assembly.bands) + dropped == 15  # 定位到 15 个系统（帧1 只有 3 个）
    assert len(assembly.bands) == 13
    first = assembly.first_systems(4)
    assert [band.source_frame for band in first] == [1, 1, 1, 2]
    assert [band.system for band in first] == [1, 2, 3, 1]
    assert sum(band.units for band in first) == 24
    printed = [band.printed_first for band in first]
    if all(value is not None for value in printed):
        assert printed == [1, 23, 29, 45]
    deduped_pairs = {frozenset((record.kept, *record.dropped)) for record in assembly.dedupe}
    assert deduped_pairs == {frozenset(("p3s3", "p4s1")), frozenset(("p3s4", "p4s2"))}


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


def test_class5_align_cache_invalidates_on_input_change(tmp_path: Path, monkeypatch) -> None:
    """逐帧 sha 或 inputSha256 不符 → 缓存作废、重算并重写（不允许错配旧拼页结果）。"""
    frames = _frame_files(tmp_path)
    assembly = _two_band_assembly()
    calls = _align_calls(monkeypatch, assembly)
    out_dir = tmp_path / "out"

    first = _ctx(5, out_dir, frames)
    first.sha = "sha-A"
    stage_class5_align(first)
    assert len(calls) == 1

    (tmp_path / "frame0.png").write_bytes(b"changed")  # 帧内容变了（inputSha 不变也要 miss）
    second = _ctx(5, out_dir, frames)
    second.sha = "sha-A"
    second.args.resume = True
    second.args.force = []
    stage_class5_align(second)
    assert len(calls) == 2
    assert second.class5_alignment == assembly

    third = _ctx(5, out_dir, frames)  # 同一批帧但输入 sha 不同
    third.sha = "sha-B"
    third.args.resume = True
    third.args.force = []
    stage_class5_align(third)
    assert len(calls) == 3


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


@pytest.mark.slow
def test_real_hanabi_frames_cache_roundtrip_matches_recompute(tmp_path: Path) -> None:
    """真实 4 帧：第二次 `--resume` 读回的装配结果与第一次现算逐字段相等（缓存不改变语义）。"""
    if not all((REAL_FRAMES / f"{index}.png").exists() for index in (1, 2, 3, 4)):
        pytest.skip(f"缺少真实帧：{REAL_FRAMES}")
    paths = [str(REAL_FRAMES / f"{index}.png") for index in (1, 2, 3, 4)]
    out_dir = tmp_path / "out"

    first = _ctx(5, out_dir, paths)
    first.sha = "sha-real"
    assert stage_class5_align(first) is True
    computed = first.class5_alignment
    assert computed is not None and len(computed.bands) == 13

    second = _ctx(5, out_dir, paths)
    second.sha = "sha-real"
    second.args.resume = True
    second.args.force = []
    assert stage_class5_align(second) is True

    assert second.class5_alignment == computed  # bands/dedupe/frame_order/order_source/warnings
    event = [item for item in second.reporter.events if item[1] == "class5.align.done"]
    assert len(event) == 1 and event[0][2]["cached"] is True
    assert event[0][2]["systems"] == 13
