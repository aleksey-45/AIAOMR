"""裁切规划（规格 §2.4 RD-01..RD-05；计划任务 5）。

接口粒度是小节，传输粒度是系统：这里把"一个系统"变成"一到 k 张裁片"，每张裁片带着
它覆盖的小节和几何提示，交给读谱小节层去调模型。两条硬规则：裁片统一缩放到
`crop.target_mp_min`（P0 实测：不缩放会读错）；一个系统超过 `crop.target_mp_max` 时
按小节边界拆开，第二张起左边拼一条谱号/调号条，并在提示里说明（RD-03）。

`--resume` 时裁片若与 `crops.json` 指纹（box、target_mp、引用条、缩放后尺寸）一致就
不重裁/不重写盘。几何模式的读谱链只用裁片像素、不调模型，所以另有 `plan_in_memory()`：
同一套裁切参数只在内存里渲染，不写 PNG；需要模型读的路径再由 `write_crop_pngs()` 物化
（同一张 RGB 图存盘，与 `plan()` 写的字节同源）。
"""

from __future__ import annotations

import math
from concurrent.futures import ThreadPoolExecutor
from dataclasses import dataclass
from pathlib import Path

import numpy as np
from PIL import Image

from ..kernel.config import Config
from ..kernel.contracts import Crop, MeasureBox, MeasureTask, System
from .crop_manifest import manifest_path, read_manifest, write_manifest

#: 裁片渲染线程数：PIL 像素操作在 C 层释放 GIL，顺序/判据仍在主线程（产物不变，T27）。
CROP_RENDER_WORKERS = 4

# RD-11 规定的固定外拓：五线谱上下各 2 格、TAB 上下各 1 格，单位是 deg（排版规范，写死）。
_STAFF_PAD_DEG = 2.0
_TAB_PAD_DEG = 1.0

@dataclass(frozen=True)
class _CropContext:
    """一次 `plan` 调用的固定参数：出目录、目标像素下限、页号。"""

    out_path: Path
    target_mp: float
    page_index: int

@dataclass(frozen=True)
class _CropSpec:
    """一张裁片：任务 + 渲染所需几何（不含像素）。"""

    task: MeasureTask
    left: int
    right: int
    top: int
    bottom: int
    page_deg: float
    has_strip: bool
    strip_width: int
    scaled_width: int
    scaled_height: int
    scale: float
    fingerprint: dict


def _split_groups(
    measures: list[MeasureBox],
    band_height: int,
    pitch: float,
    max_px: int,
    max_measures: int,
) -> list[list[MeasureBox]]:
    """按小节边界分组，使每组像素数不超过 `max_px`、小节数不超过 `max_measures`。"""
    groups: list[list[MeasureBox]] = []
    current: list[MeasureBox] = []
    current_px = 0.0
    for box in measures:
        px = box.width * band_height * pitch * pitch
        if current and (current_px + px > max_px or len(current) >= max_measures):
            groups.append(current)
            current, current_px = [], 0.0
        current.append(box)
        current_px += px
    if current:
        groups.append(current)
    return groups


def _scaled_size(width: int, height: int, target_mp: float) -> tuple[int, int, float]:
    """原图尺寸 → 缩放后尺寸与比例（不真正缩放，供复用判断与元数据）。"""
    pixels = width * height
    if pixels <= 0:
        return width, height, 1.0
    scale = math.sqrt(target_mp * 1e6 / pixels)
    if abs(scale - 1.0) < 0.01:
        return width, height, 1.0
    return (
        max(1, int(round(width * scale))),
        max(1, int(round(height * scale))),
        scale,
    )


def _band_of(page_image: Image.Image, system: System) -> tuple[int, int, float] | None:
    """五线谱上沿外 2 格到 TAB 下沿外 1 格的裁切带：`(top, bottom, deg)`；带高非正返回 None。"""
    deg = (system.y1 - system.y0) / 4.0
    pad_top = int(round(_STAFF_PAD_DEG * deg))
    pad_bottom = int(round(_TAB_PAD_DEG * deg))
    top = max(0, int(round(system.y0)) - pad_top)
    bottom = min(page_image.size[1], int(round(system.tabY1)) + pad_bottom + 1)
    if bottom - top <= 0:
        return None
    return top, bottom, deg


