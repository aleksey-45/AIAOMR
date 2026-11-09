"""印刷小节号链（M1）：五道闸把"谱线上方的小数字"变成可信号链。

印刷号是**局部**证据（不读全局总数），用于定位结构对账、多小节休止反推与装配编号；
版面上还有速度/TAB 品数/休止计数/连音/页码等干扰数字，判据逐闸收紧，拿不准只记原因。
五道闸（位置带、小节线锚定、字号/字形、链校验、结构对账）的现行值与来源见
`docs/detectors.md` 的"印刷小节号链"表；class-5 视频尺度参数见 `_NUMBER_VIDEO_*`。
"""

from __future__ import annotations

from dataclasses import dataclass, replace
from typing import Any, Sequence

import cv2
import numpy as np

from ....kernel.contracts import PageSet
from ..skeleton import TEXT_DIGITS, page_region, score as template_score

# ---- 判据常量（docs/detectors.md 登记；改动先改判据表） ----------------------
#: 位置带：计划给 0.5–3.0 格，但 GP 导出实测号底边离谱线 0.45–0.51 格（四曲 + 花火），
#: 0.5 会卡边界；下界取 0.35 留扫描/抗锯齿余量，上界仍 3.0（再高是排练号/页眉区）。
_NUMBER_BAND_MIN_GAP_DEG = 0.35
_NUMBER_BAND_MAX_GAP_DEG = 3.00
_NUMBER_SEARCH_MIN_GAP_DEG = 0.20
_NUMBER_SEARCH_MAX_GAP_DEG = 3.60
_NUMBER_FIRST_WINDOW_DEG = 4.00
_NUMBER_ANCHOR_TOL_DEG = 0.50
_NUMBER_GLYPH_MIN_H_DEG = 0.60
_NUMBER_GLYPH_MAX_H_DEG = 1.00
_NUMBER_GLYPH_SEARCH_MIN_H_DEG = 0.35
_NUMBER_GLYPH_SEARCH_MAX_H_DEG = 2.60
_NUMBER_GLYPH_MIN_ASPECT = 0.12
_NUMBER_GLYPH_MAX_ASPECT = 0.90
_NUMBER_GLYPH_MIN_AREA_DEG2 = 0.008
_NUMBER_MERGE_DY_DEG = 0.15
_NUMBER_MERGE_DH_RATIO = 0.10
_NUMBER_MERGE_GAP_DEG = 0.60
_NUMBER_MAX_DIGITS = 4
_NUMBER_DIGIT_ACCEPT = 0.75
_LINE_ROW_PAD_PX = 1
#: 视频尺度（class 5）：播放器截图 deg≈17，印刷号数字高 1.12–1.24 格（clean 导出 ≈0.93），
#: 仅由 `read_printed_chain(video_scale=True)` 启用；位置带放宽到 0.30，避免 0.35 的边界。
_NUMBER_VIDEO_GLYPH_MIN_H_DEG = 0.95
_NUMBER_VIDEO_GLYPH_MAX_H_DEG = 1.45
_NUMBER_VIDEO_BAND_MIN_GAP_DEG = 0.30
#: 视频尺度的多位数字/锚点容差：17 px/格时同号两字高度可差 3 px、中心离小节线可到 9 px，
#: 用 clean 的 10%/0.15 格/0.5 格会整号丢掉（打上花火页 1 的 22/50 实测）。
_NUMBER_VIDEO_DIGIT_ACCEPT = 0.62
_NUMBER_VIDEO_MERGE_GAP_DEG = 0.80
_NUMBER_VIDEO_MERGE_DY_DEG = 0.25
_NUMBER_VIDEO_MERGE_DH_RATIO = 0.25
_NUMBER_VIDEO_ANCHOR_TOL_DEG = 0.65

