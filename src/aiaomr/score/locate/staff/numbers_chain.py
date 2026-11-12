"""印刷小节号链的候选提取、链校验与多小节休止反推（M1/M2，`numbers.py` 的实现模块）。

按硬约束「`_UPPER` 常量字面量留在 `numbers.py`、新模块不 import 私有名/不循环 import」，
调参值由 `numbers.py` 以公共别名暴露，入口把 `numbers.py` 模块对象作为最后一个参数
`const` 传入；本模块只读它的公开属性。
"""

from __future__ import annotations

from collections.abc import Sequence
from dataclasses import dataclass, replace
from typing import Any

import cv2
import numpy as np

from ....kernel.contracts import PageSet
from ..class5 import text_ui_mask
from ..skeleton import TEXT_DIGITS, page_region
from ..skeleton import score as template_score


@dataclass(frozen=True)
class PrintedNumber:
    """一个候选号：`value=None` 表示候选存在但不可信（原因见 `reasons`）。"""

    page: int
    system: int
    value: int | None
    x: float
    anchor_bar: int | None
    confidence: float
    reasons: tuple[str, ...] = ()


@dataclass(frozen=True)
class PrintedChain:
    """一页/一曲的号链；消费方只看 `value is not None` 的条目。"""

    entries: tuple[PrintedNumber, ...]

    def _trusted(self) -> list[PrintedNumber]:
        return [entry for entry in self.entries if entry.value is not None]

    def system_start(self, system: int) -> PrintedNumber | None:
        """该系统第一个可信号（按 page/system 顺序）。"""
        for entry in self._trusted():
            if entry.system == system:
                return entry
        return None

    def deltas(self) -> tuple[tuple[int, int, int], ...]:
        """相邻可信号的 `(system, from, to)`；跨页也算一对（system 取后者）。"""
        trusted = self._trusted()
        return tuple(
            (right.system, int(left.value), int(right.value))
            for left, right in zip(trusted, trusted[1:])
        )

    def report(self) -> dict[str, Any]:
        """给事件/报告用的扁平摘要（含缺号与原因分布）。"""
        trusted = self._trusted()
        reasons: dict[str, int] = {}
        for entry in self.entries:
            for reason in entry.reasons:
                reasons[reason] = reasons.get(reason, 0) + 1
        gaps = [(left, right) for left, right in zip(trusted, trusted[1:])
                if right.system != left.system or right.value - left.value != 1]
        return {
            "entries": len(self.entries),
            "trusted": len(trusted),
            "values": [int(entry.value) for entry in trusted],
            "bySystem": {
                str(system): [int(entry.value) for entry in trusted
                              if entry.system == system]
                for system in sorted({entry.system for entry in trusted})
            },
            "reasons": reasons,
            "crossSystemGaps": [
                [left.system, right.system, int(left.value), int(right.value)]
                for left, right in gaps if right.system != left.system
            ],
        }


def glyphs(arr: np.ndarray, system: Any, deg: float, cut: float,
           ui_mask: np.ndarray | None, const) -> list[dict]:
    """上沿带里的候选字形（宽搜带；位置带闸在后面判，便于记录 off_staff）。"""
    staff_top = min(system.staffLines) if system.staffLines else float(system.y0)
    left = max(0.0, float(system.headerX0) - 1.0 * deg)
    right = min(float(arr.shape[1]), float(system.measures[-1].x1) + 1.0)
    top = staff_top - const.NUMBER_SEARCH_MAX_GAP_DEG * deg
    bottom = staff_top - const.NUMBER_SEARCH_MIN_GAP_DEG * deg
    y0 = max(0, int(top))
    y1 = min(arr.shape[0], int(bottom))
    x0 = max(0, int(left))
    x1 = min(arr.shape[1], int(right))
    mask = arr[y0:y1, x0:x1] < cut
    if ui_mask is not None:  # 视频 UI（播放头等冷色覆盖）只当"无证据"，剔掉再连通
        mask = mask & ~ui_mask[y0:y1, x0:x1]
    mask = mask.astype(np.uint8)
    for line in system.staffLines or ():
        row = int(round(float(line))) - y0
        for delta in range(-const.LINE_ROW_PAD_PX, const.LINE_ROW_PAD_PX + 1):
            if 0 <= row + delta < mask.shape[0]:
                mask[row + delta, :] = 0
    count, labels, stats, _centroids = cv2.connectedComponentsWithStats(mask, connectivity=8)
    out: list[dict] = []
    for index in range(1, count):
        x, y, w, h, area = stats[index]
        if not (const.NUMBER_GLYPH_SEARCH_MIN_H_DEG * deg <= h <= const.NUMBER_GLYPH_SEARCH_MAX_H_DEG * deg):
            continue
        if not (const.NUMBER_GLYPH_MIN_ASPECT * h <= w <= const.NUMBER_GLYPH_MAX_ASPECT * h):
            continue
        if area < const.NUMBER_GLYPH_MIN_AREA_DEG2 * deg * deg:
            continue
        out.append({"x": int(x) + x0, "y": int(y) + y0, "w": int(w), "h": int(h),
                    "mask": (labels[y: y + h, x: x + w] == index).astype(np.uint8)})
    out.sort(key=lambda glyph: glyph["x"])
    return out


