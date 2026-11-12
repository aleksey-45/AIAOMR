"""骨架的机器读数汇总（L3）：拍号 / 调号 / 多小节休止 / 谱号。

字形定位与模板匹配在 `score/locate/skeleton.py`；这里做条数推导与骨架级汇总。
多小节休止条数用**相邻显示小节的印刷小节号之差**推（ND：1→6=5 条、14→22=8 条…），
跳变必须由该小节上方的大号计数字形确认（普通小节上方没有大字形，防止把误读的印刷号
当成多小节休止）。末个显示小节没有下一个号，直接用计数数字的值（ND 2 / 老人与海 6）。
class-5 视频尺度页还会有**页内印刷拍号变化**（拍号印刷在小节起点），检测器在
`score/class5/time_signature.py`；存成 box 域事件表，assemble 时映射到 IR 小节号。
"""

from __future__ import annotations

import bisect
from dataclasses import dataclass, field

import numpy as np

from .class5.time_signature import detect_time_signatures
from .locate.skeleton import (
    detect_clef,
    page_region,
    read_count_glyph,
    read_key_signature,
    read_printed_measures,
    read_time_signature,
)

#: 印刷号覆盖率下限：低于此值视为"这页没有印小节号"，不推多小节休止（防止合成页误判）。
MULTIREST_MIN_COVERAGE = 0.75


@dataclass
class CvFacts:
    """骨架的机器读数；`None`/空表示机器没读出来（调用方走兜底）。"""

    timeSignature: tuple[int, int] | None = None
    keySignature: tuple[str, int] | None = None
    clef: str | None = None
    printed: dict[int, int] = field(default_factory=dict)
    multiRest: list[tuple[int, int]] = field(default_factory=list)
    #: 页内印刷拍号变化（box 域）：`(box 序号, 分子, 分母)`；初始拍号仍在 `timeSignature`。
    timeSignatures: list[tuple[int, int, int]] = field(default_factory=list)
    sources: dict[str, str] = field(default_factory=dict)
    page_regions: dict[int, tuple[np.ndarray, float]] = field(
        default_factory=dict, repr=False, compare=False)


def printed_coverage_ok(pageset, printed: dict[int, int]) -> bool:
    """印刷号覆盖率是否够推多小节休止（不足时骨架阶段回退到结构模型读）。"""
    total = sum(len(system.measures) for page in pageset.pages for system in page.systems)
    return total > 0 and len(printed) >= MULTIREST_MIN_COVERAGE * total


def chain_coverage_ok(pageset, trusted: dict[int, int]) -> bool:
    """印刷号链可信条目对显示格的覆盖率（class-5 用视频尺度号链决定要不要叫结构模型）。"""
    indexes = {box.index for page in pageset.pages for system in page.systems
               for box in system.measures}
    if not indexes:
        return False
    return len(indexes.intersection(trusted)) >= MULTIREST_MIN_COVERAGE * len(indexes)


def _count_glyph(region: tuple[np.ndarray, float], system, box) -> tuple[int | None, bool]:
    arr, cut = region
    return read_count_glyph(arr, system, system.deg, cut, box)


def count_glyph_boxes(pageset, regions: dict[int, tuple[np.ndarray, float]]
                      ) -> dict[int, int | None]:
    """休止条上方有大号计数字形的显示格：`index → 字形读到的数字`（可能 None）。

    只当"这里有休止条"的证据：多位数（16/12）的单个字形值不可靠，条数优先用印刷号差。
    """
    found: dict[int, int | None] = {}
    for page_number, page in enumerate(pageset.pages, start=1):
        region = regions.get(page_number)
        if region is None:
            continue
        for system in page.systems:
            for box in system.measures:
                value, present = _count_glyph(region, system, box)
                if present:
                    found[box.index] = value
    return found


#: 多小节休止条数上限，与 `kernel.contracts.MultiRestSection.count`（GP 规格 1–64）一致。
MAX_MULTIREST_COUNT = 64


def _count_in_gap(index: int, trusted: dict[int, int], anchors: list[int],
                  present: dict[int, int | None]) -> int | None:
    """一个休止格代表的条数：优先"自己的号 → 下一个可信号"，自己的号缺了用两侧号夹。"""
    position = bisect.bisect_left(anchors, index)
    if position < len(anchors) and anchors[position] == index:
        following = anchors[position + 1] if position + 1 < len(anchors) else None
        if following is not None and not any(index < other < following for other in present):
            delta = trusted[following] - trusted[index]
            return delta if 2 <= delta <= MAX_MULTIREST_COUNT else None
    before = anchors[position - 1] if position > 0 else None
    after = anchors[position] if position < len(anchors) else None
    if before is None or after is None:
        return None
    if sorted(other for other in present if before < other < after) != [index]:
        return None
    count = trusted[after] - trusted[before] - (after - before) + 1
    return count if 2 <= count <= MAX_MULTIREST_COUNT else None


