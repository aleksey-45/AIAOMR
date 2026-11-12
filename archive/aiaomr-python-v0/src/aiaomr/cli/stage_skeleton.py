"""skeleton 阶段：机器读骨架 + 一次头部模型调用只取文本字段。

机器读数（`score/skeleton_cv.py`）：拍号、调号、多小节休止、谱号、印刷小节号。
AI 只保留一次首页头部调用，取曲名 / 艺术家 / 速度 / 调弦（调弦字形模板的非留出样本
不足 3，按样本门槛暂不机器化）；其余骨架字段以机器读数为准。印刷小节号覆盖率不足
（没有印号 / 坏版式）时，多小节休止回退到原来的结构模型读（每页一次），其它字段不变。
每字段来源（cv / model / defaulted）在 `skeleton.source` 事件里逐项可审计。
"""

from __future__ import annotations

from concurrent.futures import ThreadPoolExecutor
from typing import Any

from ..kernel.contracts import KeySignature, MultiRestSection, Skeleton
from ..kernel.ir import TimeSignature
from ..measure.read import concurrency_limit
from ..measure.structure import build_page_crops, read_structure
from ..score.locate.skeleton import page_region, read_count_glyph
from ..score.locate.staff.numbers import merge_multirest, multirest_from_chain
from ..score.skeleton.read import apply_structure, read_skeleton
from ..score.skeleton_cv import (
    chain_coverage_ok,
    count_glyph_boxes,
    multirest_from_counts,
    printed_coverage_ok,
    read_skeleton_cv,
    time_signature_events,
)
from .context import RunContext
from .control import Blocked, make_provider
from .geometry_cache import SKELETON, load_skeleton, preprocess_cache_key, save_skeleton
from .stage_input import CLASS5, header_crop


def _located(pageset) -> dict[int, tuple[int, int]]:
    """显示小节 index → (页号 1 基, 系统号)。"""
    return {
        box.index: (page_number, system.id)
        for page_number, page in enumerate(pageset.pages, start=1)
        for system in page.systems
        for box in system.measures
    }


def _input_class(ctx: RunContext) -> int:
    """输入类别（class-5 走计数字形多小节休止路径）；测试用假 ctx 无 args 时按 3。"""
    args = getattr(ctx, "args", None)
    return int(getattr(args, "input_class", 3) or 3) if args is not None else 3


def _multi_rest(pageset, sections: list[tuple[int, int]]) -> list[MultiRestSection]:
    located = _located(pageset)
    out = []
    for index, count in sections:
        if index not in located:
            continue
        page_number, system_id = located[index]
        out.append(MultiRestSection(page=page_number, system=system_id, measure=index, count=count))
    return out


def _trusted_printed(chain) -> dict[int, int]:
    """印刷号链里"有值且锚到显示格"的条目：`显示格 → 印刷号`。"""
    if chain is None:
        return {}
    return {int(entry.anchor_bar): int(entry.value) for entry in chain.entries
            if entry.value is not None and entry.anchor_bar is not None}


def _page_regions(ctx: RunContext, facts) -> dict[int, tuple]:
    """每页 (灰度, cut)：优先骨架阶段的缓存，缺页现算（假 ctx / 缺图时兜底）。"""
    regions = dict(getattr(facts, "page_regions", None) or {})
    for page_number, image in enumerate(getattr(ctx, "images", None) or [], start=1):
        regions.setdefault(page_number, page_region(image))
    return regions


def _keep_confirmed(sections, present: dict[int, int | None]):
    """class-5 假段闸：段首显示格上方没有计数大号字形的一律丢弃。"""
    kept: list[tuple[int, int]] = []
    rejected: list[tuple[int, int]] = []
    for measure, count in sections:
        target = kept if int(measure) in present else rejected
        target.append((int(measure), int(count)))
    return kept, rejected


def _apply_count_multirest(ctx: RunContext, skeleton: Skeleton, facts) -> bool:
    """class-5 确定性计数字形路径：计数字形给段首、印刷号差给条数（不猜）。

    模型段里没有计数字形的假段（补格后 row7m5/count6 一类）在这里丢弃并记 warn；
    返回是否由计数字形路径贡献了段（`skeleton.source.multiRest` 的审计依据）。
    """
    present = count_glyph_boxes(ctx.pageset, _page_regions(ctx, facts))
    counted = multirest_from_counts(
        present, _trusted_printed(getattr(ctx, "printed_chain", None)))
    model = [(section.measure, section.count) for section in skeleton.multiRest]
    merged = counted
    if counted:
        merged, _added, conflicts, _from_zero = merge_multirest(counted, model)
        if conflicts:
            ctx.reporter.emit("skeleton", "skeleton.multirest_conflict", level="warn",
                              conflicts=[{"measure": measure, "kept": kept,
                                          "proposed": proposed}
                                         for measure, kept, proposed in conflicts])
    elif model:
        merged = model
    kept, rejected = _keep_confirmed(merged, present)
    if rejected:
        ctx.reporter.emit("skeleton", "skeleton.multirest_rejected", level="warn",
                          sections=[{"measure": measure, "count": count}
                                    for measure, count in rejected])
    skeleton.multiRest = _multi_rest(ctx.pageset, kept)
    return bool(counted)


