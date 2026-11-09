"""TAB 字形事实的中间流程（R-14）：裁片数组 + 模型读数 → 每小节字形标签与 A8 事实。

`reads=None` 为机器读：只用仓库内 SVG 模板先验分类，不需要模型调用；传 `reads` 为对账
模式：模型 digit 当弱种子入库，分类时排除该块自己的种子，并产出 A8/A8b 事实。
纯函数：不调模型、不写文件。闷音 `X` 与数字走同一条分类链，语义由 `value_of_digits` 处理。
"""

from __future__ import annotations

from collections import defaultdict
from collections.abc import Sequence
from concurrent.futures import ThreadPoolExecutor
from dataclasses import dataclass, field

import numpy as np

from ...kernel.contracts import MeasureRead, MeasureTask, System
from ...measure.align import pair_blocks_to_notes
from ..locate.tab.digits import crop_layout, scan_blocks_in_crop
from ..locate.tab.glyphs import MUTE_LABEL, BlockValue, GlyphLibrary, glyphs_of, normalize
from ..verify.digit_check import (
    DigitCountFact,
    GlyphFact,
    build_count_facts,
    build_glyph_facts,
)


def page_x_to_crop(page_x: float, crop_box: Sequence[float], image_width: float) -> float:
    """页面 x → 裁片 x（裁片像素）；与 `digits.py::crop_layout` 同一换算口径。"""
    left, _top, right, _bottom = (float(value) for value in crop_box)
    return (float(page_x) - left) / (right - left) * float(image_width)


def crop_x_to_page(crop_x: float, crop_box: Sequence[float], image_width: float) -> float:
    """裁片 x（裁片像素）→ 页面 x；`page_x_to_crop` 的逆运算。"""
    left, _top, right, _bottom = (float(value) for value in crop_box)
    return left + float(crop_x) / float(image_width) * (right - left)


@dataclass(frozen=True)
class GlyphSample:
    """一个弱标签字形样本（供审核工具做 LOO/混淆分析）。"""

    mask: np.ndarray   # normalize 后的画布
    label: str
    origin: str
    measure: int
    raw: np.ndarray | None = None  # 原始尺寸字形掩码（审核/特征实验用）


@dataclass(frozen=True)
class TabFacts:
    """一次 run 的 TAB 字形事实：块、标签、A8 事实、库统计、可疑块。"""

    blocks_by_measure: dict[int, list[dict]]
    labels_by_measure: dict[int, list[BlockValue | None]]
    facts: list[GlyphFact]
    counts: list[DigitCountFact]
    samples: list[GlyphSample]
    classes: dict[str, int]
    removed: int
    abstained_blocks: int
    # 纯机器读（只用 SVG 模板，不含模型种子）的分类结果；装配前用它的值覆盖模型 fret。
    machine_labels_by_measure: dict[int, list[BlockValue | None]] = field(default_factory=dict)
    # 机器读的可疑/失败块：模板 abstain、字形数与块不符。只有这些才需要 AI 复核。
    suspects: list[dict] = field(default_factory=list)


def _seed_digit(note) -> str | None:
    """模型音的 digit 原文；没有 digit（连音后半/休止）返回 None。"""
    digit = getattr(note, "digit", None)
    if digit is None:
        return None
    return getattr(digit, "value", None)


def _prepare_task(
    task: MeasureTask,
    systems: dict[tuple[int, int], System],
    images: dict[str, np.ndarray],
) -> tuple[list, dict[int, list[np.ndarray]], object, float, int] | None:
    """一张裁片 → `(blocks, masks_by_block, layout, spacing, width)`；不可用时返回 None。"""
    image = images.get(task.callId)
    if image is None:
        return None
    page_number = int(task.hints.get("page", 1))
    system = systems.get((page_number, int(task.hints.get("system", task.system))))
    if system is None:
        return None
    try:
        layout = crop_layout(
            system,
            task.crop.box,
            image_width=int(image.shape[1]),
            has_strip=bool(task.hints.get("hasStrip")),
            strip_px=float(task.hints.get("stripPx", 0)),
        )
    except ValueError:
        return None
    blocks = scan_blocks_in_crop(image, layout, len(system.tabLines))
    if not blocks:
        return None
    spacing = layout.spacing(int(image.shape[0]))
    if spacing <= 1.0:
        return None
    boxes = glyphs_of(image, blocks, spacing, layout.line_rows(int(image.shape[0])))
    masks_by_block: dict[int, list[np.ndarray]] = defaultdict(list)
    for box in boxes:
        masks_by_block[box.block_index].append(box.mask)
    return blocks, masks_by_block, layout, spacing, int(image.shape[1])


def _strip_px(task: MeasureTask) -> float:
    """裁片左侧拼进来的谱号引用条宽度（裁片像素，已含缩放）。"""
    return float(task.hints.get("stripPx", 0) or 0)


def crop_x_to_page_in_task(
    crop_x: float, task: MeasureTask, image_width: float
) -> float:
    """裁片 x → 页面 x；引用条（strip）不占页面横向范围，先扣掉再按主区缩放换算。"""
    left, _top, right, _bottom = (float(value) for value in task.crop.box)
    strip = _strip_px(task)
    main_width = float(image_width) - strip
    if main_width <= 0:
        return left
    return left + (float(crop_x) - strip) * (right - left) / main_width


