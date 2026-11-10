"""TAB 字形事实的分类与复用缓存（R-14）：字形库标签、机器标签、可疑块与 `read_tab_facts`。

`reads=None` 为机器读：只用仓库内 SVG 模板先验分类，不需要模型调用；传 `reads` 为对账
模式：模型 digit 当弱种子入库，分类时排除该块自己的种子，并产出 A8/A8b 事实。
纯函数：不调模型、不写文件。裁片扫描与坐标换算在 `facts.py`。
闷音 `X` 与数字走同一条分类链，语义由 `value_of_digits` 处理。
"""

from __future__ import annotations

from collections import defaultdict
from concurrent.futures import ThreadPoolExecutor
from typing import TYPE_CHECKING

import numpy as np

from ...kernel.contracts import MeasureRead, MeasureTask, System
from ..locate.tab.glyphs import BlockValue, GlyphLibrary, normalize
from ..verify.digit_check import (
    DigitCountFact,
    GlyphFact,
    build_count_facts,
    build_glyph_facts,
)

if TYPE_CHECKING:  # 只给注解用；运行期在 read_tab_facts 里延迟 import，避免循环。
    from .facts import GlyphSample, TabFacts


def _normalized_glyphs(
    items: list[tuple[int, object, float, float, float]],
    masks_by_block: dict[int, list[np.ndarray]],
) -> list[list[np.ndarray]]:
    """每个块的归一化字形画布（块内按字形顺序）。"""
    return [
        [normalize(mask) for mask in masks_by_block.get(index, [])]
        for index, _block, _x, _left, _right in items
    ]


#: 字形分类线程数（T22d：纯读-only kNN，numpy/cv2 释放 GIL；结果与串行逐字段相同）。
_CLASSIFY_THREADS = 8


def _classify_measures(worker, measure_indices: list[int]) -> dict:
    """按小节并行跑 `worker`（每小节独立、只读库），按输入顺序返回 dict（确定性/序列化顺序不变）。"""
    workers = min(_CLASSIFY_THREADS, len(measure_indices))
    if workers <= 1:
        return {index: worker(index) for index in measure_indices}
    with ThreadPoolExecutor(max_workers=workers) as pool:
        return dict(pool.map(lambda index: (index, worker(index)), measure_indices))


def _classify_labels(
    library: GlyphLibrary,
    blocks_by_measure: dict[int, list[dict]],
    glyphs_by_measure: dict[int, list[list[np.ndarray]]],
    tags_by_block: dict[tuple[int, int], list[str]],
    tag_indices: dict[str, list[int]],
) -> dict[int, list[BlockValue | None]]:
    """每块的字形库分类结果；分类时排除该块自己的种子（对账模式），读不出给 None。"""

    def classify_measure(measure_index: int) -> list[BlockValue | None]:
        block_dicts = blocks_by_measure[measure_index]
        glyphs = glyphs_by_measure[measure_index]
        labels: list[BlockValue | None] = []
        for block_pos, block_dict in enumerate(block_dicts):
            exclude = {
                sample_index
                for tag in tags_by_block.get((measure_index, block_pos), [])
                for sample_index in tag_indices.get(tag, [])
            }
            masks = glyphs[block_pos]
            if not masks or len(masks) != block_dict["glyphs"]:
                labels.append(None)
                continue
            labels.append(library.classify_block(masks, exclude=exclude or None))
        return labels

    return _classify_measures(classify_measure, list(blocks_by_measure))


def _machine_labels(
    glyphs_by_measure: dict[int, list[list[np.ndarray]]],
    blocks_by_measure: dict[int, list[dict]],
) -> dict[int, list[BlockValue | None]]:
    """纯机器读（只用模板先验、不含模型种子）的分类结果。"""
    machine_library = GlyphLibrary()
    machine_library.add_priors()

    def classify_measure(measure_index: int) -> list[BlockValue | None]:
        glyphs = glyphs_by_measure[measure_index]
        labels: list[BlockValue | None] = []
        for block_pos, block_dict in enumerate(blocks_by_measure[measure_index]):
            masks = glyphs[block_pos]
            if not masks or len(masks) != block_dict["glyphs"]:
                labels.append(None)
            else:
                labels.append(machine_library.classify_block(masks))
        return labels

    return _classify_measures(classify_measure, list(blocks_by_measure))


def _collect_suspects(
    blocks_by_measure: dict[int, list[dict]],
    glyphs_by_measure: dict[int, list[list[np.ndarray]]],
    machine_labels: dict[int, list[BlockValue | None]],
) -> tuple[list[dict], int]:
    """机器读 abstain 的块 → 可疑清单；返回 `(suspects, abstained_blocks)`。"""
    suspects: list[dict] = []
    abstained = 0
    for measure_index, block_dicts in blocks_by_measure.items():
        for block_pos, block_dict in enumerate(block_dicts):
            if machine_labels[measure_index][block_pos] is not None:
                continue
            abstained += 1
            masks = glyphs_by_measure[measure_index][block_pos]
            reason = "glyph-count" if (not masks or len(masks) != block_dict["glyphs"]) else "abstain"
            suspects.append({"measure": measure_index, "block": block_pos,
                             "string": block_dict["string"], "reason": reason})
    return suspects, abstained