def digit(glyph: dict, accept: float) -> tuple[str | None, float]:
    scores = template_score(glyph["mask"], TEXT_DIGITS)
    if not scores:
        return None, 0.0
    best_score, label = scores[0]
    return (label if best_score >= accept else None), float(best_score)


def tokens(glyphs: list[dict], deg: float, merge_gap_deg: float) -> list[list[dict]]:
    groups: list[list[dict]] = []
    for glyph in glyphs:
        if groups and glyph["x"] - (groups[-1][-1]["x"] + groups[-1][-1]["w"]) <= merge_gap_deg * deg:
            groups[-1].append(glyph)
        else:
            groups.append([glyph])
    return groups


def token_ok(token: list[dict], deg: float, dh_ratio: float, dy_deg: float,
             max_digits: int) -> bool:
    if not 1 <= len(token) <= max_digits:
        return False
    top = int(token[0]["y"]) + int(token[0]["h"])
    for glyph in token[1:]:
        bottom = int(glyph["y"]) + int(glyph["h"])
        if abs(bottom - top) > dy_deg * deg:
            return False
        if abs(int(glyph["h"]) - int(token[0]["h"])) > dh_ratio * int(token[0]["h"]):
            return False
    return True


def center(token: list[dict]) -> float:
    left = int(token[0]["x"])
    right = int(token[-1]["x"]) + int(token[-1]["w"])
    return (left + right) / 2.0


def anchor_of(center: float, system: Any, deg: float, anchor_tol_deg: float,
              first_window_deg: float) -> int | None:
    """号中心配到哪个小节：返回小节框下标；第一小节给谱号区右侧的宽窗。"""
    if not system.measures:
        return None
    if (float(system.headerX1) - 0.5 * deg <= center
            <= float(system.headerX1) + first_window_deg * deg):
        return 0
    best_index, best_distance = None, None
    for position, box in enumerate(system.measures):
        distance = abs(center - float(box.x0))
        if best_distance is None or distance < best_distance:
            best_index, best_distance = position, distance
    if best_distance is not None and best_distance <= anchor_tol_deg * deg:
        return best_index
    return None


def reject(page: int, system_id: int, x: float, reason: str) -> PrintedNumber:
    return PrintedNumber(page=page, system=system_id, value=None, x=round(float(x), 2),
                         anchor_bar=None, confidence=0.0, reasons=(reason,))


