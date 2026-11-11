"""P1b：class-5 观测模型二次读——几何读数不可信的小节用归一化灰度重读同一系统。

口径（只 class-5，class-3 字节不变）：
- 每页只 `observe()` 一次（灰度先做彩色/UI 置白：`detection_gray`），重读用 `normalized()`（旧灰度约定）与该页 `cut`；
- 只重读"几何读数不可信"小节（`status != "ok"`、`sumMatches is not True` 或有 abstain）所在系统；
- 只有重读 `status == "ok"`、`sumMatches is True`、无 abstain 才替换**目标小节**，同系统其它小节不动；
- 质量门 `bimodal is False` 的页整页跳过；失败一律保留原读，不猜时值、不补音符。
"""

from __future__ import annotations

from typing import Any

from ...kernel.contracts import Page, PageSet, System
from ...kernel.ir import TimeSignature
from ..locate.ink import observe
from ..locate.page import detection_gray
from ..staff.rhythm import read_system_rhythm
from ..staff.rhythm_types import MeasureRhythm

#: 只有 class-5 走观测模型二次读（class-3 不在本能力范围）。
_INK_READ_CLASS = 5


def _trusted(measure: MeasureRhythm) -> bool:
    """符号全判出、拍和自洽、无 abstain：与第二意见 `_clean` 同口径。"""
    return measure.status == "ok" and measure.sumMatches is True and measure.abstain is None


def _targets(rhythms: dict[int, MeasureRhythm]) -> set[int]:
    """几何读数仍不可信的小节号（只读现有字段，不新增判定）。"""
    return {int(index) for index, measure in rhythms.items() if not _trusted(measure)}


def _page_targets(page: Page, targets: set[int]) -> list[tuple[System, list[int]]]:
    """该页里含目标小节的 (系统, 目标小节号列表)；顺序与 pageset 一致。"""
    found: list[tuple[System, list[int]]] = []
    for system in page.systems:
        indices = [int(box.index) for box in system.measures if int(box.index) in targets]
        if indices:
            found.append((system, indices))
    return found


def _quality_entry(page_number: int, observation) -> dict[str, Any]:
    """写进事件的质量门摘要（纸墨可分性与墨比例），用于审计弃权原因。"""
    quality = observation.quality
    return {
        "page": page_number,
        "bimodal": bool(quality.get("bimodal")),
        "reason": quality.get("reason"),
        "inkFraction": round(float(quality.get("inkFraction", 0.0)), 4),
        "contrastP99": round(float(quality.get("contrastP99", 0.0)), 4),
    }


def _reason_of(measure: MeasureRhythm) -> str:
    """不采纳的原因字面量：优先 abstain，其次拍和原因。"""
    return measure.abstain or measure.sumReason or "unclean"


def refine_with_ink(
    pageset: PageSet,
    images: list,
    time_signatures: list[TimeSignature],
    rhythms: dict[int, MeasureRhythm],
) -> tuple[dict[int, MeasureRhythm], dict[str, Any]]:
    """class-5 二次读；返回 (新 rhythms 副本, `read.class5.ink` 事件数据)。

    非 class-5 或没有不可信小节时原样返回（第二个值是空 dict 或全零统计）。
    """
    updated = dict(rhythms)
    stats: dict[str, Any] = {
        "pages": 0, "systems": 0, "targets": 0,
        "adopted": [], "rejected": [], "skipped": [], "pageQuality": [],
    }
    if pageset is None or int(pageset.class_) != _INK_READ_CLASS:
        return updated, {}
    targets = _targets(updated)
    stats["targets"] = len(targets)
    if not targets:
        return updated, stats
    for page_number, page in enumerate(pageset.pages, start=1):
        pending = _page_targets(page, targets)
        if not pending:
            continue
        if page_number > len(images):
            for _system, indices in pending:
                stats["skipped"].extend(
                    {"measure": index, "reason": "no_page_image"} for index in indices)
            continue
        observation = observe(detection_gray(images[page_number - 1]))
        stats["pages"] += 1
        stats["pageQuality"].append(_quality_entry(page_number, observation))
        if not observation.quality.get("bimodal"):
            for _system, indices in pending:
                stats["skipped"].extend(
                    {"measure": index, "reason": "page_not_bimodal"} for index in indices)
            continue
        normalized = observation.normalized()
        for system, indices in pending:
            stats["systems"] += 1
            readings = {
                int(item.measure): item
                for item in read_system_rhythm(
                    normalized, system, time_signatures, cut=observation.cut,
                    group_beam_layers=True)
            }
            for index in indices:
                candidate = readings.get(index)
                if candidate is None:
                    stats["rejected"].append({"measure": index, "reason": "no_reading"})
                elif _trusted(candidate):
                    updated[index] = candidate
                    stats["adopted"].append(index)
                else:
                    stats["rejected"].append(
                        {"measure": index, "reason": _reason_of(candidate)})
    return updated, stats
