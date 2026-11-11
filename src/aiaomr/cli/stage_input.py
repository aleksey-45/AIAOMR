"""input 阶段的 class-5 扩展（C2）：帧对齐/去重/拼页；另含骨架阶段头部裁片 helper。

class-5 输入是同一滚动视频的多帧截图：定位前先把帧按内容顺序排好、把跨帧重复的系统带
去重，产物落 `class5-align.json` 并挂到 `ctx.class5_alignment`，供后续阶段/C4 拼页使用。
本模块只处理 class 5；class 1/3/6 的输入阶段行为不变（直接返回 False）。

`header_crop()` 是骨架阶段的整页头部裁片（标题/速度/拍号/调弦）：裁片几何依赖定位结果与
输出目录、不涉及模型，所以留在编排层。

`class5-align.json` 带 `_cache` 信封（版本 + 输入 sha + 逐帧 sha）与完整装配载荷：
`--resume` / 幂等重跑命中时直接读回 `PageAssembly`，不再跑帧对齐（4 帧约 1.2–1.5s）；
键不符、损坏或旧格式（无信封）都当没有缓存，重算并重写。
"""

from __future__ import annotations

import json
from dataclasses import asdict
from pathlib import Path

from PIL import Image

from ..kernel.contracts import Crop, PageSet
from ..score.class5.align import DedupeRecord, PageAssembly, SystemBand, align_frames
from ..score.class5.stitch import stitch_pages
from .helpers import file_sha256, write_json

#: class-5 输入类别（规格 §1.1：视频截图/播放器画面）。
CLASS5 = 5
ALIGN_ARTIFACT = "class5-align.json"
#: 缓存信封版本：装配字段或序列化口径变了就 +1（旧文件自然当没有缓存）。
ALIGN_CACHE_VERSION = 1
#: 整曲拼页产物与缓存信封版本（拼页字段/裁切口径变了就 +1；v2 = 首带保留帧顶，v3 = 多帧一致性拼页）。
STITCH_ARTIFACT = "class5-stitch.json"
STITCH_CACHE_VERSION = 3
#: 多帧一致性拼页默认关闭：真实 4 帧完整覆盖只有 3/13 带，且曲内重复段会误配
#: （见 plan 2026-11-11）；机制/合成测试保留，测试可 monkeypatch 为 True。
_CONSENSUS_ENABLED = False
#: 信封元数据的键名：正文之外只放复用键，读方比较语义时忽略它。
CACHE_META = "_cache"


def _frame_shas(pages: list[str]) -> list[str] | None:
    """逐帧 SHA-256；任一帧不可读时返回 None（退回旧的无信封写出，不阻断输入阶段）。"""
    try:
        return [file_sha256([page]) for page in pages]
    except OSError:
        return None


def _read_cache(path: Path, input_sha: str, frame_shas: list[str]) -> PageAssembly | None:
    """读 `_cache` 信封并重建 `PageAssembly`；旧格式/损坏/键不符一律 None（当没有缓存）。"""
    if not path.exists():
        return None
    try:
        raw = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError):
        return None
    meta = raw.get(CACHE_META) if isinstance(raw, dict) else None
    if not isinstance(meta, dict) or meta.get("version") != ALIGN_CACHE_VERSION:
        return None
    if meta.get("inputSha256") != input_sha or meta.get("frameShas") != frame_shas:
        return None
    try:
        body = raw["assembly"]
        return PageAssembly(
            bands=tuple(SystemBand(**item) for item in body["bands"]),
            dedupe=tuple(
                DedupeRecord(kept=str(item["kept"]),
                             dropped=tuple(str(dropped) for dropped in item["dropped"]),
                             reason=str(item["reason"]))
                for item in body["dedupe"]),
            frame_order=tuple(int(index) for index in body["frameOrder"]),
            order_source=str(body["orderSource"]),
            warnings=tuple(str(item) for item in body.get("warnings", [])),
        )
    except (KeyError, TypeError, ValueError):
        return None


def _save_cache(
    path: Path, input_sha: str, frame_shas: list[str], assembly: PageAssembly
) -> None:
    """写摘要正文 + `_cache` 信封 + 完整装配载荷（原子替换；正文保持旧字段供审计/GUI）。"""
    write_json(path, {
        CACHE_META: {"version": ALIGN_CACHE_VERSION, "inputSha256": input_sha,
                     "frameShas": frame_shas},
        **assembly.summary(),
        "assembly": {
            "bands": [asdict(band) for band in assembly.bands],
            "dedupe": [record.as_dict() for record in assembly.dedupe],
            "frameOrder": list(assembly.frame_order),
            "orderSource": assembly.order_source,
            "warnings": list(assembly.warnings),
        },
    })