def _groups_of(
    measures: list[MeasureBox],
    band_height: int,
    max_px: int,
    max_measures: int,
) -> list[list[MeasureBox]]:
    """被跳过的小节可能夹在中间：先按"连续 index"切段，再在每段内按像素/小节数拆。"""
    runs: list[list[MeasureBox]] = []
    current: list[MeasureBox] = []
    for box in measures:
        if current and box.index != current[-1].index + 1:
            runs.append(current)
            current = []
        current.append(box)
    if current:
        runs.append(current)
    return [
        group
        for run in runs
        for group in _split_groups(run, band_height, 1.0, max_px, max_measures)
    ]


def _strip_of(
    page_image: Image.Image, system: System, top: int, bottom: int, render: bool = True
) -> tuple[Image.Image | None, int]:
    """谱号/调号引用条：`(图, 宽)`；宽 ≤1 时没有引用条。

    `render=False` 时只按几何算宽度、不裁图：引用条像素只在渲染时要，而 PIL 的 crop 会
    先把整页 `load()`——warm/几何链的懒打开页图会被拉回整页解码（F17）。
    """
    strip_box = (
        int(round(system.headerX0)),
        top,
        int(round(system.headerX1)),
        bottom,
    )
    strip_width = max(1, strip_box[2] - strip_box[0])
    strip_image = page_image.crop(strip_box) if render and strip_width > 1 else None
    return strip_image, strip_width


def _task_spec(
    system: System,
    group: list[MeasureBox],
    part_index: int,
    parts: int,
    top: int,
    bottom: int,
    deg: float,
    strip: tuple[Image.Image | None, int],
    ctx: _CropContext,
) -> _CropSpec | None:
    """一组小节 → 一张裁片（任务 + 渲染参数）；裁片太窄返回 None（不送模型）。"""
    left = int(round(group[0].x0))
    right = int(round(group[-1].x1))
    if right - left < 8:
        return None
    _strip_image, strip_width = strip
    has_strip = part_index > 1 and strip_width > 1
    width = right - left + (strip_width if has_strip else 0)
    height = bottom - top
    scaled_width, scaled_height, scale = _scaled_size(width, height, ctx.target_mp)
    call_id = f"{ctx.page_index + 1:02d}s{system.id:02d}p{part_index:02d}"
    fingerprint = {
        "box": [float(left), float(top), float(right), float(bottom)],
        "targetMp": float(ctx.target_mp),
        "hasStrip": bool(has_strip),
        "stripPx": int(round(strip_width * scale)) if has_strip else 0,
        "width": int(scaled_width),
        "height": int(scaled_height),
    }
    crop = Crop(
        path=str(ctx.out_path / f"{call_id}.png"),
        box=list(fingerprint["box"]),
        kind="system",
        px=int(scaled_width * scaled_height),
        deg=float(deg * scale),
        has_clef=True,
    )
    task = MeasureTask(
        system=system.id,
        measures=list(group),
        crop=crop,
        hints={
            "page": ctx.page_index + 1,
            "system": system.id,
            "measures": [box.index for box in group],
            "stringCount": len(system.tabLines),
            "tabLines": [float(value) for value in system.tabLines],
            "deg": float(deg * scale),
            "hasStrip": has_strip,
            "stripPx": fingerprint["stripPx"],
            "part": part_index,
            "parts": parts,
        },
        callId=call_id,
    )
    return _CropSpec(
        task=task,
        left=left,
        right=right,
        top=top,
        bottom=bottom,
        page_deg=float(deg),
        has_strip=has_strip,
        strip_width=int(strip_width),
        scaled_width=int(scaled_width),
        scaled_height=int(scaled_height),
        scale=float(scale),
        fingerprint=fingerprint,
    )


