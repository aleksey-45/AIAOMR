"""TAB 字形事实：裁片准备、页面↔裁片坐标、块归小节与弱种子（R-14）。

原 `facts_scan.py` 的扫描实现已收回本文件（合并后 <400 行）；`read_tab_facts` 的编排与
字形分类仍在 `facts_cache.py`。纯函数：不调模型、不写文件。

code-health: facade-reexports —— 本文件同时是 §5.2/既有 import 的路径锚点：扫描实现直接
定义在这里，`read_tab_facts` 与 `facts_cache.py` 的私有实现名继续从这里 re-export；
`facts_cache` 反向延迟 import 本模块的扫描名，避免 import 期循环。
"""

from __future__ import annotations

from collections import defaultdict
from collections.abc import Sequence
from dataclasses import dataclass, field

import numpy as np

from ...kernel.contracts import MeasureRead, MeasureTask, System
from ...measure.align import pair_blocks_to_notes
from ..locate.tab.digits import crop_layout, scan_blocks_in_crop
from ..locate.tab.glyphs import BlockValue, GlyphLibrary, glyphs_of
from ..verify.digit_check import DigitCountFact, GlyphFact
from . import facts_cache as _cache

__all__ = [
    "GlyphSample",
    "TabFacts",
    "crop_x_to_page",
    "crop_x_to_page_in_task",
    "page_x_to_crop",
    "page_x_to_crop_in_task",
    "read_tab_facts",
]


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


def seed_digit(note) -> str | None:
    """模型音的 digit 原文；没有 digit（连音后半/休止）返回 None。"""
    digit = getattr(note, "digit", None)
    if digit is None:
        return None
    return getattr(digit, "value", None)


def prepare_task(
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


def strip_px(task: MeasureTask) -> float:
    """裁片左侧拼进来的谱号引用条宽度（裁片像素，已含缩放）。"""
    return float(task.hints.get("stripPx", 0) or 0)


def crop_x_to_page_in_task(
    crop_x: float, task: MeasureTask, image_width: float
) -> float:
    """裁片 x → 页面 x；引用条（strip）不占页面横向范围，先扣掉再按主区缩放换算。"""
    left, _top, right, _bottom = (float(value) for value in task.crop.box)
    strip = strip_px(task)
    main_width = float(image_width) - strip
    if main_width <= 0:
        return left
    return left + (float(crop_x) - strip) * (right - left) / main_width


def page_x_to_crop_in_task(
    page_x: float, task: MeasureTask, image_width: float
) -> float:
    """页面 x → 裁片 x；与 `crop_x_to_page_in_task` 互逆。"""
    left, _top, right, _bottom = (float(value) for value in task.crop.box)
    strip = strip_px(task)
    main_width = float(image_width) - strip
    if right - left <= 0:
        return strip
    return strip + (float(page_x) - left) * main_width / (right - left)


def blocks_per_measure(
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


def stored_blocks(items: list[tuple[int, object, float, float, float]]) -> list[dict]:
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


def add_seeds(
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
        text = seed_digit(notes[note_pos])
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


# 旧 facade 的私有别名（外部按这些名字 import/引用）。
_seed_digit, _prepare_task, _strip_px = seed_digit, prepare_task, strip_px
_blocks_per_measure, _stored_blocks, _add_seeds = blocks_per_measure, stored_blocks, add_seeds

# 读入口与分类实现在 `facts_cache.py`（本文件收扫描实现，仍保留旧 re-export 名）。
read_tab_facts = _cache.read_tab_facts
_normalized_glyphs = _cache._normalized_glyphs
_CLASSIFY_THREADS = _cache._CLASSIFY_THREADS
_classify_measures = _cache._classify_measures
_classify_labels = _cache._classify_labels
_machine_labels = _cache._machine_labels
_collect_suspects = _cache._collect_suspects
