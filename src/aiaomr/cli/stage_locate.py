"""input 与 locate 两个阶段：登记输入、定位系统/小节网格。"""

from __future__ import annotations

import os
from concurrent.futures import ThreadPoolExecutor

from PIL import Image

from ..kernel.config import ConfigError
from ..kernel.contracts import PageSet
from ..kernel.errors import ErrorCode
from ..score import geometry_jobs
from ..score.locate.class5 import barline_closures, ui_profile, white_control_mask
from ..score.locate.page import clear_page_facts, page_facts_of
from ..score.locate.page import locate as locate_pages
from ..score.locate.skeleton import page_region
from ..score.locate.staff.numbers import read_printed_chain
from ..score.route import PageProfile
from .context import RunContext
from .control import Blocked, block
from .geometry_cache import (
    PAGESET,
    load_page_profile,
    load_pageset,
    load_printed_chain,
    pageset_cache_fresh,
    preprocess_cache_key,
    save_page_profile,
    save_pageset,
    save_printed_chain,
)
from .helpers import collect_pages, file_sha256, write_json
from .stage_input import CLASS5

#: 印刷号链报告（M2；不参与严格 sha 的 4 个产物，只供审计/GUI；`--resume` 命中即读回）。
PRINTED_CHAIN = "printed-chain.json"
#: 页面画像缓存（T7；`--resume` 命中即不重算 `PageProfile.measure`）。
PAGE_PROFILE = "page-profile.json"
#: class-5 输入净化报告（UI 掩码 + 小节线闭合证据；C1）。
CLASS5_REPORT = "class5.json"
#: 这些 `--until` 早停点用不到几何池：不提前 spawn，避免白起 15 个进程。
_PREWARM_SKIP_UNTIL = {"input", "preprocess", "locate", "skeleton"}


def _geometry_prewarm_active(ctx: RunContext) -> bool:
    """预热门控：只有「多页 class-3 冷跑」才提前起池（早停/单页/其它 class/warm 都不起）。"""
    args = getattr(ctx, "args", None)
    if args is None or getattr(args, "resume", False):
        return False
    if getattr(args, "until", "audit") in _PREWARM_SKIP_UNTIL:
        return False
    pages = getattr(ctx, "pages", None) or []
    return len(pages) >= 2 and int(getattr(args, "input_class", 3) or 3) == 3


def _prewarm_geometry_pool(ctx: RunContext) -> None:
    """T22b：在 locate 阶段提前 spawn+预热几何池，把池启动/首波藏进 locate+skeleton。"""
    if _geometry_prewarm_active(ctx):
        geometry_jobs.prewarm()


def _wait_geometry_pool(ctx: RunContext) -> None:
    """locate 结束前 join 预热任务：启动/import 的 CPU 记在 locate 阶段内（不污染 route）。"""
    if _geometry_prewarm_active(ctx):
        geometry_jobs.wait_ready()


def _input_class(ctx: RunContext) -> int:
    """输入类别（class-5 才走 UI 掩码/视频尺度号链）；测试用假 ctx 无 args 时按 3。"""
    args = getattr(ctx, "args", None)
    return int(getattr(args, "input_class", 3) or 3) if args is not None else 3


def _class5_evidence(ctx: RunContext) -> None:
    """class-5：UI 掩码只作无证据；TAB 被白控件遮时用谱表段竖线闭合小节并留证据。"""
    pages = []
    for page_number, (page, image) in enumerate(zip(ctx.pageset.pages, ctx.images), start=1):
        profile = ui_profile(image)
        arr, cut = page_region(image)
        ink = arr < cut
        white = white_control_mask(image)
        closures = []
        for system in page.systems:
            for closure in barline_closures(image, system, white, ink):
                closure = dict(closure)
                closure.update({"page": page_number, "system": system.id})
                closures.append(closure)
        pages.append({
            "page": page_number,
            "coloredRatio": round(profile.colored_ratio, 4),
            "darkRowRatio": round(profile.dark_row_ratio, 4),
            "playheadXs": list(profile.playhead_xs),
            "overlays": list(profile.overlays),
            "closedBarlines": closures,
        })
    write_json(ctx.out_dir / CLASS5_REPORT, {"version": 1, "pages": pages})
    ctx.reporter.emit(
        "locate", "class5.ui", pages=len(pages),
        overlays=[len(page["overlays"]) for page in pages],
        closed=[len(page["closedBarlines"]) for page in pages],
    )