def _render_spec_image(
    page_image: Image.Image, spec: _CropSpec, strip_image: Image.Image | None
) -> Image.Image:
    """按裁片参数渲染 RGB 图（与 `plan()` 写盘用的是同一份像素）。

    页面图与引用条都取自同一张页面图（生产链上都是 RGB），所以拼条时不再做同 mode
    的 `convert("RGB")`——那是整块拷贝，且不改变任何像素。
    """
    main = page_image.crop((spec.left, spec.top, spec.right, spec.bottom))
    if spec.has_strip:
        canvas = Image.new("RGB", (spec.strip_width + main.width, main.height), "white")
        canvas.paste(strip_image, (0, 0))
        canvas.paste(main, (spec.strip_width, 0))
        main = canvas
    if spec.scale == 1.0:
        return main
    return main.resize((spec.scaled_width, spec.scaled_height), Image.LANCZOS)


def _specs_of(
    page_image: Image.Image,
    systems: list[System],
    ctx: _CropContext,
    cfg: Config,
    skip_measures: set[int] | None,
    render: bool = True,
) -> list[tuple[_CropSpec, tuple[Image.Image | None, int]]]:
    """一页系统 → 全部裁片参数（不渲染像素）；`render=False` 时连引用条也不裁（F17）。"""
    max_px = int(round(cfg.crop.target_mp_max * 1e6))
    specs: list[tuple[_CropSpec, tuple[Image.Image | None, int]]] = []
    for system in systems:
        measures = [
            box for box in system.measures
            if not skip_measures or box.index not in skip_measures
        ]
        if not measures:
            continue
        band = _band_of(page_image, system)
        if band is None:
            continue
        top, bottom, deg = band
        groups = _groups_of(measures, bottom - top, max_px, cfg.crop.max_measures_per_call)
        strip = _strip_of(page_image, system, top, bottom, render)
        for part_index, group in enumerate(groups, start=1):
            spec = _task_spec(
                system, group, part_index, len(groups), top, bottom, deg, strip, ctx)
            if spec is not None:
                specs.append((spec, strip))
    return specs


def plan(
    page_image: Image.Image,
    systems: list[System],
    out_dir: str | Path,
    cfg: Config,
    page_index: int = 0,
    skip_measures: set[int] | None = None,
    reuse: bool = False,
) -> list[MeasureTask]:
    """`System` 列表 → `MeasureTask` 列表（每个任务一张裁片；像素写到 PNG）。

    `skip_measures`：多小节休止的显示小节不送模型读，按连续段切开（RD-12）。
    `reuse`：`--resume` 时按 `crops.json` 指纹跳过已生成的裁片（不重裁/不重缩放/不写盘）。
    """
    ctx = _CropContext(
        out_path=Path(out_dir) / "crops",
        target_mp=cfg.crop.target_mp_min,
        page_index=page_index,
    )
    ctx.out_path.mkdir(parents=True, exist_ok=True)
    manifest_file = manifest_path(ctx.out_path)
    manifest = read_manifest(manifest_file) if reuse else {}
    tasks: list[MeasureTask] = []
    for spec, strip in _specs_of(page_image, systems, ctx, cfg, skip_measures):
        task = spec.task
        if not (reuse and Path(task.crop.path).exists()
                and manifest.get(task.callId) == spec.fingerprint):
            _render_spec_image(page_image, spec, strip[0]).save(task.crop.path)
        manifest[task.callId] = spec.fingerprint
        tasks.append(task)
    write_manifest(manifest_file, {task.callId: manifest[task.callId] for task in tasks})
    return tasks


def _render_one(page_image: Image.Image, spec: _CropSpec, strip: Image.Image | None):
    image = _render_spec_image(page_image, spec, strip)
    return image, np.asarray(image.convert("L"), dtype=np.float32)


