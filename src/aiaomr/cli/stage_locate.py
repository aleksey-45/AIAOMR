"""input 与 locate 两个阶段：登记输入、定位系统/小节网格。"""

from __future__ import annotations

import json
from pathlib import Path

from PIL import Image

from ..kernel.config import ConfigError
from ..kernel.contracts import PageSet
from ..kernel.errors import ErrorCode
from ..score.locate.page import locate as locate_pages
from ..score.route import PageProfile
from .context import RunContext
from .control import Blocked, block
from .helpers import collect_pages, file_sha256, write_json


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
    ctx.reporter.emit("locate", "locate.done", systems=systems, measures=measures,
                      deg=pageset.degGlobal)
    ctx.stage_end("locate", start, systems=systems)
    if ctx.args.until == "locate":
        ctx.stopped = True