def _numbering_grid(chain, pageset) -> list[dict]:
    """逐系统印刷号 vs 小节数对账（`number_vs_count_mismatch`）；冲突只记录不阻断。"""
    first: dict[tuple[int, int], object] = {}
    for entry in chain.entries:
        if entry.value is not None:
            # chain 的 page 是 0 基页下标；报告/对照统一用 1 基页号。
            first.setdefault((entry.page + 1, entry.system), entry)
    order: list[tuple[int, int, object]] = []
    for page_number, page in enumerate(pageset.pages, start=1):
        for system in page.systems:
            order.append((page_number, system.id, system))
    grid: list[dict] = []
    for position, (page_number, system_id, system) in enumerate(order[:-1]):
        current = first.get((page_number, system_id))
        next_page, next_system, _ = order[position + 1]
        following = first.get((next_page, next_system))
        if current is None or following is None:
            continue
        expected = int(current.value) + len(system.measures)
        if int(following.value) != expected:
            grid.append({"page": page_number, "system": system_id,
                         "claimed": int(following.value), "expected": expected,
                         "reason": "number_vs_count_mismatch"})
    return grid


def _chain_facts(ctx: RunContext, pageset) -> dict[int, tuple] | None:
    """并行算好每页 `page_region`（plain L + page_cut），供号链复用；缺图/失败返回 None。

    不能用 `PageFacts.arr`：它是彩度白化后的检测灰度，而号链的 `page_region` 是未白化的
    plain L——彩页上两者差上万像素（gallery 实测 24111/34.8M），链条目/置信度会变、等价门
    不过。这里在 4 线程小池里算，把原本串行在号链内部的 `page_region` 挪进并行段；
    缺图（旧调用/假 ctx）时回落号链旧路。"""
    images = list(getattr(ctx, "images", None) or [])
    if len(images) < len(pageset.pages):
        return None
    jobs = list(zip(pageset.pages, images))[: len(pageset.pages)]
    workers = min(len(jobs), os.cpu_count() or 1)
    try:
        with ThreadPoolExecutor(max_workers=workers) as pool:
            regions = list(pool.map(lambda job: page_region(job[1]), jobs))
    except Exception:  # noqa: BLE001 - 算不出就回落旧路（号链只是证据增强）
        return None
    return {index: region for index, region in enumerate(regions, start=1)}


def _printed_chain(ctx: RunContext, cached=None) -> None:
    """locate 后算印刷号链（M2）：命中缓存就不重算，只挂 ctx + 写报告。"""
    video_scale = _input_class(ctx) == CLASS5
    out_dir = getattr(ctx, "out_dir", None)
    if cached is not None:
        chain, grid = cached
    else:
        try:
            # 复用并行算好的 plain-L 页级事实（T16）；缺图/失败只传原参数，回落旧路。
            facts = _chain_facts(ctx, ctx.pageset)
            extra = {} if facts is None else {"facts": facts}
            chain = read_printed_chain(ctx.pageset, ctx.images,
                                       video_scale=video_scale, **extra)
        except Exception as exc:  # noqa: BLE001 - 号链只是证据增强，失败不阻断定位
            ctx.reporter.emit("locate", "printed.chain.failed", level="warn",
                              code=type(exc).__name__, message=str(exc)[:300])
            return
        grid = _numbering_grid(chain, ctx.pageset)
        if out_dir is not None:
            save_printed_chain(out_dir / PRINTED_CHAIN, getattr(ctx, "sha", ""),
                               ctx.pageset, video_scale, chain, grid)
    report = chain.report()
    ctx.printed_chain = chain
    ctx.numbering_grid = grid
    ctx.reporter.emit(
        "locate", "printed.chain", trusted=report["trusted"],
        values=report["values"], reasons=report["reasons"],
        gridUncertain=len(grid),
    )


def _idempotent_reuse(ctx: RunContext) -> bool:
    """pageset 幂等键命中 → 本次重跑按 `--resume` 语义复用已缓存阶段（spec §2.10/§7.1.4）。

    `--force locate` / `--force preprocess` 时不算命中：要重算定位就必须重新解码/预处理。"""
    force = set(getattr(ctx.args, "force", None) or ())
    if force & {"locate", "preprocess"}:
        return False
    return pageset_cache_fresh(ctx.out_dir, getattr(ctx, "sha", ""))


def stage_input(ctx: RunContext) -> None:
    """登记输入：页列表、类别、SHA-256。"""
    try:
        ctx.pages = collect_pages(ctx.args.input)
    except ConfigError as exc:
        raise Blocked(
            block(ctx.reporter, ctx.out_dir, "input", ErrorCode.E_INPUT_UNREADABLE, str(exc))
        ) from exc
    start = ctx.stage_begin("input")
    ctx.sha = file_sha256(ctx.pages)
    write_json(
        ctx.out_dir / "input.json",
        {
            "class": ctx.args.input_class,
            "kind": "image",
            "files": ctx.pages,
            "inputSha256": ctx.sha,
        },
    )
    if _idempotent_reuse(ctx):
        # 直接重跑同名命令 = 等价于 --resume：后续阶段的 `resume` 语义（preprocess 不再解码、
        # 已付过钱的读结果不重跑）全部按幂等命中生效；各阶段自己的缓存键仍逐项校验。
        ctx.args.resume = True
    # T22b：几何池在 input 结束就提前 spawn/预热，让 worker 启动/import 与 preprocess+locate
    # 重叠（locate 结束前只 join，主导成本不落在 locate 上）。
    _prewarm_geometry_pool(ctx)
    ctx.stage_end("input", start, files=len(ctx.pages))
    if ctx.args.until == "input":
        ctx.stopped = True