def read_tab_facts(
    tasks: list[MeasureTask],
    systems: dict[tuple[int, int], System],
    images: dict[str, np.ndarray],
    reads: list[MeasureRead] | None = None,
    prepared: dict[str, object] | None = None,
    derived: dict | None = None,
    machine_labels: dict[int, list[BlockValue | None]] | None = None,
) -> TabFacts:
    """裁片数组（+ 可选的模型读数）→ 每小节 TAB 字形标签与事实。

    **机器读（`reads=None`）**：只用仓库内 SVG 模板先验分类，这是 TAB 的默认读法；
    **对账模式（传 `reads`）**：模型 digit 当弱种子入库，并产出 A8/A8b 事实（回归用）。
    `systems`：`{(page, system_id): System}`；`images`：`{callId: 灰度数组}`。
    `prepared`：run 内的 `prepare_task` 记忆化（callId → 结果或 None），TAB 两遍链共用；
    `derived`：run 内复用缓存（第一遍填 `"glyphs"` 归一化字形，第二遍直接取）；
    `machine_labels`：第二遍复用第一遍的机器标签（纯先验分类，逐字段相同），省一次全量分类。
    """
    from . import facts  # 延迟 import：facts 是本公开入口，反向 import 本模块做 re-export。

    reads_by_index = {read.index: read for read in (reads or [])}
    library = GlyphLibrary()
    library.add_priors()
    blocks_by_measure: dict[int, list[dict]] = {}
    glyphs_by_measure: dict[int, list[list[np.ndarray]]] = {}
    cached_glyphs: dict[int, list[list[np.ndarray]]] = (
        {} if derived is None else derived.setdefault("glyphs", {}))
    samples: list[GlyphSample] = []
    tags_by_block: dict[tuple[int, int], list[str]] = defaultdict(list)

    for task in tasks:
        if prepared is None:
            task_prepared = facts.prepare_task(task, systems, images)
        elif task.callId in prepared:
            task_prepared = prepared[task.callId]
        else:
            task_prepared = facts.prepare_task(task, systems, images)
            prepared[task.callId] = task_prepared
        if task_prepared is None:
            continue
        blocks, masks_by_block, _layout, _spacing, width = task_prepared
        for measure_index, items in facts.blocks_per_measure(blocks, task, width).items():
            read = reads_by_index.get(measure_index)
            if reads is not None and (read is None or read.unreadable or not read.beats):
                continue
            if measure_index not in glyphs_by_measure:
                glyphs = cached_glyphs.get(measure_index)
                if glyphs is None:
                    glyphs = _normalized_glyphs(items, masks_by_block)
                    cached_glyphs[measure_index] = glyphs
                glyphs_by_measure[measure_index] = glyphs
            block_dicts = [{"string": int(block.string), "tied": bool(block.tied)}
                           for _index, block, _x, _left, _right in items]
            blocks_by_measure[measure_index] = facts.stored_blocks(items)
            if read is None:
                continue
            facts.add_seeds(
                library, samples, tags_by_block, task, measure_index, read,
                items, block_dicts, glyphs_by_measure[measure_index], masks_by_block,
            )

    # 机器读不做 medoid 清理（清理会把 3 个先验变体删到 <3，让整类 abstain）；
    # 清理只用于模型弱种子参与的旧对账模式。
    removed = library.clean() if reads is not None else 0
    tag_indices: dict[str, list[int]] = defaultdict(list)
    for index, (_mask, _label, origin) in enumerate(library.samples):
        tag_indices[origin].append(index)

    labels_by_measure = _classify_labels(
        library, blocks_by_measure, glyphs_by_measure, tags_by_block, tag_indices)
    machine_labels = (
        labels_by_measure if reads is None
        else (machine_labels if machine_labels is not None
              else _machine_labels(glyphs_by_measure, blocks_by_measure))
    )
    suspects, abstained = _collect_suspects(
        blocks_by_measure, glyphs_by_measure, machine_labels)

    if reads is None:
        glyph_facts: list[GlyphFact] = []
        counts: list[DigitCountFact] = []
    else:
        ordered_reads = [reads_by_index[index] for index in blocks_by_measure]
        glyph_facts = build_glyph_facts(ordered_reads, blocks_by_measure, labels_by_measure)
        counts = build_count_facts(ordered_reads, blocks_by_measure)
    return facts.TabFacts(
        blocks_by_measure=blocks_by_measure,
        labels_by_measure=labels_by_measure,
        facts=glyph_facts,
        counts=counts,
        samples=samples,
        classes=library.counts(),
        removed=removed,
        abstained_blocks=abstained,
        machine_labels_by_measure=machine_labels,
        suspects=suspects,
    )