REASON_OFF_STAFF = "number_off_staff"
REASON_NO_BARLINE = "number_no_barline"
REASON_SIZE_OUT_OF_BAND = "number_size_out_of_band"
REASON_CHAIN_BROKEN = "number_chain_broken"
REASON_VS_COUNT_MISMATCH = "number_vs_count_mismatch"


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


def _glyphs(arr: np.ndarray, system: Any, deg: float, cut: float) -> list[dict]:
    """上沿带里的候选字形（宽搜带；位置带闸在后面判，便于记录 off_staff）。"""
    staff_top = min(system.staffLines) if system.staffLines else float(system.y0)
    left = max(0.0, float(system.headerX0) - 1.0 * deg)
    right = min(float(arr.shape[1]), float(system.measures[-1].x1) + 1.0)
    top = staff_top - _NUMBER_SEARCH_MAX_GAP_DEG * deg
    bottom = staff_top - _NUMBER_SEARCH_MIN_GAP_DEG * deg
    y0 = max(0, int(top))
    y1 = min(arr.shape[0], int(bottom))
    x0 = max(0, int(left))
    x1 = min(arr.shape[1], int(right))
    mask = (arr[y0:y1, x0:x1] < cut).astype(np.uint8)
    for line in system.staffLines or ():
        row = int(round(float(line))) - y0
        for delta in range(-_LINE_ROW_PAD_PX, _LINE_ROW_PAD_PX + 1):
            if 0 <= row + delta < mask.shape[0]:
                mask[row + delta, :] = 0
    count, labels, stats, _centroids = cv2.connectedComponentsWithStats(mask, connectivity=8)
    out: list[dict] = []
    for index in range(1, count):
        x, y, w, h, area = stats[index]
        if not (_NUMBER_GLYPH_SEARCH_MIN_H_DEG * deg <= h <= _NUMBER_GLYPH_SEARCH_MAX_H_DEG * deg):
            continue
        if not (_NUMBER_GLYPH_MIN_ASPECT * h <= w <= _NUMBER_GLYPH_MAX_ASPECT * h):
            continue
        if area < _NUMBER_GLYPH_MIN_AREA_DEG2 * deg * deg:
            continue
        out.append({"x": int(x) + x0, "y": int(y) + y0, "w": int(w), "h": int(h),
                    "mask": (labels[y: y + h, x: x + w] == index).astype(np.uint8)})
    out.sort(key=lambda glyph: glyph["x"])
    return out


def _digit(glyph: dict, accept: float = _NUMBER_DIGIT_ACCEPT) -> tuple[str | None, float]:
    scores = template_score(glyph["mask"], TEXT_DIGITS)
    if not scores:
        return None, 0.0
    best_score, label = scores[0]
    return (label if best_score >= accept else None), float(best_score)


def _tokens(glyphs: list[dict], deg: float,
            merge_gap_deg: float = _NUMBER_MERGE_GAP_DEG) -> list[list[dict]]:
    """按 x 间距做多位数分组；分组后仍要求同 y/同高（不合格的组整组不算）。"""
    groups: list[list[dict]] = []
    for glyph in glyphs:
        if groups and glyph["x"] - (groups[-1][-1]["x"] + groups[-1][-1]["w"]) <= merge_gap_deg * deg:
            groups[-1].append(glyph)
        else:
            groups.append([glyph])
    return groups


def _token_ok(token: list[dict], deg: float,
              dh_ratio: float = _NUMBER_MERGE_DH_RATIO,
              dy_deg: float = _NUMBER_MERGE_DY_DEG) -> bool:
    if not 1 <= len(token) <= _NUMBER_MAX_DIGITS:
        return False
    top = int(token[0]["y"]) + int(token[0]["h"])
    for glyph in token[1:]:
        bottom = int(glyph["y"]) + int(glyph["h"])
        if abs(bottom - top) > dy_deg * deg:
            return False
        if abs(int(glyph["h"]) - int(token[0]["h"])) > dh_ratio * int(token[0]["h"]):
            return False
    return True


