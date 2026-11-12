"""TAB 字形事实与滑弦结果的落盘序列化（缓存文件由 `cli/geometry_cache.py` 负责读/写）。

`TabFacts.samples` 是含 numpy mask 的内存对象，落盘一律丢弃；其余字段都是小 dataclass，
逐字段转成 JSON 结构。字形链/滑弦检测的行为一变就要 bump `TAB_CACHE_VERSION`。
"""

from __future__ import annotations

from ..locate.tab.glyphs import BlockValue
from ..verify.digit_check import DigitCountFact, GlyphFact
from .read import TabFacts

#: 缓存结构版本：字形链或滑弦检测口径变化时 +1（旧缓存自动作废）。
TAB_CACHE_VERSION = 1


def _check_version(data: dict) -> None:
    """版本不符直接报错：调用方按"没缓存"处理，不猜旧格式。"""
    version = data.get("version")
    if version != TAB_CACHE_VERSION:
        raise ValueError(f"TAB 缓存版本不符：{version!r} != {TAB_CACHE_VERSION}")


def _pack_block_value(value: BlockValue | None) -> dict | None:
    if value is None:
        return None
    return {
        "labels": list(value.labels),
        "value": value.value,
        "mute": bool(value.mute),
        "score": float(value.score),
        "margin": float(value.margin),
    }


def _unpack_block_value(data: dict | None) -> BlockValue | None:
    if data is None:
        return None
    return BlockValue(
        labels=tuple(str(label) for label in data["labels"]),
        value=None if data["value"] is None else int(data["value"]),
        mute=bool(data["mute"]),
        score=float(data["score"]),
        margin=float(data["margin"]),
    )


def _pack_label_map(labels: dict[int, list[BlockValue | None]]) -> dict[str, list]:
    return {
        str(index): [_pack_block_value(value) for value in values]
        for index, values in labels.items()
    }


def _unpack_label_map(data: dict[str, list]) -> dict[int, list[BlockValue | None]]:
    return {
        int(index): [_unpack_block_value(value) for value in values]
        for index, values in data.items()
    }


def pack_tab_facts(tab: TabFacts) -> dict:
    """`TabFacts` → JSON 结构；`samples` 不落盘（numpy mask 无法 JSON 化）。"""
    return {
        "version": TAB_CACHE_VERSION,
        "blocksByMeasure": {
            str(index): [dict(block) for block in blocks]
            for index, blocks in tab.blocks_by_measure.items()
        },
        "labelsByMeasure": _pack_label_map(tab.labels_by_measure),
        "machineLabelsByMeasure": _pack_label_map(tab.machine_labels_by_measure),
        "facts": [
            {"measure": int(fact.measure), "noteIndex": int(fact.note_index),
             "modelDigit": fact.model_digit, "geomLabel": fact.geom_label,
             "score": float(fact.score), "margin": float(fact.margin),
             "blockGlyphs": int(fact.block_glyphs)}
            for fact in tab.facts
        ],
        "counts": [
            {"measure": int(count.measure), "notes": int(count.notes),
             "blocks": int(count.blocks), "paired": int(count.paired),
             "unpairedBlocks": int(count.unpaired_blocks),
             "untiedUnpairedNotes": int(count.untied_unpaired_notes)}
            for count in tab.counts
        ],
        "classes": {str(label): int(count) for label, count in tab.classes.items()},
        "removed": int(tab.removed),
        "abstainedBlocks": int(tab.abstained_blocks),
        "suspects": [dict(suspect) for suspect in tab.suspects],
    }


def unpack_tab_facts(data: dict) -> TabFacts:
    """JSON 结构 → `TabFacts`；版本不符抛 `ValueError`。"""
    _check_version(data)
    return TabFacts(
        blocks_by_measure={
            int(index): [dict(block) for block in blocks]
            for index, blocks in data["blocksByMeasure"].items()
        },
        labels_by_measure=_unpack_label_map(data["labelsByMeasure"]),
        facts=[GlyphFact(**{
            "measure": int(fact["measure"]), "note_index": int(fact["noteIndex"]),
            "model_digit": fact["modelDigit"], "geom_label": fact["geomLabel"],
            "score": float(fact["score"]), "margin": float(fact["margin"]),
            "block_glyphs": int(fact["blockGlyphs"]),
        }) for fact in data["facts"]],
        counts=[DigitCountFact(**{
            "measure": int(count["measure"]), "notes": int(count["notes"]),
            "blocks": int(count["blocks"]), "paired": int(count["paired"]),
            "unpaired_blocks": int(count["unpairedBlocks"]),
            "untied_unpaired_notes": int(count["untiedUnpairedNotes"]),
        }) for count in data["counts"]],
        samples=[],
        classes={str(label): int(count) for label, count in data["classes"].items()},
        removed=int(data["removed"]),
        abstained_blocks=int(data["abstainedBlocks"]),
        machine_labels_by_measure=_unpack_label_map(data["machineLabelsByMeasure"]),
        suspects=[dict(suspect) for suspect in data["suspects"]],
    )


def pack_slides(slides: dict[int, list[tuple[int, float, str, str]]]) -> dict:
    """`{小节: [(弦号, 页面 x, side, direction)]}` → JSON。"""
    return {
        "version": TAB_CACHE_VERSION,
        "slides": {
            str(index): [[int(string), float(x), str(side), str(direction)]
                         for string, x, side, direction in items]
            for index, items in slides.items()
        },
    }


def unpack_slides(data: dict) -> dict[int, list[tuple[int, float, str, str]]]:
    """JSON → `{小节: [(弦号, 页面 x, side, direction)]}`；版本不符抛 `ValueError`。"""
    _check_version(data)
    return {
        int(index): [(int(string), float(x), str(side), str(direction))
                     for string, x, side, direction in items]
        for index, items in data["slides"].items()
    }


def pack_evidence(tab1: TabFacts, tab2: TabFacts, slides: dict) -> dict:
    """一次 read 的全部 TAB 证据：两遍字形事实 + 滑弦结果。"""
    return {
        "version": TAB_CACHE_VERSION,
        "tab1": pack_tab_facts(tab1),
        "tab2": pack_tab_facts(tab2),
        "slides": pack_slides(slides),
    }


def unpack_evidence(data: dict) -> tuple[TabFacts, TabFacts, dict]:
    """缓存 JSON → `(pass1, pass2, slides)`；版本不符抛 `ValueError`。"""
    _check_version(data)
    return (
        unpack_tab_facts(data["tab1"]),
        unpack_tab_facts(data["tab2"]),
        unpack_slides(data["slides"]),
    )
