"""TAB 字形事实的中间流程（R-14）：裁片数组 + 模型读数 → 每小节字形标签与 A8 事实。

为什么独立成模块而不是写在 CLI 里：这是可单测、可复用的领域逻辑（读裁片 → 扫块 →
切字形 → 自举库 → 清理 → 分类 → 配成事实），CLI 只负责"把裁片打开成数组、调用、把
事实交给验算层"。纯函数：不调模型、不写文件。

闷音 `X` 和其他标签走同一条链：能入库、能投票、能分类、A8 按标签相等对账；
只有 `value_of_digits` 对 X 返回 None（不是品数）——语义层的事，这里不特殊处理。
"""

from __future__ import annotations

from collections import defaultdict
from dataclasses import dataclass

import numpy as np

from ...kernel.contracts import MeasureRead, MeasureTask, System
from ..locate.tab.digits import crop_layout, scan_blocks_in_crop
from ..locate.tab.glyphs import BlockValue, GlyphLibrary, glyphs_of, normalize
from ..verify.digit_check import (
    DigitCountFact,
    GlyphFact,
    build_count_facts,
    build_glyph_facts,
)
from ...measure.read import pair_blocks_to_notes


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
    """一次 run 的 TAB 字形事实：块、标签、A8 事实、库统计。"""

    blocks_by_measure: dict[int, list[dict]]
    labels_by_measure: dict[int, list[BlockValue | None]]
    facts: list[GlyphFact]
    counts: list[DigitCountFact]
    samples: list[GlyphSample]
    classes: dict[str, int]
    removed: int
    abstained_blocks: int


def _seed_digit(note) -> str | None:
    """模型音的 digit 原文；没有 digit（连音后半/休止）返回 None。"""
    digit = getattr(note, "digit", None)
    if digit is None:
        return None
    return getattr(digit, "value", None)


def read_tab_facts(
    tasks: list[MeasureTask],
    systems: dict[tuple[int, int], System],
    images: dict[str, np.ndarray],
    reads: list[MeasureRead],
) -> TabFacts:
    """裁片数组 + 模型读数 → 每小节字形标签 / A8 事实。

    `systems`：`{(page, system_id): System}`；`images`：`{callId: 灰度数组}`。
    库按本次 run 自建（种子 = 模型 digit，数字和 X 都收），清理后分类；
    分类时**排除该块自己的种子**（否则错种子会自证）。
    """
    reads_by_index = {read.index: read for read in reads}
    library = GlyphLibrary()
    library.add_priors()
    blocks_by_measure: dict[int, list[dict]] = {}
    glyphs_by_measure: dict[int, list[list[np.ndarray]]] = {}
    samples: list[GlyphSample] = []
    tags_by_block: dict[tuple[int, int], list[str]] = defaultdict(list)

    for task in tasks:
        image = images.get(task.callId)
        if image is None:
            continue
        page_number = int(task.hints.get("page", 1))
        system = systems.get((page_number, int(task.hints.get("system", task.system))))
        if system is None:
            continue
        try:
            layout = crop_layout(
                system,
                task.crop.box,
                image_width=int(image.shape[1]),
                has_strip=bool(task.hints.get("hasStrip")),
                strip_px=float(task.hints.get("stripPx", 0)),
            )
        except ValueError:
            continue
        blocks = scan_blocks_in_crop(image, layout, len(system.tabLines))
        if not blocks:
            continue
        spacing = layout.spacing(int(image.shape[0]))
        if spacing <= 1.0:
            continue
        boxes = glyphs_of(image, blocks, spacing, layout.line_rows(int(image.shape[0])))
        masks_by_block: dict[int, list[np.ndarray]] = defaultdict(list)
        for box in boxes:
            masks_by_block[box.block_index].append(box.mask)

        left, top, right, bottom = (float(value) for value in task.crop.box)
        width = float(image.shape[1])
        per_measure_blocks: dict[int, list[tuple[int, object]]] = defaultdict(list)
        for block_index, block in enumerate(blocks):
            center = (block.left + block.right) / 2.0
            for box in task.measures:
                x0 = (box.x0 - left) / (right - left) * width
                x1 = (box.x1 - left) / (right - left) * width
                if x0 <= center < x1:
                    per_measure_blocks[box.index].append((block_index, block))
                    break

        for measure_index, items in per_measure_blocks.items():
            read = reads_by_index.get(measure_index)
            if read is None or read.unreadable or not read.beats:
                continue
            notes = [note for beat in read.beats for note in beat.notes]
            if not notes:
                continue
            block_dicts = [{"string": int(block.string), "tied": bool(block.tied)} for _index, block in items]
            blocks_by_measure[measure_index] = [
                {"string": int(block.string), "tied": bool(block.tied), "glyphs": int(block.glyphs)}
                for _index, block in items
            ]
            glyphs_by_measure[measure_index] = [
                [normalize(mask) for mask in masks_by_block.get(index, [])] for index, _block in items
            ]
            # 种子：模型 digit 与块字形数一致时，逐字形打弱标签（数字或 X）。
            for block_pos, note_pos in pair_blocks_to_notes(notes, block_dicts):
                block_index, block = items[block_pos]
                text = _seed_digit(notes[note_pos])
                masks = glyphs_by_measure[measure_index][block_pos]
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

    removed = library.clean()
    tag_indices: dict[str, list[int]] = defaultdict(list)
    for index, (_mask, _label, origin) in enumerate(library.samples):
        tag_indices[origin].append(index)

    labels_by_measure: dict[int, list[BlockValue | None]] = {}
    abstained = 0
    for measure_index, block_dicts in blocks_by_measure.items():
        labels: list[BlockValue | None] = []
        for block_pos, _block_dict in enumerate(block_dicts):
            exclude = {
                sample_index
                for tag in tags_by_block.get((measure_index, block_pos), [])
                for sample_index in tag_indices.get(tag, [])
            }
            masks = glyphs_by_measure[measure_index][block_pos]
            if not masks or len(masks) != _block_dict["glyphs"]:
                labels.append(None)
                abstained += 1
                continue
            value = library.classify_block(masks, exclude=exclude or None)
            if value is None:
                abstained += 1
            labels.append(value)
        labels_by_measure[measure_index] = labels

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
    )
