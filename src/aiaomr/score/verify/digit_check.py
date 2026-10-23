"""A8 字形标签对账（R-14）：自举字形库的分类结果 vs 模型 `digit`。

规则（规格 §6.1 A8）：字形模板标签 == 模型 `digit`，不一致 → 报警（不阻断）。
`X`（闷音/哑音字形）和数字走同一条分类链，同样按标签相等对账；只有"标签长度对不上"
（块字形数 ≠ digit 字符数）时不比——那属于计数/结构问题，交给别的检查。

本模块是纯函数：不碰文件、不发请求。
"""

from __future__ import annotations

from dataclasses import dataclass

from ...kernel.contracts import MeasureRead
from ..locate.tab.glyphs import BlockValue
from .invariants import Alarm

# 一对"模型音 ↔ 几何字形块"的对账事实。


@dataclass(frozen=True)
class GlyphFact:
    measure: int
    note_index: int
    model_digit: str | None
    geom_label: str | None
    score: float
    margin: float
    block_glyphs: int


def build_glyph_facts(
    reads: list[MeasureRead],
    blocks_by_measure: dict[int, list[dict]],
    labels_by_measure: dict[int, list[BlockValue | None]],
) -> list[GlyphFact]:
    """把每小节"模型音"与"字形块标签"按块↔音单调对齐配成对账事实。

    `blocks_by_measure`：`{measure: [{"string", "tied"}, ...]}`（x 升序，与扫描一致）。
    `labels_by_measure`：`{measure: [BlockValue | None, ...]}`（与块一一对应；abstain 为 None）。
    """
    from ...measure.read import pair_blocks_to_notes

    facts: list[GlyphFact] = []
    for read in reads:
        if read.unreadable or not read.beats:
            continue
        notes = [note for beat in read.beats for note in beat.notes]
        if not notes:
            continue
        blocks = blocks_by_measure.get(read.index) or []
        labels = labels_by_measure.get(read.index) or []
        if not blocks:
            continue
        for block_index, note_index in pair_blocks_to_notes(notes, blocks):
            if block_index >= len(labels):
                continue
            label = labels[block_index]
            model_digit = notes[note_index].digit.value if notes[note_index].digit else None
            geom_label = "".join(label.labels) if label is not None else None
            block_glyphs = int(blocks[block_index].get("glyphs", 0) or 0)
            if model_digit and geom_label and len(model_digit) != len(geom_label):
                # 块字形数和 digit 字符数对不上：不是"标签"层面的矛盾，交给计数检查。
                geom_label = None
            facts.append(
                GlyphFact(
                    measure=read.index,
                    note_index=note_index,
                    model_digit=model_digit,
                    geom_label=geom_label,
                    score=float(label.score) if label is not None else 0.0,
                    margin=float(label.margin) if label is not None else 0.0,
                    block_glyphs=block_glyphs,
                )
            )
    return facts


def check_glyph_labels(facts: list[GlyphFact]) -> list[Alarm]:
    """A8：模型 digit 与字形库标签不一致 → 报警；任一侧缺失/abstain → 跳过（不猜）。"""
    alarms: list[Alarm] = []
    for fact in facts:
        if not fact.model_digit or not fact.geom_label:
            continue
        if fact.model_digit == fact.geom_label:
            continue
        alarms.append(
            Alarm(
                rule="A8",
                measure=fact.measure,
                claimed=fact.model_digit,
                expected=fact.geom_label,
                evidence={
                    "model_digit": fact.model_digit,
                    "geom_label": fact.geom_label,
                    "score": fact.score,
                    "margin": fact.margin,
                    "note_index": fact.note_index,
                    "block_glyphs": fact.block_glyphs,
                },
            )
        )
    return alarms
