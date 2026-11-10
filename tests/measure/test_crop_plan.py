"""裁切规划的测试（规格 §2.4 RD-02/03；计划任务 5）。"""

from __future__ import annotations

import io
import json
from pathlib import Path

import numpy as np
from PIL import Image

from aiaomr.cli.bridges import materialize_crops
from aiaomr.kernel.config import load_config
from aiaomr.measure.crop_plan import (
    _STAFF_PAD_DEG,
    _TAB_PAD_DEG,
    _CropContext,
    _render_spec_image,
    _specs_of,
    plan,
    plan_in_memory,
)
from aiaomr.score.locate.tab.bars import find_bars
from tests.fixtures.pages import one_system_page, system_of


def _tasks(tmp_path: Path, width: int, height: int, deg: int, bars: tuple[int, ...]):
    arr, bands = one_system_page(width=width, height=height, deg=deg, bars=bars)
    system = system_of(bands, tab_spacing=max(12, int(deg * 1.5)), page_width=width)
    system.measures = find_bars(arr, system, deg=float(deg))
    image = Image.fromarray(arr).convert("RGB")
    cfg = load_config("deepseek_flash")
    return plan(image, [system], tmp_path, cfg)


def test_small_system_is_upscaled_to_target(tmp_path: Path) -> None:
    """小系统必须上采样到 1.6 MP（P0 实测）；默认 1 小节/裁片（2026-10-23）。"""
    tasks = _tasks(tmp_path, width=1600, height=420, deg=12, bars=(60, 500, 940, 1380))

    assert len(tasks) == 3
    assert [box.index for task in tasks for box in task.measures] == [1, 2, 3]
    for task in tasks:
        crop = task.crop
        assert abs(crop.px / 1.6e6 - 1.0) <= 0.02
        assert Path(crop.path).exists()
    assert tasks[0].crop.has_clef is True


def test_wide_system_is_split_with_header_strip(tmp_path: Path) -> None:
    """默认 1 小节/裁片：每个小节一张，第二张起左边拼谱号条，并在提示里说明。"""
    tasks = _tasks(tmp_path, width=3000, height=900, deg=60, bars=(100, 800, 1500, 2200, 2900))

    assert len(tasks) == 4
    for task in tasks:
        assert abs(task.crop.px / 1.6e6 - 1.0) <= 0.05
    assert tasks[0].hints["hasStrip"] is False
    for task in tasks[1:]:
        assert task.hints["hasStrip"] is True
        assert task.hints["stripPx"] > 0
    # 拆分不能改变小节归属
    assert [box.index for task in tasks for box in task.measures] == [1, 2, 3, 4]


def test_crop_keeps_two_staff_spaces_above_and_one_below(tmp_path: Path) -> None:
    """RD-11：五线谱上沿外拓 2 格，TAB 下沿外拓 1 格（单位 deg）。"""
    arr, bands = one_system_page(width=900, height=560, deg=12, bars=(60, 400, 740))
    system = system_of(bands, tab_spacing=18, page_width=900)
    system.measures = find_bars(arr, system, deg=12.0)
    image = Image.fromarray(arr).convert("RGB")
    cfg = load_config("deepseek_flash")

    tasks = plan(image, [system], tmp_path, cfg)

    deg = (system.y1 - system.y0) / 4.0
    # RD-11 的固定外拓：五线谱 2 格、TAB 1 格。它们写死在代码里，不是配置参数。
    assert (_STAFF_PAD_DEG, _TAB_PAD_DEG) == (2.0, 1.0)
    pad_top = int(round(_STAFF_PAD_DEG * deg))
    pad_bottom = int(round(_TAB_PAD_DEG * deg))
    assert tasks
    left, top, right, bottom = tasks[0].crop.box
    assert top == max(0, int(round(system.y0)) - pad_top)
    assert bottom == min(image.size[1], int(round(system.tabY1)) + pad_bottom + 1)


def test_skip_measures_are_not_sent_and_runs_stay_contiguous(tmp_path: Path) -> None:
    """骨架阶段判出的多小节休止小节不送模型；跳过它后不能把两侧小节拼进同一张图。"""
    arr, bands = one_system_page(width=1600, height=700, deg=12, margin=160, bars=(60, 400, 740, 1080, 1420))
    system = system_of(bands, tab_spacing=18, page_width=1600)
    system.measures = find_bars(arr, system, deg=12.0)
    image = Image.fromarray(arr).convert("RGB")
    cfg = load_config("deepseek_flash")

    tasks = plan(image, [system], tmp_path, cfg, skip_measures={2})

    covered = [box.index for task in tasks for box in task.measures]
    assert 2 not in covered
    assert covered == [1, 3, 4]
    # 第 2 小节被跳过，所以 1 和 3 不能在同一张裁片里
    for task in tasks:
        indices = [box.index for box in task.measures]
        assert indices == list(range(indices[0], indices[0] + len(indices)))


