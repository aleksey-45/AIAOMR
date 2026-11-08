"""input 与 locate 两个阶段：登记输入、定位系统/小节网格。"""

from __future__ import annotations

import json
from pathlib import Path

from PIL import Image

from ..kernel.config import ConfigError
from ..kernel.contracts import PageSet
from ..kernel.errors import ErrorCode
from ..score.locate.class5 import barline_closures, ui_profile
from ..score.locate.page import locate as locate_pages
from ..score.locate.staff.numbers import read_printed_chain
from ..score.route import PageProfile
from .context import RunContext
from .control import Blocked, block
from .helpers import collect_pages, file_sha256, write_json

#: 印刷号链报告（M2；不参与严格 sha 的 4 个产物，只供审计/GUI）。
PRINTED_CHAIN = "printed-chain.json"
#: class-5 输入净化报告（UI 掩码 + 小节线闭合证据；C1）。
CLASS5_REPORT = "class5.json"


def _input_class(ctx: RunContext) -> int:
    """输入类别（class-5 才走 UI 掩码/视频尺度号链）；测试用假 ctx 无 args 时按 3。"""
    args = getattr(ctx, "args", None)
    return int(getattr(args, "input_class", 3) or 3) if args is not None else 3


def _class5_evidence(ctx: RunContext) -> None:
    """class-5：UI 掩码只作无证据；TAB 被遮时用谱表段竖线闭合小节并留证据。"""
    pages = []
    for page_number, (page, image) in enumerate(zip(ctx.pageset.pages, ctx.images), start=1):
        profile = ui_profile(image)
        closures = []
        for system in page.systems:
            for closure in barline_closures(image, system, profile.mask):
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
    ctx.class5_profile = pages
    ctx.reporter.emit(
        "locate", "class5.ui", pages=len(pages),
        overlays=[len(page["overlays"]) for page in pages],
        closed=[len(page["closedBarlines"]) for page in pages],
    )


def _printed_chain(ctx: RunContext) -> None:
    """locate 后算印刷号链（M2）：只挂 ctx + 写报告，不改 judgements/缓存等严格产物。"""
    video_scale = _input_class(ctx) == 5
    try:
        chain = read_printed_chain(ctx.pageset, ctx.images, video_scale=video_scale)
    except Exception as exc:  # noqa: BLE001 - 号链只是证据增强，失败不阻断定位
        ctx.reporter.emit("locate", "printed.chain.failed", level="warn",
                          code=type(exc).__name__, message=str(exc)[:300])
        return
    grid: list[dict] = []
    first: dict[tuple[int, int], object] = {}
    for entry in chain.entries:
        if entry.value is not None:
            # chain 的 page 是 0 基页下标；报告/对照统一用 1 基页号。
            first.setdefault((entry.page + 1, entry.system), entry)
    order: list[tuple[int, int, object]] = []
    for page_number, page in enumerate(ctx.pageset.pages, start=1):
        for system in page.systems:
            order.append((page_number, system.id, system))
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
    report = chain.report()
    write_json(ctx.out_dir / PRINTED_CHAIN, {
        "version": 1, "chain": report, "gridUncertain": grid,
    })
    ctx.printed_chain = chain
    ctx.numbering_grid = grid
    ctx.reporter.emit(
        "locate", "printed.chain", trusted=report["trusted"],
        values=report["values"], reasons=report["reasons"],
        gridUncertain=len(grid),
    )


def stage_input(ctx: RunContext) -> None:
    """登记输入：页列表、类别、SHA-256。"""
    try:
        ctx.pages = collect_pages(ctx.args.input)
    except ConfigError as exc:
        raise Blocked(block(ctx.reporter, ctx.out_dir, "input", ErrorCode.E_INPUT_UNREADABLE, str(exc)))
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
    ctx.stage_end("input", start, files=len(ctx.pages))
    if ctx.args.until == "input":
        ctx.stopped = True


def _measure_profile(ctx: RunContext) -> None:
    """input 阶段零成本画像：复用定位层已有 CV 指标，量不出只降级不阻断。"""
    try:
        ctx.profile = PageProfile.measure(ctx.pageset, ctx.images)
    except Exception:  # noqa: BLE001 - 画像只供路由审计，不能影响主链路
        ctx.profile = PageProfile()


def stage_locate(ctx: RunContext) -> None:
    """定位：`--resume` 时优先复用 `pageset.json`，否则重跑几何定位。"""
    start = ctx.stage_begin("locate")
    pageset_path = ctx.out_dir / "pageset.json"
    if ctx.args.resume and pageset_path.exists():
        pageset = PageSet.model_validate_json(pageset_path.read_text(encoding="utf-8"))
        images = [Image.open(page.path).convert("RGB") for page in pageset.pages]
        ctx.reporter.emit("locate", "locate.cached", file=str(pageset_path))
    else:
        pageset, images = locate_pages(ctx.pages, ctx.args.input_class)
        write_json(pageset_path, json.loads(pageset.model_dump_json()))
    if not pageset.pages or not any(page.systems for page in pageset.pages):
        raise Blocked(
            block(ctx.reporter, ctx.out_dir, "locate", ErrorCode.E_NO_SYSTEM, "没有找到任何合格系统")
        )
    systems = sum(len(page.systems) for page in pageset.pages)
    measures = sum(len(system.measures) for page in pageset.pages for system in page.systems)
    ctx.pageset = pageset
    ctx.images = images
    _measure_profile(ctx)
    _printed_chain(ctx)
    if _input_class(ctx) == 5:
        _class5_evidence(ctx)
    ctx.reporter.emit("locate", "locate.done", systems=systems, measures=measures,
                      deg=pageset.degGlobal)
    ctx.stage_end("locate", start, systems=systems)
    if ctx.args.until == "locate":
        ctx.stopped = True