def page_x_to_crop_in_task(
    page_x: float, task: MeasureTask, image_width: float
) -> float:
    """页面 x → 裁片 x；与 `crop_x_to_page_in_task` 互逆。"""
    left, _top, right, _bottom = (float(value) for value in task.crop.box)
    strip = _strip_px(task)
    main_width = float(image_width) - strip
    if right - left <= 0:
        return strip
    return strip + (float(page_x) - left) * main_width / (right - left)


def _blocks_per_measure(
    blocks: list, task: MeasureTask, width: float
) -> dict[int, list[tuple[int, object, float, float, float]]]:
    """数字块按裁片内 x 归进小节：`{小节: [(块下标, 块, 页面x, 页面左, 页面右)]}`。"""
    per_measure: dict[int, list[tuple[int, object, float, float, float]]] = defaultdict(list)
    for block_index, block in enumerate(blocks):
        center = (block.left + block.right) / 2.0
        page_x = crop_x_to_page_in_task(center, task, width)
        page_left = crop_x_to_page_in_task(float(block.left), task, width)
        page_right = crop_x_to_page_in_task(float(block.right), task, width)
        for box in task.measures:
            x0 = page_x_to_crop_in_task(box.x0, task, width)
            x1 = page_x_to_crop_in_task(box.x1, task, width)
            if x0 <= center < x1:
                per_measure[box.index].append(
                    (block_index, block, page_x, page_left, page_right))
                break
    return per_measure


def _stored_blocks(items: list[tuple[int, object, float, float, float]]) -> list[dict]:
    """落进 `TabFacts.blocks_by_measure` 的块字典（含页面坐标，供 R-20 onset 对账）。"""
    return [
        {
            "string": int(block.string),
            "tied": bool(block.tied),
            "glyphs": int(block.glyphs),
            "x": float(page_x),
            "xLeft": float(page_left),
            "xRight": float(page_right),
        }
        for _index, block, page_x, page_left, page_right in items
    ]


def _normalized_glyphs(
    items: list[tuple[int, object, float, float, float]],
    masks_by_block: dict[int, list[np.ndarray]],
) -> list[list[np.ndarray]]:
    """每个块的归一化字形画布（块内按字形顺序）。"""
    return [
        [normalize(mask) for mask in masks_by_block.get(index, [])]
        for index, _block, _x, _left, _right in items
    ]


def _add_seeds(
    library: GlyphLibrary,
    samples: list[GlyphSample],
    tags_by_block: dict[tuple[int, int], list[str]],
    task: MeasureTask,
    measure_index: int,
    read: MeasureRead,
    items: list[tuple[int, object, float, float, float]],
    block_dicts: list[dict],
    glyphs: list[list[np.ndarray]],
    masks_by_block: dict[int, list[np.ndarray]],
) -> None:
    """模型 digit 当弱种子：字形数与 DIGIT 字符数一致时逐字形打标签（数字或 X）。"""
    notes = [note for beat in read.beats for note in beat.notes]
    for block_pos, note_pos in pair_blocks_to_notes(notes, block_dicts):
        block_index, block, _page_x, _page_left, _page_right = items[block_pos]
        text = _seed_digit(notes[note_pos])
        masks = glyphs[block_pos]
        if not text or len(text) != block.glyphs or len(masks) != block.glyphs:
            continue
        if not all(char.isdigit() or char == "X" for char in text):
            continue
        for glyph_index, (mask, char) in enumerate(zip(masks, text)):
            tag = f"{task.callId}:{measure_index}:{block_index}:{glyph_index}"
            library.add(mask, char, origin=tag)
            raw = masks_by_block.get(block_index, [])[glyph_index]
            samples.append(
                GlyphSample(mask=mask, label=char, origin=tag,
                            measure=measure_index, raw=raw)
            )
            tags_by_block[(measure_index, block_index)].append(tag)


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
    `prepared`：run 内的 `_prepare_task` 记忆化（callId → 结果或 None），TAB 两遍链共用；
    `derived`：run 内复用缓存（第一遍填 `"glyphs"` 归一化字形，第二遍直接取）；
    `machine_labels`：第二遍复用第一遍的机器标签（纯先验分类，逐字段相同），省一次全量分类。
    """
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
            task_prepared = _prepare_task(task, systems, images)
        elif task.callId in prepared:
            task_prepared = prepared[task.callId]
        else:
            task_prepared = _prepare_task(task, systems, images)
            prepared[task.callId] = task_prepared
        if task_prepared is None:
            continue
        blocks, masks_by_block, _layout, _spacing, width = task_prepared
        for measure_index, items in _blocks_per_measure(blocks, task, width).items():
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
            blocks_by_measure[measure_index] = _stored_blocks(items)
            if read is None:
                continue
            _add_seeds(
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
        facts: list[GlyphFact] = []
        counts: list[DigitCountFact] = []
    else:
        ordered_reads = [reads_by_index[index] for index in blocks_by_measure]
        facts = build_glyph_facts(ordered_reads, blocks_by_measure, labels_by_measure)
        counts = build_count_facts(ordered_reads, blocks_by_measure)
    return TabFacts(
        blocks_by_measure=blocks_by_measure,
        labels_by_measure=labels_by_measure,
        facts=facts,
        counts=counts,
        samples=samples,
        classes=library.counts(),
        removed=removed,
        abstained_blocks=abstained,
        machine_labels_by_measure=machine_labels,
        suspects=suspects,
    )