def _system_for_reuse(tmp_path: Path):
    """复用测试的固定输入：一个系统、4 个 4/4 小节，按默认 1 小节/裁片。"""
    arr, bands = one_system_page(width=1600, height=420, deg=12, bars=(60, 500, 940, 1380))
    system = system_of(bands, tab_spacing=max(12, int(12 * 1.5)), page_width=1600)
    system.measures = find_bars(arr, system, deg=12.0)
    return system, Image.fromarray(arr).convert("RGB")


def test_resume_reuses_crops_without_rewriting(tmp_path: Path, monkeypatch) -> None:
    """`--resume`：指纹一致时不再裁切/缩放/写盘（save 调用 0 次），任务参数不变。"""
    system, image = _system_for_reuse(tmp_path)
    cfg = load_config("deepseek_flash")
    first = plan(image, [system], tmp_path, cfg)
    assert (tmp_path / "crops" / "crops.json").exists()

    saves: list[str] = []
    monkeypatch.setattr(
        Image.Image, "save", lambda self, fp, *args, **kwargs: saves.append(str(fp)))
    second = plan(image, [system], tmp_path, cfg, reuse=True)

    assert saves == []
    assert [task.callId for task in second] == [task.callId for task in first]
    assert [task.crop.box for task in second] == [task.crop.box for task in first]


def test_resume_rebuilds_when_fingerprint_changes(tmp_path: Path, monkeypatch) -> None:
    """指纹对不上（例如 box/尺寸变了）必须重建，不能复用旧图。"""
    system, image = _system_for_reuse(tmp_path)
    cfg = load_config("deepseek_flash")
    first = plan(image, [system], tmp_path, cfg)
    manifest = tmp_path / "crops" / "crops.json"
    payload = json.loads(manifest.read_text(encoding="utf-8"))
    payload["crops"][first[0].callId]["width"] += 10
    manifest.write_text(json.dumps(payload, ensure_ascii=False), encoding="utf-8")

    saves: list[str] = []
    monkeypatch.setattr(
        Image.Image, "save", lambda self, fp, *args, **kwargs: saves.append(str(fp)))
    plan(image, [system], tmp_path, cfg, reuse=True)

    assert saves == [first[0].crop.path]


def _plan_pair(tmp_path: Path):
    """同一系统分别走"写 PNG"与"内存裁片"两条路，供逐像素对比。"""
    arr, bands = one_system_page(
        width=1600, height=420, deg=12, bars=(60, 500, 940, 1380))
    system = system_of(bands, tab_spacing=max(12, int(12 * 1.5)), page_width=1600)
    system.measures = find_bars(arr, system, deg=12.0)
    image = Image.fromarray(arr).convert("RGB")
    cfg = load_config("deepseek_flash")
    disk_tasks = plan(image, [system], tmp_path / "disk", cfg)
    mem_tasks, arrays, rendered = plan_in_memory(image, [system], tmp_path / "mem", cfg)
    return disk_tasks, mem_tasks, arrays, rendered


def test_plan_in_memory_matches_plan_pixels(tmp_path: Path) -> None:
    """内存裁片：任务字段与 `plan()` 一致、像素与磁盘 PNG 解码逐像素相等、不写 PNG。"""
    disk_tasks, mem_tasks, arrays, rendered = _plan_pair(tmp_path)

    assert [task.callId for task in mem_tasks] == [task.callId for task in disk_tasks]
    assert list((tmp_path / "mem" / "crops").glob("*.png")) == []
    for disk, mem in zip(disk_tasks, mem_tasks):
        assert mem.callId == disk.callId
        assert (mem.crop.kind, mem.crop.px, mem.crop.deg, mem.crop.has_clef) == (
            disk.crop.kind, disk.crop.px, disk.crop.deg, disk.crop.has_clef)
        assert list(mem.crop.box) == list(disk.crop.box)
        assert mem.hints == disk.hints
        expected = np.asarray(Image.open(disk.crop.path).convert("L"), dtype=np.float32)
        np.testing.assert_array_equal(arrays[mem.callId], expected)
        assert mem.callId in rendered

    written = materialize_crops(mem_tasks, rendered, reuse=True)
    assert written == len(mem_tasks)
    for disk, mem in zip(disk_tasks, mem_tasks):
        # 同一渲染源存的 PNG：与 `plan()` 写出的文件逐字节相同（hybrid 模型输入不变）。
        assert Path(mem.crop.path).read_bytes() == Path(disk.crop.path).read_bytes()