def plan_in_memory(
    page_image: Image.Image,
    systems: list[System],
    out_dir: str | Path,
    cfg: Config,
    page_index: int = 0,
    skip_measures: set[int] | None = None,
    render: bool = True,
) -> tuple[list[MeasureTask], dict[str, np.ndarray], dict[str, Image.Image]]:
    """`plan()` 的内存版：同一套裁片参数，只渲染、不写 PNG。

    返回 `(tasks, {callId: 灰度 float32 数组}, {callId: 缩放后的 RGB PIL 图})`；
    第三个返回值只给 `write_crop_pngs()` 物化模型裁片用（PNG 与 `plan()` 的字节同源）。
    `render=False`（TAB 证据命中缓存时用）：不渲染、不产数组，只给任务元数据；
    此时也不裁引用条，避免把懒打开的整页图拉回解码（F17）。

    渲染阶段按 `CROP_RENDER_WORKERS` 并行（T27）：只并行纯像素操作，spec 顺序/坐标/缩放
    参数与串行路径一致，产物逐字节不变。
    """
    ctx = _CropContext(
        out_path=Path(out_dir) / "crops",
        target_mp=cfg.crop.target_mp_min,
        page_index=page_index,
    )
    ctx.out_path.mkdir(parents=True, exist_ok=True)
    manifest_file = manifest_path(ctx.out_path)
    manifest = read_manifest(manifest_file)
    tasks: list[MeasureTask] = []
    images: dict[str, np.ndarray] = {}
    rendered: dict[str, Image.Image] = {}
    pending: list[tuple[_CropSpec, tuple[Image.Image | None, int]]] = []
    for spec, strip in _specs_of(page_image, systems, ctx, cfg, skip_measures, render):
        task = spec.task
        reuse_hit = (Path(task.crop.path).exists()
                     and manifest.get(task.callId) == spec.fingerprint)
        if render and reuse_hit:
            images[task.callId] = np.asarray(
                Image.open(task.crop.path).convert("L"), dtype=np.float32)
        elif render:
            if Path(task.crop.path).exists():
                Path(task.crop.path).unlink()  # 过期裁片：指纹已变，防止后续误复用
            pending.append((spec, strip))
        elif Path(task.crop.path).exists() and not reuse_hit:
            Path(task.crop.path).unlink()  # 不渲染也不许留过期像素给下次 `--resume`
        manifest[task.callId] = spec.fingerprint
        tasks.append(task)
    if pending:
        page_image.load()  # 线程共享只读像素，先一次性解码，避免懒加载竞争
        workers = min(CROP_RENDER_WORKERS, len(pending))
        if workers > 1:
            with ThreadPoolExecutor(max_workers=workers) as pool:
                results = list(pool.map(
                    lambda item: _render_one(page_image, item[0], item[1][0]), pending))
        else:
            results = [_render_one(page_image, spec, strip[0]) for spec, strip in pending]
        for (spec, _strip), (image, array) in zip(pending, results):
            rendered[spec.task.callId] = image
            images[spec.task.callId] = array
    write_manifest(manifest_file, {task.callId: manifest[task.callId] for task in tasks})
    return tasks, images, rendered


def write_crop_pngs(
    tasks: list[MeasureTask], rendered: dict[str, Image.Image], reuse: bool = True
) -> int:
    """把内存里渲染好的 RGB 裁片按 `crops.json` 指纹写成 PNG；返回写出张数。

    前提：同一 run 内 `plan_in_memory()` 刚写过指纹清单；`reuse` 且文件在、条目在则跳过。
    """
    by_dir: dict[Path, list[MeasureTask]] = {}
    for task in tasks:
        by_dir.setdefault(Path(task.crop.path).parent, []).append(task)
    written = 0
    for directory, group in by_dir.items():
        manifest = read_manifest(manifest_path(directory))
        for task in group:
            path = Path(task.crop.path)
            if reuse and path.exists() and task.callId in manifest:
                continue
            image = rendered.get(task.callId)
            if image is None:
                continue
            directory.mkdir(parents=True, exist_ok=True)
            image.save(path)
            written += 1
    return written