def multirest_from_counts(present: dict[int, int | None], trusted: dict[int, int]
                          ) -> list[tuple[int, int]]:
    """计数字形存在 + 印刷号链 → `(段首显示小节, 条数)`；单边号/多段夹一起时不猜。"""
    anchors = sorted(trusted)
    sections: list[tuple[int, int]] = []
    for index in sorted(present):
        count = _count_in_gap(int(index), trusted, anchors, present)
        if count is not None:
            sections.append((int(index), int(count)))
    return sections


def detect_multirest(pageset, images, printed: dict[int, int],
                     facts=None) -> list[tuple[int, int]]:
    """多小节休止段：`(显示小节 index, 条数)`；条数来自印刷号跳变，末段用计数数字。"""
    if not printed_coverage_ok(pageset, printed):
        return []

    def region_of(page_number: int) -> tuple[np.ndarray, float]:
        cached = facts.get(page_number) if facts else None
        return cached if cached is not None else page_region(images[page_number - 1])

    order = [(page_number, system, box) for page_number, page in enumerate(pageset.pages, start=1)
             for system in page.systems for box in system.measures]
    sections: list[tuple[int, int]] = []
    for position in range(len(order) - 1):
        page_number, system, first_box = order[position]
        second_box = order[position + 1][2]
        first, second = printed.get(first_box.index), printed.get(second_box.index)
        if first is None or second is None or second - first <= 1:
            continue
        _value, present = _count_glyph(region_of(page_number), system, first_box)
        if present:
            sections.append((first_box.index, second - first))
    page_number, system, last_box = order[-1]
    value, _present = _count_glyph(region_of(page_number), system, last_box)
    if value is not None:
        sections.append((last_box.index, value))
    return sections


def _header_fields(arr, system, deg, cut, facts: CvFacts, video_scale: bool = False) -> None:
    signature = read_time_signature(arr, system, deg, cut)
    if signature is not None:
        facts.timeSignature = signature
        facts.sources["timeSignatures"] = "cv"
    key = read_key_signature(arr, system, deg, cut, video_scale=video_scale)
    if key is not None:
        facts.keySignature = key
        facts.sources["keySignatures"] = "cv"
    clef = detect_clef(arr, system, deg, cut)
    if clef is not None:
        facts.clef = clef
        facts.sources["clef"] = "cv"


def time_signature_events(facts: CvFacts) -> list[tuple[int, int, int]]:
    """骨架拍号事件表（box 域）：初始拍号（measure=1）+ 页内检测到的印刷拍号变化。"""
    events: list[tuple[int, int, int]] = []
    if facts.timeSignature is not None:
        beats, beat_type = facts.timeSignature
        events.append((1, beats, beat_type))
    events.extend(facts.timeSignatures)
    return events


def read_skeleton_cv(pageset, images) -> CvFacts:
    """骨架机器读数（调弦/速度/曲名等文本字段仍走模型那一次调用）。

    每页 `(灰度, cut)` 只算一次（键 = 页序号 1 基），页头/印刷号/休止计数共用这份缓存。"""
    facts = CvFacts()
    if pageset.pages and images:
        facts.page_regions = {index: page_region(image)
                              for index, image in enumerate(images, start=1)}
    if pageset.pages and pageset.pages[0].systems and images:
        arr, cut = facts.page_regions[1]
        system = pageset.pages[0].systems[0]
        _header_fields(arr, system, system.deg, cut, facts,
                       video_scale=int(pageset.class_) == 5)
    facts.printed = read_printed_measures(pageset, images, facts=facts.page_regions)
    if facts.printed:
        facts.sources["printed"] = "cv"
    if int(getattr(pageset, "class_", 0) or 0) == 5:
        # 初始拍号（头读失败时按读链默认 4/4 起步；只有确有变化才追加事件）。
        initial = facts.timeSignature or (4, 4)
        facts.timeSignatures = detect_time_signatures(
            pageset, facts.page_regions, initial)
        if facts.timeSignatures:
            facts.sources["timeSignatures"] = "cv"
    facts.multiRest = detect_multirest(pageset, images, facts.printed, facts=facts.page_regions)
    if facts.multiRest:
        facts.sources["multiRest"] = "cv"
    return facts
