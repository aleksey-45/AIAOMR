"""TAB 字形事实的中间流程（R-14）：裁片数组 + 模型读数 → 每小节字形标签与 A8 事实。

为什么独立成模块而不是写在 CLI 里：这是可单测、可复用的领域逻辑（读裁片 → 扫块 →
切字形 → 自举库 → 清理 → 分类 → 配成事实），CLI 只负责"把裁片打开成数组、调用、把
事实交给验算层"。纯函数：不调模型、不写文件。

闷音 `X` 和其他标签走同一条链：能入库、能投票、能分类、A8 按标签相等对账；
只有 `value_of_digits` 对 X 返回 None（不是品数）——语义层的事，这里不特殊处理。
"""

from __future__ import annotations

from collections import defaultdict
from collections.abc import Sequence
from dataclasses import dataclass, field

import numpy as np

from ...kernel.contracts import MeasureRead, MeasureTask, System
from ...kernel.ir import Digit
from ..locate.tab.digits import crop_layout, scan_blocks_in_crop
from ..locate.tab.glyphs import MUTE_LABEL, BlockValue, GlyphLibrary, glyphs_of, normalize
from ..verify.digit_check import (
    DigitCountFact,
    GlyphFact,
    build_count_facts,
    build_glyph_facts,
)
from ...measure.read import pair_blocks_to_notes


def page_x_to_crop(page_x: float, crop_box: Sequence[float], image_width: float) -> float:
    """页面 x → 裁片 x（裁片像素）。

    与 `locate/tab/digits.py::crop_layout` 的换算同一口径（裁片 box 是页面坐标，
    `image_width` 是裁片图宽——上采样后可能大于页面宽度）。抽成函数避免两处漂移。
    """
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