def _apply_cv(ctx: RunContext, skeleton: Skeleton, facts) -> dict[str, str]:
    """机器读数覆盖模型读数；返回每字段来源（cv / model / defaulted 等）。"""
    sources: dict[str, str] = {}
    events = time_signature_events(facts)
    if events:
        # box 域事件表（初始 measure=1 + 页内印刷拍号变化）；assemble 时再映射到 IR 小节号。
        skeleton.timeSignatures = [
            TimeSignature(measure=measure, beats=beats, beatType=beat_type)
            for measure, beats, beat_type in events
        ]
        skeleton.provenance.timeSignatures = "read"
        sources["timeSignatures"] = "cv"
    else:
        sources["timeSignatures"] = (
            "model" if skeleton.provenance.timeSignatures == "read" else "defaulted"
        )
    if facts.keySignature is not None:
        key, _count = facts.keySignature
        skeleton.keySignatures = [KeySignature(measure=1, key=key)]
        skeleton.provenance.keySignatures = "read"
        sources["keySignatures"] = "cv"
    else:
        sources["keySignatures"] = (
            "model" if skeleton.provenance.keySignatures == "read" else "defaulted"
        )
    readable = printed_coverage_ok(ctx.pageset, facts.printed)
    # class-5 的 CV 印刷号在视频尺度上必错（字号带不同），覆盖不足时保留模型/计数字形
    # 路径刚写入的段；class-3 照旧用 CV 事实覆盖（四曲 sha 口径）。
    if _input_class(ctx) != CLASS5 or readable:
        skeleton.multiRest = _multi_rest(ctx.pageset, facts.multiRest)
    sources["multiRest"] = "cv" if readable else "pending"
    sources["printedMeasureNumbers"] = "cv" if facts.printed else "unread"
    sources["clef"] = "cv" if facts.clef else "constant"
    sources["tuning"] = "model" if skeleton.provenance.tuning == "read" else skeleton.provenance.tuning
    sources["tempos"] = "model" if skeleton.provenance.tempos == "read" else skeleton.provenance.tempos
    sources["title"] = skeleton.provenance.title
    sources["artist"] = skeleton.provenance.artist
    return sources


def _apply_printed_multirest(ctx: RunContext, skeleton: Skeleton, regions=None) -> None:
    """M2：用印刷号链反推多小节休止，补既有 CV 段（冲突保留旧值+报警，不阻断）。

    只在既有 multiRest 非空时补段（从零建立多小节休止属新识别能力，会改四曲行为）；
    页首/页末单边号不反推；条数 = 前后号差，且要求前一小节上方确有休止计数大号字形。
    `regions` 是骨架阶段已算好的每页 `(灰度, cut)` 缓存；缺省时按旧路现算。
    """
    chain = getattr(ctx, "printed_chain", None)
    if chain is None or not skeleton.multiRest:
        return
    located: dict[int, tuple[int, Any, Any]] = {}
    for page_number, page in enumerate(ctx.pageset.pages, start=1):
        for system in page.systems:
            for box in system.measures:
                located[box.index] = (page_number, system, box)
    cache: dict[int, tuple[Any, float]] = dict(regions) if regions else {}

    def _region(page_number: int) -> tuple[Any, float]:
        region = cache.get(page_number)
        if region is None:
            region = page_region(ctx.images[page_number - 1])
            cache[page_number] = region
        return region

    def has_count_glyph(measure_index: int) -> bool:
        item = located.get(int(measure_index))
        if item is None:
            return False
        page_number, system, box = item
        arr, cut = _region(page_number)
        deg = system.deg
        _value, present = read_count_glyph(arr, system, deg, cut, box)
        return bool(present)

    proposals = multirest_from_chain(chain, has_count_glyph)
    existing = [(section.measure, section.count) for section in skeleton.multiRest]
    merged, added, conflicts, from_zero = merge_multirest(existing, proposals)
    if conflicts:
        ctx.reporter.emit("skeleton", "skeleton.multirest_conflict", level="warn",
                          conflicts=[{"measure": measure, "kept": kept,
                                      "proposed": proposed}
                                     for measure, kept, proposed in conflicts])
    if from_zero or not added:
        return
    skeleton.multiRest = _multi_rest(ctx.pageset, list(merged))
    ctx.reporter.emit("skeleton", "skeleton.printed_multirest", added=list(added),
                      sections=len(skeleton.multiRest))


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