def test_plan_in_memory_render_false_returns_no_pixels(tmp_path: Path) -> None:
    """`render=False`：只产任务元数据（不渲染、不产数组）、不写 PNG，但指纹要落盘。"""
    arr, bands = one_system_page(
        width=1600, height=420, deg=12, bars=(60, 500, 940, 1380))
    system = system_of(bands, tab_spacing=max(12, int(12 * 1.5)), page_width=1600)
    system.measures = find_bars(arr, system, deg=12.0)
    image = Image.fromarray(arr).convert("RGB")
    cfg = load_config("deepseek_flash")

    tasks, arrays, rendered = plan_in_memory(
        image, [system], tmp_path / "mem", cfg, render=False)
    disk_tasks = plan(image, [system], tmp_path / "disk", cfg)

    assert [task.callId for task in tasks] == [task.callId for task in disk_tasks]
    assert [list(task.crop.box) for task in tasks] == [
        list(task.crop.box) for task in disk_tasks]
    assert arrays == {} and rendered == {}
    assert list((tmp_path / "mem" / "crops").glob("*.png")) == []
    assert (tmp_path / "mem" / "crops" / "crops.json").exists()


def _lazy_page(tmp_path: Path):
    """合成页写成 PNG 再懒打开（模拟 T7 缓存命中后的页图：只有文件头，未解码）。"""
    arr, bands = one_system_page(width=1600, height=420, deg=12, bars=(60, 500, 940, 1380))
    system = system_of(bands, tab_spacing=max(12, int(12 * 1.5)), page_width=1600)
    system.measures = find_bars(arr, system, deg=12.0)
    path = tmp_path / "page.png"
    Image.fromarray(arr).convert("RGB").save(path)
    return path, system


def test_geometry_plan_does_not_decode_pages(tmp_path: Path, monkeypatch) -> None:
    """F17：`render=False`（几何链、TAB 缓存命中）只算任务元数据，不裁引用条 → 不触发整页解码。

    旧实现 `_specs_of` 无条件 `_strip_of(...).crop(...)`，PIL 的 crop 会先 load 整页；T7 把
    warm 页图改成懒打开后，这会把 4 页解码拉回来。render=True（真模型路径）仍照常解码。
    """
    path, system = _lazy_page(tmp_path)
    cfg = load_config("deepseek_flash")

    eager = Image.open(path).convert("RGB")
    reference, _ref_images, _ref_rendered = plan_in_memory(
        eager, [system], tmp_path / "mem", cfg, render=True)
    reference_manifest = (tmp_path / "mem" / "crops" / "crops.json").read_bytes()
    assert reference, "参考路径必须产出裁片，否则下面的等价断言是空跑"

    loads: list[Image.Image] = []
    original_load = Image.Image.load

    def counting_load(self, *args, **kwargs):
        loads.append(self)
        return original_load(self, *args, **kwargs)

    monkeypatch.setattr(Image.Image, "load", counting_load)
    lazy = Image.open(path)
    tasks, images, rendered = plan_in_memory(lazy, [system], tmp_path / "mem", cfg, render=False)

    assert loads == []  # 旧实现：引用条 crop 触发整页解码
    assert images == {} and rendered == {}
    assert [task.model_dump() for task in tasks] == [
        task.model_dump() for task in reference]
    assert (tmp_path / "mem" / "crops" / "crops.json").read_bytes() == reference_manifest

    plan_in_memory(Image.open(path), [system], tmp_path / "mem2", cfg, render=True)
    assert loads  # 计数有效：render=True 仍按需解码整页


def test_materialize_crops_reuses_existing_png(tmp_path: Path) -> None:
    """`reuse=True` 时已写出的裁片不重复写；文件缺了才补写。"""
    _, mem_tasks, _arrays, rendered = _plan_pair(tmp_path)
    assert materialize_crops(mem_tasks, rendered, reuse=True) == len(mem_tasks)
    assert materialize_crops(mem_tasks, rendered, reuse=True) == 0

    Path(mem_tasks[0].crop.path).unlink()
    assert materialize_crops(mem_tasks, rendered, reuse=True) == 1
    assert Path(mem_tasks[0].crop.path).exists()


