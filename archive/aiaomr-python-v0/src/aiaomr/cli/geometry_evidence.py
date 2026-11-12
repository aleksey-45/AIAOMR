"""read 阶段的几何证据链：裁片任务规划 + 几何节奏池提交/收集 + TAB 字形两遍。

从 `stage_read.py` 拆出（400 行预算）；`stage_read()` 的模式选择、可疑小节模型复核与
多小节休止补齐仍留在 `stage_read.py`。原模块继续 re-export 这里的入口名。
"""

from __future__ import annotations

import time

from ..measure.crop_plan import plan, plan_in_memory
from ..score.geometry_measures import build_reads
from ..score.rhythm_second_opinion import (
    collect_geometry as collect_geometry_pool,
)
from ..score.rhythm_second_opinion import (
    submit_geometry as submit_geometry_pool,
)
from .bridges import collect_tab_facts
from .bridges import detect_slides as _geometry_slides
from .context import RunContext
from .geometry_cache import (
    TAB_GEOMETRY,
    load_geometry_cache,
    load_tab_geometry,
    save_geometry_cache,
    save_tab_geometry,
)
from .helpers import RHYTHM_GEOMETRY

#: 只有 class-3（电脑导出图）用内存裁片；class≠3 的模型模式保持旧写盘路径不变。
MEMORY_CROP_CLASS = 3


def tab_cache_hit(ctx: RunContext) -> bool:
    """TAB 证据缓存是否命中：命中时裁片只用于产任务元数据，不渲染像素。"""
    if "read" in ctx.args.force:
        return False
    return load_tab_geometry(
        ctx.out_dir / TAB_GEOMETRY, ctx.sha, ctx.pageset) is not None


def plan_tasks(ctx: RunContext, render: bool = True) -> tuple[list, dict, dict]:
    """按页规划裁片任务（class-3 内存、其余写盘）；返回 `(tasks, 灰度数组, 新渲染 RGB)`。"""
    tasks: list = []
    images: dict = {}
    rendered: dict = {}
    skip_measures = {section.measure for section in ctx.skeleton.multiRest}
    memory = ctx.args.input_class == MEMORY_CROP_CLASS
    for index, (page, image) in enumerate(zip(ctx.pageset.pages, ctx.images)):
        page_dir = ctx.out_dir / f"page{index + 1:02d}"
        if not memory:
            tasks.extend(
                plan(
                    image,
                    page.systems,
                    page_dir,
                    ctx.cfg,
                    page_index=index,
                    skip_measures=skip_measures,
                    reuse=bool(ctx.args.resume),
                )
            )
            continue
        page_tasks, page_images, page_rendered = plan_in_memory(
            image,
            page.systems,
            page_dir,
            ctx.cfg,
            page_index=index,
            skip_measures=skip_measures,
            render=render,
        )
        tasks.extend(page_tasks)
        images.update(page_images)
        rendered.update(page_rendered)
    return tasks, images, rendered


def submit_geometry(ctx: RunContext) -> tuple[dict, object]:
    """读几何缓存并在 plan 前提交几何池；提交口径是任务覆盖集的超集，collect 时按任务过滤。"""
    path = ctx.out_dir / RHYTHM_GEOMETRY
    cached = load_geometry_cache(path, ctx.sha, ctx.skeleton.timeSignatures, ctx.pageset)
    skip = {section.measure for section in ctx.skeleton.multiRest}
    wanted = sorted({
        int(box.index)
        for page in ctx.pageset.pages
        for system in page.systems
        for box in system.measures
        if int(box.index) not in skip
    })
    missing = [measure for measure in wanted if measure not in cached]
    job = submit_geometry_pool(ctx.pageset, ctx.images, ctx.skeleton.timeSignatures, missing)
    return cached, job


def collect_geometry(ctx: RunContext, cached: dict, tasks: list, job) -> dict:
    """收几何池结果并落盘：只保留任务覆盖的小节，缓存内容与旧路径一致。"""
    measures = sorted({int(box.index) for task in tasks for box in task.measures})
    job.collect_start = time.perf_counter()
    results = collect_geometry_pool(job)
    job.collect_end = time.perf_counter()
    computed = dict(cached)
    computed.update(
        {measure: results[measure] for measure in measures if measure in results})
    if [measure for measure in measures if measure not in cached]:
        save_geometry_cache(ctx.out_dir / RHYTHM_GEOMETRY, ctx.sha,
                            ctx.skeleton.timeSignatures, ctx.pageset, computed)
    return {measure: computed[measure] for measure in measures if measure in computed}


def tab_first_pass(ctx: RunContext, tasks: list, prepared: dict, derived: dict) -> tuple:
    """TAB 字形链第一遍 + 滑弦检测（不依赖几何节奏）；返回缓存命中标记或两遍的输入。"""
    path = ctx.out_dir / TAB_GEOMETRY
    if "read" not in ctx.args.force:
        cached = load_tab_geometry(path, ctx.sha, ctx.pageset)
        if cached is not None:
            return "cached", cached
    tab1 = collect_tab_facts(tasks, ctx.pageset, None, images=ctx.crop_images,
                             prepared=prepared, derived=derived)
    slides = _geometry_slides(ctx.pageset, ctx.crop_images, tasks)
    return "fresh", (tab1, slides)


def tab_evidence(ctx: RunContext, rhythms: dict, tasks: list, first: tuple,
                 prepared: dict, derived: dict) -> tuple:  # noqa: E501 - 参数多
    """第二遍自举读：两遍共用 `prepared`/`derived`，并复用第一遍机器标签（T22d）。"""
    kind, payload = first
    if kind == "cached":
        return payload
    tab1, slides = payload
    if tab1 is None:
        return None, None, slides
    seeded = build_reads(
        rhythms,
        tab1.blocks_by_measure,
        tab1.machine_labels_by_measure,
        tasks,
        ctx.skeleton.tuning,
        slides,
    )
    tab2 = collect_tab_facts(
        tasks, ctx.pageset, list(seeded.reads), images=ctx.crop_images,
        prepared=prepared, derived=derived,
        machine_labels=tab1.machine_labels_by_measure)
    if tab2 is not None:
        save_tab_geometry(ctx.out_dir / TAB_GEOMETRY, ctx.sha, ctx.pageset, tab1, tab2, slides)
    return tab1, tab2, slides
