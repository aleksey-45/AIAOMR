"""skeleton 阶段：并发读出全局事实（头部 / 调号 / 多小节休止），结果按固定顺序合并。

三路模型调用彼此没有依赖：首页头部 1 次、调号窄图 1 次、每页结构 1 次（RD-12）。用线程池
并发发出（与 `measure/read.py` 同一模型：每个请求的 prompt/图片/max_tokens 与串行逐字节一致，
结果按 header → keysig → structure（页序）固定顺序合并）。usage 先收集、再统一过预算闸（§7），
所以记账顺序与串行一致；失败语义（缺项兜底、报警不阻断、预算阻断）不变。
"""

from __future__ import annotations

import json
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

from ..kernel.contracts import KeySignature, Skeleton
from ..measure.global_facts import read_key_facts
from ..measure.structure import build_page_crops, read_structure
from ..score.skeleton.read import apply_structure, read_skeleton
from .context import RunContext
from .control import Blocked, make_provider
from .crops import header_crop, keysig_crop
from .helpers import write_json


def _apply_key(ctx: RunContext, skeleton: Skeleton, key: str | None) -> None:
    """调号窄图结果覆盖整页读出来的值（调号必须定死）。"""
    if not key:
        return
    skeleton.keySignatures = [KeySignature(measure=1, key=key)]
    skeleton.provenance.keySignatures = "read"
    ctx.reporter.emit("skeleton", "skeleton.key_fixed", key=key)


def _apply_multirest(
    ctx: RunContext, skeleton: Skeleton, bars: list, error: str | None
) -> None:
    """把多小节休止映射进骨架（RD-12）；读取失败只记事件，不阻断。"""
    apply_structure(skeleton, bars, ctx.pageset)
    ctx.reporter.emit(
        "skeleton", "skeleton.structure.done",
        bars=len(skeleton.multiRest), error=error,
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


def _read_parallel(ctx: RunContext, usage: list) -> Skeleton:
    """并行读三路事实并合并；usage 按串行发出顺序写进 `usage`。"""
    provider = make_provider(ctx.args, ctx.out_dir)
    header = header_crop(ctx.images[0], ctx.pageset, ctx.out_dir)
    key_crop = keysig_crop(ctx.images[0], ctx.pageset, ctx.out_dir)
    structure_crops = build_page_crops(ctx.pageset, ctx.images, ctx.out_dir)
    first_system = ctx.pageset.pages[0].systems[0]
    hints = {
        "page": 1,
        "stringCount": len(first_system.tabLines),
        "callId": "skeleton",
        "title": ctx.song,
    }
    cap = max(1, int(ctx.cfg.provider.max_concurrency))
    has_key = Path(key_crop.path).exists()
    if has_key:
        ctx.reporter.emit("skeleton", "keysig.started", callId="keysig")
    if structure_crops:
        ctx.reporter.emit("skeleton", "skeleton.structure.started", pages=len(structure_crops))
    # structure 页并发与 header/keysig 同时跑：给另两路各留一个并发名额。
    structure_workers = max(1, min(len(structure_crops), cap - 2)) if structure_crops else 1
    task_count = 1 + (1 if has_key else 0) + (1 if structure_crops else 0)
    header_usage: list = []
    key_usage: list = []
    with ThreadPoolExecutor(max_workers=min(task_count, cap)) as pool:
        header_future = pool.submit(
            read_skeleton, header, provider, ctx.cfg,
            emit=ctx.reporter.emit, hints=hints, on_usage=header_usage.append,
        )
        key_future = pool.submit(read_key_facts, key_crop, provider) if has_key else None
        structure_future = pool.submit(
            read_structure, ctx.pageset, structure_crops, provider,
            emit=ctx.reporter.emit, workers=structure_workers,
        ) if structure_crops else None

        skeleton = header_future.result()
        key = None
        if key_future is not None:
            key, _error, one_usage = key_future.result()
            if one_usage:
                key_usage.append(one_usage)
        bars: list = []
        structure_usages: list = []
        structure_error: str | None = None
        if structure_future is not None:
            bars, structure_usages, structure_error = structure_future.result()

    # 合并顺序固定：header → keysig → structure（页序）；与串行的记账顺序一致。
    usage.extend(header_usage)
    usage.extend(key_usage)
    usage.extend(structure_usages)
    if key_future is not None:
        ctx.reporter.emit("skeleton", "keysig.done", key=key)
    _apply_key(ctx, skeleton, key)
    if structure_crops:
        _apply_multirest(ctx, skeleton, bars, structure_error)
    _charge_skeleton(ctx, provider, usage)
    return skeleton


def stage_skeleton(ctx: RunContext) -> None:
    start = ctx.stage_begin("skeleton")
    skeleton_path = ctx.out_dir / "skeleton.json"
    usage: list = []
    if ctx.args.resume and skeleton_path.exists() and "skeleton" not in ctx.args.force:
        skeleton = Skeleton.model_validate_json(skeleton_path.read_text(encoding="utf-8"))
        ctx.reporter.emit("skeleton", "skeleton.cached", file=str(skeleton_path))
    else:
        skeleton = _read_parallel(ctx, usage)
        write_json(skeleton_path, json.loads(skeleton.model_dump_json()))
    ctx.reporter.emit(
        "skeleton", "skeleton.done", title=skeleton.title,
        timeSignature=(skeleton.timeSignatures[0].beats if skeleton.timeSignatures else None),
    )
    ctx.stage_end("skeleton", start)
    ctx.skeleton = skeleton
    if ctx.args.until == "skeleton":
        ctx.stopped = True
