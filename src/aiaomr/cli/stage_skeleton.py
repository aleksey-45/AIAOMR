"""skeleton 阶段：一次头部裁片读全局事实，再用窄图专门定调号，最后判多小节休止。

骨架与调号的调用也花钱，usage 收集起来进预算闸（§7）。
"""

from __future__ import annotations

import json
from pathlib import Path

from ..kernel.contracts import KeySignature, Skeleton
from ..measure.global_facts import read_key_facts
from ..measure.structure import build_page_crops, read_structure
from ..score.skeleton.read import apply_structure, read_skeleton
from .context import RunContext
from .control import Blocked, make_provider
from .crops import header_crop, keysig_crop
from .helpers import write_json


def _read_key_signature(ctx: RunContext, provider, skeleton, usage: list) -> None:
    """用第一系统开头的小图专门问一次调号，覆盖整页读出来的值（调号必须定死）。"""
    key_crop = keysig_crop(ctx.images[0], ctx.pageset, ctx.out_dir)
    key = None
    if Path(key_crop.path).exists():
        ctx.reporter.emit("skeleton", "keysig.started", callId="keysig")
        key, _key_error, key_usage = read_key_facts(key_crop, provider)
        if key_usage:
            usage.append(key_usage)
        ctx.reporter.emit("skeleton", "keysig.done", key=key)
    if key:
        skeleton.keySignatures = [KeySignature(measure=1, key=key)]
        skeleton.provenance.keySignatures = "read"
        ctx.reporter.emit("skeleton", "skeleton.key_fixed", key=key)


def _read_multirest(ctx: RunContext, provider, skeleton, usage: list) -> None:
    """每页一张全部系统谱表带的 contact sheet，让模型指出多小节休止；读小节时直接跳过。"""
    structure_crops = build_page_crops(ctx.pageset, ctx.images, ctx.out_dir)
    if not structure_crops:
        return
    ctx.reporter.emit("skeleton", "skeleton.structure.started", pages=len(structure_crops))
    bars, structure_usages, structure_error = read_structure(
        ctx.pageset, structure_crops, provider, emit=ctx.reporter.emit
    )
    usage.extend(structure_usages)
    apply_structure(skeleton, bars, ctx.pageset)
    ctx.reporter.emit(
        "skeleton", "skeleton.structure.done", bars=len(skeleton.multiRest),
        error=structure_error,
    )


def _charge_skeleton(ctx: RunContext, provider, usage: list) -> None:
    """骨架阶段的调用逐次过预算闸（不累计，累计闸在读小节阶段）。"""
    if not hasattr(provider, "cost_cny"):
        return
    for item in usage:
        code = ctx.guard.charge(
            ctx.reporter, ctx.out_dir, provider, item,
            label="骨架单次调用", stage="skeleton", cumulative_check=False,
        )
        if code is not None:
            raise Blocked(code)


def stage_skeleton(ctx: RunContext) -> None:
    start = ctx.stage_begin("skeleton")
    skeleton_path = ctx.out_dir / "skeleton.json"
    usage: list = []
    if ctx.args.resume and skeleton_path.exists() and "skeleton" not in ctx.args.force:
        skeleton = Skeleton.model_validate_json(skeleton_path.read_text(encoding="utf-8"))
        ctx.reporter.emit("skeleton", "skeleton.cached", file=str(skeleton_path))
    else:
        provider = make_provider(ctx.args, ctx.out_dir)
        header = header_crop(ctx.images[0], ctx.pageset, ctx.out_dir)
        first_system = ctx.pageset.pages[0].systems[0]
        skeleton = read_skeleton(
            header, provider, ctx.cfg, emit=ctx.reporter.emit,
            hints={"page": 1, "stringCount": len(first_system.tabLines),
                   "callId": "skeleton", "title": ctx.song},
            on_usage=usage.append,
        )
        _read_key_signature(ctx, provider, skeleton, usage)
        _read_multirest(ctx, provider, skeleton, usage)
        _charge_skeleton(ctx, provider, usage)
        write_json(skeleton_path, json.loads(skeleton.model_dump_json()))
    ctx.reporter.emit(
        "skeleton", "skeleton.done", title=skeleton.title,
        timeSignature=(skeleton.timeSignatures[0].beats if skeleton.timeSignatures else None),
    )
    ctx.stage_end("skeleton", start)
    ctx.skeleton = skeleton
    if ctx.args.until == "skeleton":
        ctx.stopped = True