def _legacy_render_spec(page_image: Image.Image, spec, strip_image: Image.Image | None):
    """改动前的 `_render_spec_image`：保留两处同 mode 的 `convert("RGB")`，作等价参考实现。"""
    main = page_image.crop((spec.left, spec.top, spec.right, spec.bottom))
    if spec.has_strip:
        canvas = Image.new("RGB", (spec.strip_width + main.width, main.height), "white")
        canvas.paste(strip_image.convert("RGB"), (0, 0))
        canvas.paste(main.convert("RGB"), (spec.strip_width, 0))
        main = canvas
    if spec.scale == 1.0:
        return main
    return main.resize((spec.scaled_width, spec.scaled_height), Image.LANCZOS)


def _wide_page(tmp_path: Path):
    """一个 4 小节宽系统：第 2 张起带谱号引用条，覆盖两条渲染分支。"""
    arr, bands = one_system_page(width=3000, height=900, deg=60, bars=(100, 800, 1500, 2200, 2900))
    system = system_of(bands, tab_spacing=max(12, int(60 * 1.5)), page_width=3000)
    system.measures = find_bars(arr, system, deg=60.0)
    image = Image.fromarray(arr).convert("RGB")
    cfg = load_config("deepseek_flash")
    ctx = _CropContext(
        out_path=tmp_path / "crops", target_mp=cfg.crop.target_mp_min, page_index=0)
    return image, system, cfg, _specs_of(image, [system], ctx, cfg, None)


def test_geometry_crop_render_does_not_copy_rgb(tmp_path: Path, monkeypatch) -> None:
    """geometry 链渲染 RGB 中间图时不再做同 mode `convert("RGB")`（旧实现每张条裁片两次拷贝）。"""
    image, system, cfg, specs = _wide_page(tmp_path)
    assert any(spec.has_strip for spec, _strip in specs)

    calls: list[tuple[str, str | None]] = []
    original = Image.Image.convert

    def counting(self, mode=None, *args, **kwargs):
        calls.append((self.mode, mode))
        return original(self, mode, *args, **kwargs)

    monkeypatch.setattr(Image.Image, "convert", counting)
    plan_in_memory(image, [system], tmp_path / "mem", cfg)

    assert ("RGB", "L") in calls  # 确认真的走了裁片渲染（不是空跑）
    assert [call for call in calls if call == ("RGB", "RGB")] == []


def test_rendered_crops_match_legacy_rgb_render(tmp_path: Path) -> None:
    """删同 mode convert 后：RGB 裁片（含引用条）逐像素、逐 PNG 字节与改动前一致。"""
    image, system, cfg, specs = _wide_page(tmp_path)
    assert any(spec.has_strip for spec, _strip in specs)
    assert any(not spec.has_strip for spec, _strip in specs)
    for spec, strip in specs:
        current = _render_spec_image(image, spec, strip[0])
        legacy = _legacy_render_spec(image, spec, strip[0])
        assert current.mode == legacy.mode == "RGB"
        assert current.tobytes() == legacy.tobytes()
        current_png, legacy_png = io.BytesIO(), io.BytesIO()
        current.save(current_png, format="PNG")
        legacy.save(legacy_png, format="PNG")
        assert current_png.getvalue() == legacy_png.getvalue()

    tasks = plan(image, [system], tmp_path / "disk", cfg)
    assert [task.callId for task in tasks] == [spec.task.callId for spec, _strip in specs]
    for task, (spec, strip) in zip(tasks, specs):
        legacy_png = io.BytesIO()
        _legacy_render_spec(image, spec, strip[0]).save(legacy_png, format="PNG")
        assert Path(task.crop.path).read_bytes() == legacy_png.getvalue()

def test_plan_in_memory_parallel_render_matches_serial(tmp_path) -> None:
    """T27：并行裁片渲染与单线程逐字段/逐像素一致（只并行化，不改像素）。"""
    from aiaomr.measure import crop_plan

    arr, bands = one_system_page(width=3000, height=900, deg=60, bars=(100, 800, 1500, 2200, 2900))
    system = system_of(bands, tab_spacing=90, page_width=3000)
    system.measures = find_bars(arr, system, deg=60.0)
    image = Image.fromarray(arr).convert("RGB")
    cfg = load_config("deepseek_flash")
    crop_plan.CROP_RENDER_WORKERS = 1
    serial = crop_plan.plan_in_memory(image, [system], tmp_path / "s", cfg)
    crop_plan.CROP_RENDER_WORKERS = 4
    parallel = crop_plan.plan_in_memory(image, [system], tmp_path / "p", cfg)

    assert [task.callId for task in serial[0]] == [task.callId for task in parallel[0]]
    assert set(serial[1]) == set(parallel[1])
    for key in serial[1]:
        assert np.array_equal(serial[1][key], parallel[1][key]), key
    for key in serial[2]:
        assert serial[2][key].tobytes() == parallel[2][key].tobytes(), key