def _measure_profile(ctx: RunContext, cached=None) -> None:
    """locate 阶段零成本画像：命中缓存直接用，否则复用定位阶段页级事实；量不出只降级不阻断。"""
    try:
        if cached is not None:
            ctx.profile = cached
            return
        facts = [page_facts_of(page) for page in ctx.pageset.pages]
        ctx.profile = PageProfile.measure(ctx.pageset, ctx.images, facts=facts)
        out_dir = getattr(ctx, "out_dir", None)
        if out_dir is not None:
            save_page_profile(out_dir / PAGE_PROFILE, getattr(ctx, "sha", ""),
                              ctx.pageset, ctx.profile)
    except Exception:  # noqa: BLE001 - 画像只供路由审计，不能影响主链路
        ctx.profile = PageProfile()


def _resume_images(pageset: PageSet, lazy: bool) -> list:
    """`--resume` 读回 pageset 后的页图。

    画像与号链双缓存命中时只 `Image.open` 拿尺寸，像素留到 read 阶段真正需要时再解码
    （T7；页图模式可能与 locate 的 RGB 不同，但所有像素消费者都先 `convert("L")`，
    实测逐位相等）。注意 F17：read 的 `crop_plan._strip_of` 会 crop 引用条，可能把整页
    解码拉回；那份解码由 PIL 缓存保留，不重复解码。"""
    if not lazy:
        return [Image.open(page.path).convert("RGB") for page in pageset.pages]
    return [Image.open(page.path) for page in pageset.pages]


def stage_locate(ctx: RunContext) -> None:
    """定位：幂等键命中即复用 `pageset.json`/画像/号链缓存（不依赖 `--resume`），否则重跑。"""
    start = ctx.stage_begin("locate")
    pageset_path = ctx.out_dir / PAGESET
    sha = getattr(ctx, "sha", "")
    force_locate = "locate" in (getattr(ctx.args, "force", None) or ())
    video_scale = _input_class(ctx) == CLASS5
    preprocess_key = preprocess_cache_key(ctx.out_dir)
    pageset = None if force_locate else load_pageset(pageset_path, sha, preprocess_key)
    if pageset is not None:
        profile_cache = load_page_profile(ctx.out_dir / PAGE_PROFILE, sha, pageset)
        chain_cache = load_printed_chain(ctx.out_dir / PRINTED_CHAIN, sha, pageset, video_scale)
        lazy = profile_cache is not None and chain_cache is not None and not video_scale
        images = _resume_images(pageset, lazy)
        ctx.reporter.emit("locate", "locate.cached", file=str(pageset_path))
    else:
        preloaded = getattr(ctx, "preloaded_images", None) or None
        pageset, images = locate_pages(ctx.pages, ctx.args.input_class, images=preloaded,
                                       class5_closures=_input_class(ctx) == CLASS5)
        save_pageset(pageset_path, sha, preprocess_key, pageset)
        profile_cache = None if force_locate else load_page_profile(
            ctx.out_dir / PAGE_PROFILE, sha, pageset)
        chain_cache = None if force_locate else load_printed_chain(
            ctx.out_dir / PRINTED_CHAIN, sha, pageset, video_scale)
    if not pageset.pages or not any(page.systems for page in pageset.pages):
        raise Blocked(
            block(ctx.reporter, ctx.out_dir, "locate", ErrorCode.E_NO_SYSTEM, "没有找到任何合格系统")
        )
    systems = sum(len(page.systems) for page in pageset.pages)
    measures = sum(len(system.measures) for page in pageset.pages for system in page.systems)
    ctx.pageset = pageset
    ctx.images = images
    _measure_profile(ctx, cached=profile_cache)
    # 画像用完即丢：号链用自己并行算的 plain-L 事实（见 `_chain_facts`），不再需要 PageFacts；
    # 先释放检测灰度/二值数组，避免与号链的 plain-L 数组同时驻留（§12 峰值内存）。
    for page in pageset.pages:
        clear_page_facts(page)
    _printed_chain(ctx, cached=chain_cache)
    if _input_class(ctx) == CLASS5:
        _class5_evidence(ctx)
    ctx.reporter.emit("locate", "locate.done", systems=systems, measures=measures,
                      deg=pageset.degGlobal)
    # T22b：join 预热任务后再结束 locate，保证池启动成本记在 locate 阶段（route 不受污染）。
    _wait_geometry_pool(ctx)
    ctx.stage_end("locate", start, systems=systems)
    if ctx.args.until == "locate":
        ctx.stopped = True