def _emit(ctx, assembly: PageAssembly, cached: bool) -> None:
    """发 `class5.align.done`（既有字段不变，新增 `cached` 标记命中/重算）。"""
    ctx.reporter.emit(
        "input", "class5.align.done", cached=cached,
        frames=len(assembly.frame_order),
        systems=len(assembly.bands),
        deduped=sum(len(record.dropped) for record in assembly.dedupe),
        orderSource=assembly.order_source,
        warnings=list(assembly.warnings),
    )


def stage_class5_align(ctx) -> bool:
    """class-5：跑帧对齐/去重/拼页；幂等/`--resume` 命中缓存时直接读回。失败只 warning 不阻断。"""
    if int(ctx.args.input_class) != CLASS5:
        return False
    out_dir = Path(ctx.out_dir)
    artifact = out_dir / ALIGN_ARTIFACT
    force = set(getattr(ctx.args, "force", None) or ())
    resume = bool(getattr(ctx.args, "resume", False))
    input_sha = str(getattr(ctx, "sha", "") or "")
    frame_shas = _frame_shas(list(ctx.pages))
    if resume and "input" not in force and frame_shas is not None:
        cached = _read_cache(artifact, input_sha, frame_shas)
        if cached is not None:
            ctx.class5_alignment = cached
            _emit(ctx, cached, cached=True)
            return True
    try:
        assembly = align_frames(list(ctx.pages))
    except Exception as exc:  # noqa: BLE001 - 对齐失败只降级，不能阻断输入阶段
        ctx.reporter.emit(
            "input", "class5.align.failed", level="warn",
            error=type(exc).__name__, message=str(exc)[:300],
        )
        return False
    out_dir.mkdir(parents=True, exist_ok=True)
    if frame_shas is None:
        write_json(artifact, assembly.summary())  # 帧不可读（测试替身/异常输入）：退回旧格式
    else:
        _save_cache(artifact, input_sha, frame_shas, assembly)
    ctx.class5_alignment = assembly
    _emit(ctx, assembly, cached=False)
    return True


def _read_stitch_cache(
    artifact: Path, out_dir: Path, input_sha: str, frame_shas: list[str]
) -> dict | None:
    """校验 `_cache` 信封与拼页文件 sha；命中返回 (正文, 页面绝对路径)，否则 None。"""
    if not artifact.exists():
        return None
    try:
        raw = json.loads(artifact.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError):
        return None
    meta = raw.get(CACHE_META) if isinstance(raw, dict) else None
    if not isinstance(meta, dict) or meta.get("version") != STITCH_CACHE_VERSION:
        return None
    if meta.get("inputSha256") != input_sha or meta.get("frameShas") != frame_shas:
        return None
    pages, page_shas = raw.get("pages"), meta.get("pageShas")
    if not isinstance(pages, list) or not pages or not isinstance(page_shas, list):
        return None
    if len(pages) != len(page_shas):
        return None
    try:
        paths = [str(out_dir / str(item["path"])) for item in pages]
        current = [file_sha256([path]) for path in paths]
    except (KeyError, TypeError, OSError):
        return None
    if current != page_shas:
        return None
    return {"payload": raw, "paths": paths}


def _save_stitch_cache(
    artifact: Path, input_sha: str, frame_shas: list[str],
    payload: dict, page_shas: list[str],
) -> None:
    """写 `_cache` 信封 + 拼页正文（原子替换；正文含 pages/bands/frameOrder）。"""
    write_json(artifact, {
        CACHE_META: {"version": STITCH_CACHE_VERSION, "inputSha256": input_sha,
                     "frameShas": frame_shas, "pageShas": page_shas},
        **payload,
    })


def _emit_stitch(ctx, payload: dict, cached: bool) -> None:
    """发 `class5.stitch.done`：输入帧数、拼页数、系统数、是否命中缓存。"""
    ctx.reporter.emit(
        "input", "class5.stitch.done", cached=cached,
        frames=int(payload.get("frames", 0)),
        pages=len(payload.get("pages") or ()),
        systems=int(payload.get("systems", 0)),
    )