def read_tab_facts(
    tasks: list[MeasureTask],
    systems: dict[tuple[int, int], System],
    images: dict[str, np.ndarray],
    reads: list[MeasureRead] | None = None,
) -> TabFacts:
    """裁片数组（+ 可选的模型读数）→ 每小节 TAB 字形标签与事实。

    **机器读（`reads=None`）**：只用仓库内 SVG 模板先验分类，不需要任何模型调用，
    这是 TAB 的默认读法；模型 digit 只在可疑/失败复核时用。
    **对账模式（传 `reads`）**：模型 digit 当弱种子入库，分类时排除该块自己的种子，
    并产出 A8/A8b 事实（旧流程，保留给复核/回归）。

    `systems`：`{(page, system_id): System}`；`images`：`{callId: 灰度数组}`。
    """
    reads_by_index = {read.index: read for read in (reads or [])}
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

        width = float(image.shape[1])
        # 块字典除了裁片坐标的 string/tied/glyphs，还带页面坐标的 x/xLeft/xRight，
        # 供 TAB onset x-anchor 对账用（块中心/左右缘由 crop box 换算回页面坐标）。
        per_measure_blocks: dict[int, list[tuple[int, object, float, float, float]]] = defaultdict(list)
        for block_index, block in enumerate(blocks):
            center = (block.left + block.right) / 2.0
            page_x = crop_x_to_page(center, task.crop.box, width)
            page_left = crop_x_to_page(float(block.left), task.crop.box, width)
            page_right = crop_x_to_page(float(block.right), task.crop.box, width)
            for box in task.measures:
                x0 = page_x_to_crop(box.x0, task.crop.box, width)
                x1 = page_x_to_crop(box.x1, task.crop.box, width)
                if x0 <= center < x1:
                    per_measure_blocks[box.index].append(
                        (block_index, block, page_x, page_left, page_right))
                    break

        for measure_index, items in per_measure_blocks.items():
            read = reads_by_index.get(measure_index)
            if reads is not None and (read is None or read.unreadable or not read.beats):
                continue
            block_dicts = [{"string": int(block.string), "tied": bool(block.tied)}
                           for _index, block, _x, _left, _right in items]
            blocks_by_measure[measure_index] = [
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
            glyphs_by_measure[measure_index] = [
                [normalize(mask) for mask in masks_by_block.get(index, [])]
                for index, _block, _x, _left, _right in items
            ]
            if read is None:
                continue
            notes = [note for beat in read.beats for note in beat.notes]
            # 种子：模型 digit 与块字形数一致时，逐字形打弱标签（数字或 X）。
            for block_pos, note_pos in pair_blocks_to_notes(notes, block_dicts):
                block_index, block, _page_x, _page_left, _page_right = items[block_pos]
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

    # 机器读只用仓库里审计过的模板，不做 medoid 清理（清理会把 3 个先验变体删到 <3，
    # 让整类 abstain）；清理只用于模型弱种子参与的旧对账模式。
    removed = library.clean() if reads is not None else 0
    tag_indices: dict[str, list[int]] = defaultdict(list)
    for index, (_mask, _label, origin) in enumerate(library.samples):
        tag_indices[origin].append(index)

    labels_by_measure: dict[int, list[BlockValue | None]] = {}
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
                continue
            labels.append(library.classify_block(masks, exclude=exclude or None))
        labels_by_measure[measure_index] = labels

    machine_labels: dict[int, list[BlockValue | None]]
    if reads is None:
        machine_labels = labels_by_measure
    else:
        machine_library = GlyphLibrary()
        machine_library.add_priors()
        machine_labels = {}
        for measure_index, block_dicts in blocks_by_measure.items():
            machine_labels[measure_index] = [
                machine_library.classify_block(glyphs_by_measure[measure_index][block_pos])
                if glyphs_by_measure[measure_index][block_pos]
                and len(glyphs_by_measure[measure_index][block_pos]) == block_dict["glyphs"]
                else None
                for block_pos, block_dict in enumerate(block_dicts)
            ]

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


def apply_machine_values(
    reads: list[MeasureRead],
    tab: TabFacts,
    tuning: list[int] | None = None,
) -> list[MeasureRead]:
    """装配前：用机器读的 TAB 值覆盖模型 fret/digit/pitch。

    规则（TAB 侧）：
    - 数字块 → 品数/弦号/音高以机器值为准，模型 digit 只留在 A8 证据里；
    - 闷音 `X` → `dead_note`：只有品数占位（0）、没有音高（pitch=None）；
    - 块数比音数少时，连音后半（`tieFromPrevious`）继承前一个音，不硬配；
    - 机器 abstain 或与音数对不上时保留模型值，不猜。
    """
    from ...measure.read import pair_blocks_to_notes

    out: list[MeasureRead] = []
    for read in reads:
        if read.unreadable or not read.beats:
            out.append(read)
            continue
        blocks = tab.blocks_by_measure.get(read.index) or []
        labels = tab.machine_labels_by_measure.get(read.index) or []
        notes = [note for beat in read.beats for note in beat.notes]
        if not blocks or not labels or not notes:
            out.append(read)
            continue
        block_dicts = [{"string": int(block["string"]), "tied": bool(block["tied"])} for block in blocks]
        # note_index -> (block_index, value, dead)
        matches: dict[int, tuple[int, int | None, bool]] = {}
        simple = (
            len(blocks) == len(notes)
            and not any(block["tied"] for block in blocks)
            and not any(note.tieFromPrevious for note in notes)
        )
        if simple:
            for index, label in enumerate(labels[: len(notes)]):
                if label is None:
                    continue
                if label.mute:
                    matches[index] = (index, None, True)
                elif label.value is not None:
                    matches[index] = (index, int(label.value), False)
        else:
            for block_pos, note_pos in pair_blocks_to_notes(notes, block_dicts):
                label = labels[block_pos] if block_pos < len(labels) else None
                if label is None:
                    continue
                if label.mute:
                    matches[note_pos] = (block_pos, None, True)
                elif label.value is not None:
                    matches[note_pos] = (block_pos, int(label.value), False)
        if not matches:
            out.append(read)
            continue
        cursor = 0
        previous = None
        beats = []
        for beat in read.beats:
            new_notes = []
            for note in beat.notes:
                match = matches.get(cursor)
                cursor += 1
                if match is None:
                    if note.tieFromPrevious and previous is not None:
                        # 连音后半没有新数字块：继承前一个音。
                        new_note = note.model_copy(update={
                            "string": previous.string,
                            "fret": previous.fret,
                            "pitch": previous.pitch,
                            "digit": None,
                            "tieFromPrevious": True,
                        })
                    else:
                        new_note = note
                else:
                    block_pos, value, dead = match
                    glyphs = int(blocks[block_pos]["glyphs"])
                    if dead:
                        # 闷音只有品数占位，没有音高；techniques 用 spec §3.4 的 dead_note。
                        techniques = list(dict.fromkeys([*note.techniques, "dead_note"]))
                        new_note = note.model_copy(update={
                            "fret": 0,
                            "pitch": None,
                            "pitchClaim": None,
                            "digit": Digit(value=MUTE_LABEL, glyphs=glyphs, bound=True),
                            "techniques": techniques,
                        })
                    else:
                        pitch = note.pitch
                        if tuning and 1 <= note.string <= len(tuning):
                            pitch = tuning[note.string - 1] + int(value)
                        new_note = note.model_copy(update={
                            "fret": int(value),
                            "pitch": pitch,
                            "digit": Digit(value=str(value), glyphs=glyphs, bound=True),
                        })
                # 连音必须接同音高的前一个音；机器改值后可能变得不同高，这时断开 tie。
                if new_note.tieFromPrevious and (
                    previous is None
                    or (previous.string, previous.fret) != (new_note.string, new_note.fret)
                ):
                    new_note = new_note.model_copy(update={"tieFromPrevious": False})
                new_notes.append(new_note)
                previous = new_note
            beats.append(beat.model_copy(update={"notes": new_notes}))
        out.append(read.model_copy(update={"beats": beats}))
    return out