def _center(token: list[dict]) -> float:
    left = int(token[0]["x"])
    right = int(token[-1]["x"]) + int(token[-1]["w"])
    return (left + right) / 2.0


def _anchor_of(center: float, system: Any, deg: float,
               anchor_tol_deg: float = _NUMBER_ANCHOR_TOL_DEG) -> int | None:
    """号中心配到哪个小节：返回小节框下标；第一小节给谱号区右侧的宽窗。"""
    if not system.measures:
        return None
    first = system.measures[0]
    if (float(system.headerX1) - 0.5 * deg <= center
            <= float(system.headerX1) + _NUMBER_FIRST_WINDOW_DEG * deg):
        return 0
    best_index, best_distance = None, None
    for position, box in enumerate(system.measures):
        distance = abs(center - float(box.x0))
        if best_distance is None or distance < best_distance:
            best_index, best_distance = position, distance
    if best_distance is not None and best_distance <= anchor_tol_deg * deg:
        return best_index
    return None


def _reject(page: int, system_id: int, x: float, reason: str) -> PrintedNumber:
    return PrintedNumber(page=page, system=system_id, value=None, x=round(float(x), 2),
                         anchor_bar=None, confidence=0.0, reasons=(reason,))


def _system_candidates(page: int, system: Any, arr: np.ndarray, cut: float,
                       deg: float, video_scale: bool = False) -> list[PrintedNumber]:
    """单个系统的候选号（已过闸①②③），未做链/结构校验。"""
    staff_top = min(system.staffLines) if system.staffLines else float(system.y0)
    band_min = _NUMBER_VIDEO_BAND_MIN_GAP_DEG if video_scale else _NUMBER_BAND_MIN_GAP_DEG
    band_hi = (_NUMBER_VIDEO_GLYPH_MAX_H_DEG if video_scale
               else _NUMBER_GLYPH_MAX_H_DEG)
    band_lo = (_NUMBER_VIDEO_GLYPH_MIN_H_DEG if video_scale
               else _NUMBER_GLYPH_MIN_H_DEG)
    digit_accept = _NUMBER_VIDEO_DIGIT_ACCEPT if video_scale else _NUMBER_DIGIT_ACCEPT
    merge_gap = (_NUMBER_VIDEO_MERGE_GAP_DEG if video_scale
                 else _NUMBER_MERGE_GAP_DEG)
    dh_ratio = (_NUMBER_VIDEO_MERGE_DH_RATIO if video_scale
                else _NUMBER_MERGE_DH_RATIO)
    dy_deg = _NUMBER_VIDEO_MERGE_DY_DEG if video_scale else _NUMBER_MERGE_DY_DEG
    anchor_tol = (_NUMBER_VIDEO_ANCHOR_TOL_DEG if video_scale
                  else _NUMBER_ANCHOR_TOL_DEG)
    out: list[PrintedNumber] = []
    for token in _tokens(_glyphs(arr, system, deg, cut), deg, merge_gap):
        center = _center(token)
        bottom = max(int(glyph["y"]) + int(glyph["h"]) for glyph in token)
        gap = (staff_top - bottom) / deg
        if not (band_min <= gap <= _NUMBER_BAND_MAX_GAP_DEG):
            out.append(_reject(page, system.id, center, REASON_OFF_STAFF))
            continue
        if any(not (band_lo <= glyph["h"] / deg <= band_hi)
               for glyph in token) or not _token_ok(token, deg, dh_ratio, dy_deg):
            out.append(_reject(page, system.id, center, REASON_SIZE_OUT_OF_BAND))
            continue
        labels = [_digit(glyph, digit_accept)[0] for glyph in token]
        if any(label is None for label in labels):
            continue
        value = int("".join(label for label in labels if label is not None))
        if str(value) != "".join(label for label in labels if label is not None):
            out.append(_reject(page, system.id, center, REASON_CHAIN_BROKEN))
            continue
        anchor = _anchor_of(center, system, deg, anchor_tol)
        if anchor is None:
            out.append(_reject(page, system.id, center, REASON_NO_BARLINE))
            continue
        confidence = min(_digit(glyph, digit_accept)[1] for glyph in token)
        out.append(PrintedNumber(page=page, system=system.id, value=value, x=round(center, 2),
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
            out.append(replace(current, value=None, reasons=(REASON_NO_BARLINE,)))
        else:
            out.append(replace(entry, value=None, reasons=(REASON_NO_BARLINE,)))
    return out


def _chain_checked(entries: list[PrintedNumber]) -> list[PrintedNumber]:
    """同系统/跨系统都要求严格递增；相邻差 >1 只记为"待解释跳变"（M2 用休止证据确认）。

    Lead 风险 #3：一个误收的大号数字不能毁掉整段链（如 `96` 插在 `1,17,18` 中间）：
    遇到回退时优先把"上一个异常跳变"当离群点丢掉，保留前缀与后续正常号。重复/倒序
    本身是硬错误，直接拒绝。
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
                                        reasons=(REASON_CHAIN_BROKEN,)))
            else:
                rejected.append(replace(entry, value=None, reasons=(REASON_CHAIN_BROKEN,)))
                continue
        accepted.append(entry)
    return accepted + rejected


def _structure_checked(entries: list[PrintedNumber], systems: Sequence[Any]) -> list[PrintedNumber]:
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
        if expected is not None and entry is first_by_system.get(entry.system) and entry.value is not None:
            if entry.value != expected:
                entry = replace(entry, reasons=entry.reasons + (REASON_VS_COUNT_MISMATCH,))
        result.append(entry)
    return result


def read_printed_chain(pageset: PageSet, images: Sequence[Any], video_scale: bool = False,
                       facts: dict[int, tuple[np.ndarray, float]] | None = None) -> PrintedChain:
    """读整页/整叠的印刷号链（确定性纯几何；读不出的只记原因）。

    `video_scale=True` 只给 class-5 播放器截图用：字号带放宽到 0.95–1.45 格（视频实测
    1.12–1.24），位置带下界 0.30；TAB 品数/速度数字仍由"五线谱上方"位置带排除。
    `facts` 是 `{页序号(1 基): (灰度, cut)}` 每页缓存；缺省时按旧路每页现算。
    **口径**：这里的灰度必须是 `page_region()` 的 plain-L（+`page_cut`），不是 `detection_gray()`
    的去彩灰度——两者在彩边像素上可差上万像素、会改链条目（T16 实测）。
    """
    entries: list[PrintedNumber] = []
    for page_index, (page, image) in enumerate(zip(pageset.pages, images)):
        region = facts.get(page_index + 1) if facts else None
        arr, cut = region if region is not None else page_region(image)
        page_entries: list[PrintedNumber] = []
        for system in page.systems:
            deg = (system.y1 - system.y0) / 4.0
            if deg <= 0:
                continue
            page_entries.extend(_system_candidates(
                page_index, system, arr, cut, deg, video_scale=video_scale))
        page_entries = _chain_checked(page_entries)
        page_entries = _structure_checked(page_entries, page.systems)
        entries.extend(page_entries)
    return PrintedChain(entries=tuple(entries))


def multirest_from_chain(chain: PrintedChain, has_count_glyph) -> tuple[tuple[int, int], ...]:
    """多小节休止反推（M2）：相邻两个可信号 + 前者小节上方有休止计数 → `(段首显示小节, 条数)`。

    条数 = 号差（计划口径）；只有"前有号、后有号"的成对证据才反推，页首/页末单边号不猜。
    `has_count_glyph(display_measure_index) -> bool` 由调用方提供（休止条上方大号字形存在）。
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

    规则（M2）：只补既有页上缺的段；同一段条数与既有冲突时**保留旧值**并报冲突；
    既有为空时不在本版从零建立多小节休止（那属于新的识别能力，会改四曲行为）。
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