def _warn_consensus_degraded(ctx, payload: dict) -> None:
    """多帧一致性失败/尺寸不符时发 warning（拼页已回退旧像素，不阻断）。"""
    consensus = payload.get("consensus") or {}
    if consensus.get("used") is not False:
        return
    ctx.reporter.emit(
        "input", "class5.stitch.consensus.degraded", level="warn",
        error=consensus.get("error"),
        message=str(consensus.get("message", ""))[:300],
    )


def _use_stitched_pages(ctx, paths: list[str]) -> None:
    """定位输入从帧图换成拼页：同步 `ctx.pages`/`ctx.sha`（原帧登记留在 input.json）。"""
    ctx.pages = paths
    ctx.sha = file_sha256(paths)


def stage_class5_stitch(ctx) -> bool:
    """class-5：多帧输入按装配顺序机械拼成一页，后续阶段改吃拼页；单图/其它 class no-op。"""
    if int(ctx.args.input_class) != CLASS5 or len(ctx.pages) <= 1:
        return False
    out_dir = Path(ctx.out_dir)
    artifact = out_dir / STITCH_ARTIFACT
    force = set(getattr(ctx.args, "force", None) or ())
    resume = bool(getattr(ctx.args, "resume", False))
    input_sha = str(getattr(ctx, "sha", "") or "")
    frame_shas = _frame_shas(list(ctx.pages))
    if resume and "input" not in force and frame_shas is not None:
        cached = _read_stitch_cache(artifact, out_dir, input_sha, frame_shas)
        if cached is not None:
            _use_stitched_pages(ctx, cached["paths"])
            _warn_consensus_degraded(ctx, cached["payload"])
            _emit_stitch(ctx, cached["payload"], cached=True)
            return True
    assembly = getattr(ctx, "class5_alignment", None)
    if assembly is None:
        return False
    try:
        # 多帧一致性拼页在真实 4 帧上覆盖不足且曲内重复段会误配（见 plan 2026-11-11），
        # 生产默认关闭；机制与合成测试保留，待 align 侧提供跨帧系统映射后再评估开启。
        payload = stitch_pages(assembly, list(ctx.pages), out_dir,
                               consensus=_CONSENSUS_ENABLED)
    except Exception as exc:  # noqa: BLE001 - 拼页失败只降级，不能阻断输入阶段
        ctx.reporter.emit(
            "input", "class5.stitch.failed", level="warn",
            error=type(exc).__name__, message=str(exc)[:300],
        )
        return False
    paths = [str(out_dir / str(item["path"])) for item in payload["pages"]]
    page_shas = [file_sha256([path]) for path in paths]
    _save_stitch_cache(artifact, input_sha, frame_shas or [], payload, page_shas)
    _use_stitched_pages(ctx, paths)
    _warn_consensus_degraded(ctx, payload)
    _emit_stitch(ctx, payload, cached=False)
    return True


def header_crop(page_image: Image.Image, pageset: PageSet, out_dir: Path) -> Crop:
    """首页头部裁片：标题、速度在上方，拍号/调号/调弦印在第一个系统的谱号区里，

    所以裁片要一直盖到第一个系统的 TAB 带下沿，否则拍号读不到（NIGHT DANCER 实测）。
    """
    page = pageset.pages[0]
    height = page_image.size[1]
    top = 0
    bottom = height
    if page.systems:
        bottom = min(height, int(round(page.systems[0].tabY1)) + 12)
    box = (0, top, int(page.width), bottom)
    if box[3] - box[1] < 8:
        box = (0, 0, int(page.width), min(height, 80))
    crop_dir = out_dir / "crops"
    crop_dir.mkdir(parents=True, exist_ok=True)
    path = crop_dir / "header.png"
    page_image.crop(box).save(path)
    return Crop(
        path=str(path),
        box=[float(value) for value in box],
        kind="sheet",
        px=(box[2] - box[0]) * (box[3] - box[1]),
        deg=float(page.deg),
        has_clef=True,
    )


__all__ = ["ALIGN_ARTIFACT", "ALIGN_CACHE_VERSION", "CLASS5", "PageAssembly",
           "STITCH_ARTIFACT", "STITCH_CACHE_VERSION", "header_crop",
           "stage_class5_align", "stage_class5_stitch"]