def _read_all(ctx: RunContext, usage: list) -> tuple[Skeleton, dict[str, str], Any]:
    """头部模型调用（文本/数字字段）+ 机器骨架读数；印刷号不足才补结构模型调用。"""
    provider = make_provider(ctx.args, ctx.out_dir)
    header = header_crop(ctx.images[0], ctx.pageset, ctx.out_dir)
    facts = read_skeleton_cv(ctx.pageset, ctx.images)
    class5 = _input_class(ctx) == CLASS5
    trusted = _trusted_printed(getattr(ctx, "printed_chain", None))
    if class5:
        # 视频尺度 CV 印刷号不可信：号链覆盖足够时走确定性计数字形路径，省一次结构调用，
        # 也避免补格后模型把 row7m5/count6 判成假段。
        structure_crops = (
            [] if chain_coverage_ok(ctx.pageset, trusted)
            else build_page_crops(ctx.pageset, ctx.images, ctx.out_dir)
        )
    else:
        structure_crops = (
            [] if printed_coverage_ok(ctx.pageset, facts.printed)
            else build_page_crops(ctx.pageset, ctx.images, ctx.out_dir)
        )
    first_system = ctx.pageset.pages[0].systems[0]
    hints = {
        "page": 1,
        "stringCount": len(first_system.tabLines),
        "callId": "skeleton",
        "title": ctx.song,
    }
    cap = concurrency_limit(ctx.cfg, provider)
    structure_workers = max(1, min(len(structure_crops), cap - 2)) if structure_crops else 1
    if structure_crops:
        ctx.reporter.emit("skeleton", "skeleton.structure.started", pages=len(structure_crops))
    with ThreadPoolExecutor(max_workers=min(1 + bool(structure_crops), cap)) as pool:
        header_future = pool.submit(
            read_skeleton, header, provider, ctx.cfg,
            emit=ctx.reporter.emit, hints=hints, on_usage=usage.append,
        )
        structure_future = pool.submit(
            read_structure, ctx.pageset, structure_crops, provider,
            emit=ctx.reporter.emit, workers=structure_workers,
        ) if structure_crops else None
        skeleton = header_future.result()
        if structure_future is not None:
            bars, usages, error = structure_future.result()
            usage.extend(usages)
            apply_structure(skeleton, bars, ctx.pageset, emit=ctx.reporter.emit)
            ctx.reporter.emit("skeleton", "skeleton.structure.done",
                              bars=len(skeleton.multiRest), error=error)
    readable = printed_coverage_ok(ctx.pageset, facts.printed)
    sources = _apply_cv(ctx, skeleton, facts)
    if class5:
        # 覆盖不足时保留模型/计数字形路径结果；来源如实写实际提供者（不写不存在的值）。
        if not readable:
            counted = _apply_count_multirest(ctx, skeleton, facts)
            if counted and skeleton.multiRest:
                sources["multiRest"] = "count_glyph"
            elif skeleton.multiRest:
                sources["multiRest"] = "model"
            else:
                sources["multiRest"] = "pending"
    elif structure_crops:
        sources["multiRest"] = "model"
    ctx.reporter.emit(
        "skeleton", "skeleton.cv.done",
        timeSignature=facts.timeSignature, keySignature=facts.keySignature,
        clef=facts.clef, printed=len(facts.printed), multiRest=len(skeleton.multiRest),
    )
    _charge_skeleton(ctx, provider, usage)
    return skeleton, sources, facts


def stage_skeleton(ctx: RunContext) -> None:
    start = ctx.stage_begin("skeleton")
    skeleton_path = ctx.out_dir / SKELETON
    usage: list = []
    force = "skeleton" in (getattr(ctx.args, "force", None) or ())
    preprocess_key = preprocess_cache_key(ctx.out_dir)
    skeleton = None if force else load_skeleton(
        skeleton_path, getattr(ctx, "sha", ""), ctx.pageset, preprocess_key)
    if skeleton is not None:
        ctx.reporter.emit("skeleton", "skeleton.cached", file=str(skeleton_path))
    else:
        skeleton, sources, facts = _read_all(ctx, usage)
        _apply_printed_multirest(ctx, skeleton, facts.page_regions)
        save_skeleton(skeleton_path, getattr(ctx, "sha", ""), ctx.pageset,
                      preprocess_key, skeleton)
        ctx.reporter.emit("skeleton", "skeleton.source", **sources)
    ctx.reporter.emit(
        "skeleton", "skeleton.done", title=skeleton.title,
        timeSignature=(skeleton.timeSignatures[0].beats if skeleton.timeSignatures else None),
    )
    ctx.stage_end("skeleton", start)
    ctx.skeleton = skeleton
    if ctx.args.until == "skeleton":
        ctx.stopped = True