def system_candidates(page: int, system: Any, arr: np.ndarray, cut: float,
                      deg: float, video_scale: bool, ui_mask: np.ndarray | None,
                      const) -> list[PrintedNumber]:
    """单个系统的候选号（已过闸①②③），未做链/结构校验。"""
    staff_top = min(system.staffLines) if system.staffLines else float(system.y0)
    band_min = const.NUMBER_VIDEO_BAND_MIN_GAP_DEG if video_scale else const.NUMBER_BAND_MIN_GAP_DEG
    band_hi = (const.NUMBER_VIDEO_GLYPH_MAX_H_DEG if video_scale
               else const.NUMBER_GLYPH_MAX_H_DEG)
    band_lo = (const.NUMBER_VIDEO_GLYPH_MIN_H_DEG if video_scale
               else const.NUMBER_GLYPH_MIN_H_DEG)
    digit_accept = const.NUMBER_VIDEO_DIGIT_ACCEPT if video_scale else const.NUMBER_DIGIT_ACCEPT
    merge_gap = (const.NUMBER_VIDEO_MERGE_GAP_DEG if video_scale
                 else const.NUMBER_MERGE_GAP_DEG)
    dh_ratio = (const.NUMBER_VIDEO_MERGE_DH_RATIO if video_scale
                else const.NUMBER_MERGE_DH_RATIO)
    dy_deg = const.NUMBER_VIDEO_MERGE_DY_DEG if video_scale else const.NUMBER_MERGE_DY_DEG
    anchor_tol = (const.NUMBER_VIDEO_ANCHOR_TOL_DEG if video_scale
                  else const.NUMBER_ANCHOR_TOL_DEG)
    found = glyphs(arr, system, deg, cut, ui_mask, const)
    if video_scale:  # 先按字号带预滤（1×6 px 斑点并进 token 会毁掉整号：sys9 的 72）
        found = [glyph for glyph in found if band_lo <= glyph["h"] / deg <= band_hi]
    out: list[PrintedNumber] = []
    for token in tokens(found, deg, merge_gap):
        center_x = center(token)
        bottom = max(int(glyph["y"]) + int(glyph["h"]) for glyph in token)
        gap = (staff_top - bottom) / deg
        if not (band_min <= gap <= const.NUMBER_BAND_MAX_GAP_DEG):
            out.append(reject(page, system.id, center_x, const.REASON_OFF_STAFF))
            continue
        if any(not (band_lo <= glyph["h"] / deg <= band_hi)
               for glyph in token) or not token_ok(
                   token, deg, dh_ratio, dy_deg, const.NUMBER_MAX_DIGITS):
            out.append(reject(page, system.id, center_x, const.REASON_SIZE_OUT_OF_BAND))
            continue
        labels = [digit(glyph, digit_accept)[0] for glyph in token]
        if any(label is None for label in labels):
            continue
        value = int("".join(label for label in labels if label is not None))
        if str(value) != "".join(label for label in labels if label is not None):
            out.append(reject(page, system.id, center_x, const.REASON_CHAIN_BROKEN))
            continue
        anchor = anchor_of(center_x, system, deg, anchor_tol, const.NUMBER_FIRST_WINDOW_DEG)
        if anchor is None:
            out.append(reject(page, system.id, center_x, const.REASON_NO_BARLINE))
            continue
        confidence = min(digit(glyph, digit_accept)[1] for glyph in token)
        out.append(PrintedNumber(page=page, system=system.id, value=value, x=round(center_x, 2),
                                 anchor_bar=int(system.measures[anchor].index),
                                 confidence=round(confidence, 3)))
    # 一条小节线只配一个号：同 anchor 取中心最近者，其余记 no_barline
    kept: dict[int, PrintedNumber] = {}
    for entry in out:
        if entry.value is None or entry.anchor_bar is None:
            continue
        current = kept.get(entry.anchor_bar)
        if current is None:
            kept[entry.anchor_bar] = entry
            continue
        box = next(box for box in system.measures if int(box.index) == entry.anchor_bar)
        distance = abs(entry.x - float(box.x0))
        current_distance = abs(current.x - float(box.x0))
        if distance < current_distance:
            kept[entry.anchor_bar] = entry
            out.append(replace(current, value=None, reasons=(const.REASON_NO_BARLINE,)))
        else:
            out.append(replace(entry, value=None, reasons=(const.REASON_NO_BARLINE,)))
    return out


def chain_checked(entries: list[PrintedNumber], const) -> list[PrintedNumber]:
    """同系统/跨系统都要求严格递增；相邻差 >1 只记为"待解释跳变"（M2 用休止证据确认）。

    一个误收的大号数字（如 `96` 插在 `1,17,18` 中间）不能毁掉整段链：回退时优先把"上一个
    异常跳变"当离群点丢掉；重复/倒序本身是硬错误，直接拒绝。
    """
    ordered = [entry for entry in entries if entry.value is not None]
    ordered.sort(key=lambda item: (item.page, item.system, item.anchor_bar or 0, item.x))
    accepted: list[PrintedNumber] = []
    rejected: list[PrintedNumber] = [entry for entry in entries if entry.value is None]
    for entry in ordered:
        if accepted and entry.value is not None and entry.value <= accepted[-1].value:
            # 回退：若上一个号是"孤立的大跳变"，丢它而不是丢当前号
            if (len(accepted) >= 2
                    and accepted[-1].value > accepted[-2].value + 1
                    and entry.value > accepted[-2].value):
                rejected.append(replace(accepted.pop(), value=None,
                                        reasons=(const.REASON_CHAIN_BROKEN,)))
            else:
                rejected.append(replace(entry, value=None, reasons=(const.REASON_CHAIN_BROKEN,)))
                continue
        accepted.append(entry)
    return accepted + rejected


def structure_checked(entries: list[PrintedNumber], systems: Sequence[Any],
                      const) -> list[PrintedNumber]:
    """号差 vs 小节框数：不改号，只在下一个系统首号上加 mismatch 原因。"""
    first_by_system: dict[int, PrintedNumber] = {}
    for entry in sorted(entries, key=lambda item: (item.system, item.anchor_bar or 0, item.x)):
        if entry.value is not None and entry.system not in first_by_system:
            first_by_system[entry.system] = entry
    expected_next: dict[int, int] = {}
    ids = [system.id for system in systems]
    for position, system_id in enumerate(ids[:-1]):
        entry = first_by_system.get(system_id)
        if entry is None or entry.value is None:
            continue
        expected_next[ids[position + 1]] = entry.value + len(systems[position].measures)
    result: list[PrintedNumber] = []
    for entry in entries:
        expected = expected_next.get(entry.system)
        if (expected is not None and entry is first_by_system.get(entry.system)
                and entry.value is not None and entry.value != expected):
            entry = replace(entry, reasons=entry.reasons + (const.REASON_VS_COUNT_MISMATCH,))
        result.append(entry)
    return result


def read_printed_chain(pageset: PageSet, images: Sequence[Any], video_scale: bool,
                       facts: dict[int, tuple[np.ndarray, float]] | None,
                       const) -> PrintedChain:
    """读整页/整叠的印刷号链（确定性纯几何；读不出的只记原因）。

    `video_scale=True` 只给 class-5 播放器截图用：字号带 0.95–1.45 格、位置带下界 0.30，并消费
    UI 掩码（播放头等冷色覆盖当无证据）；`facts` 是 `{页序号(1 基): (灰度, cut)}` 缓存，灰度口径是
    `page_region()` 的 plain-L，不是 `detection_gray()` 的去彩灰度。
    """
    entries: list[PrintedNumber] = []
    for page_index, (page, image) in enumerate(zip(pageset.pages, images)):
        region = facts.get(page_index + 1) if facts else None
        arr, cut = region if region is not None else page_region(image)
        ui_mask = text_ui_mask(image) if video_scale else None
        page_entries: list[PrintedNumber] = []
        for system in page.systems:
            deg = system.deg
            if deg <= 0:
                continue
            page_entries.extend(system_candidates(
                page_index, system, arr, cut, deg, video_scale, ui_mask, const))
        page_entries = chain_checked(page_entries, const)
        page_entries = structure_checked(page_entries, page.systems, const)
        entries.extend(page_entries)
    return PrintedChain(entries=tuple(entries))


def multirest_from_chain(chain: PrintedChain, has_count_glyph) -> tuple[tuple[int, int], ...]:
    """多小节休止反推（M2）：相邻两个可信号 + 前者小节上方有休止计数 → `(段首显示小节, 条数)`。

    条数 = 号差；只反推成对证据，页首/页末单边号不猜。`has_count_glyph(display) -> bool` 由
    调用方提供（休止条上方大号字形存在）。
    """
    trusted = {entry.anchor_bar: entry.value for entry in chain.entries
               if entry.value is not None and entry.anchor_bar is not None}
    measures = sorted(int(measure) for measure in trusted)
    sections: list[tuple[int, int]] = []
    for first, second in zip(measures, measures[1:]):
        delta = int(trusted[second]) - int(trusted[first])
        if delta > 1 and has_count_glyph(first):
            sections.append((int(first), int(delta)))
    return tuple(sections)


def merge_multirest(
    existing: Sequence[tuple[int, int]], proposals: Sequence[tuple[int, int]],
) -> tuple[tuple[tuple[int, int], ...], tuple[int, ...], tuple[tuple[int, int, int], ...], bool]:
    """把反推段并入既有段：返回 `(合并结果, 新增段首, 冲突(段首, 旧, 新), 是否从零建立)`。

    规则（M2）：只补既有页上缺的段；条数冲突保留旧值并报冲突；既有为空时本版不从零建段。
    """
    existing_sorted = tuple((int(measure), int(count)) for measure, count in existing)
    if not existing_sorted:
        return existing_sorted, (), (), True
    merged = dict(existing_sorted)
    added: list[int] = []
    conflicts: list[tuple[int, int, int]] = []
    for measure, count in proposals:
        current = merged.get(int(measure))
        if current is None:
            merged[int(measure)] = int(count)
            added.append(int(measure))
        elif current != int(count):
            conflicts.append((int(measure), int(current), int(count)))
    return tuple(sorted(merged.items())), tuple(sorted(added)), tuple(conflicts), False
