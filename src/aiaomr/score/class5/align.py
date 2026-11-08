"""class-5 帧对齐/去重/拼页（C2）：印刷号链 + 谱线互相关，无时间戳、无手工常量。

运行时输入只有视频帧图。两路证据：**印刷号链**（同一系统两帧同号 → 直接判重复并给帧序；
全部帧有号时按每帧最小号排序）与**谱线互相关**（`line_runs` 墨线行投影给帧间纵向位移投票；
只承认帧边界重叠：前一帧末尾 k 个系统与后一帧开头 k 个系统在一致位移下对齐，k ≥ 2）。

输出系统带 `(page, system, printed_first, source_frame)` 与去重顺序：`page` 是按内容
顺序重排后的帧页号，`source_frame` 是输入文件序号（1 基）。AI 产出的 guidance 数据只用于
验收对照，绝不作为运行时输入。
"""

from __future__ import annotations

from dataclasses import dataclass, field
from typing import Sequence

import numpy as np

from ..locate.page import locate
from ..locate.preprocess import adaptive_cut, line_runs
from ..locate.staff.numbers import read_printed_chain

#: 两个系统判"同一个"的谱线顶行/底行容差（格）。
_SYSTEM_MATCH_TOL_DEG = 0.6
#: 认一段帧边界重叠至少要几个系统对齐（防止行距巧合凑出假重叠）。
_MIN_SYSTEM_MATCHES = 2
#: 帧间滚动的纵向位移至少这么多格才当"重叠"：同版式不同页的帧位移≈0，必须排除。
_MIN_OVERLAP_SHIFT_DEG = 3.0
#: 同一系统跨帧的墨迹块 IoU 下限（版式相同但内容不同的系统 IoU 明显更低）。
_PATCH_MIN_IOU = 0.65
#: 系统带上下外拓（格）：给印刷号、多小节休止计数、加线留空间。
_BAND_MARGIN_DEG = 4.0


@dataclass(frozen=True)
class FrameSystem:
    """一帧里的一个系统带（运行时量出来的，不含任何 guidance 数据）。"""

    input_frame: int
    system: int
    local_id: str
    staff_top: float
    staff_bottom: float
    tab_bottom: float
    x0: float
    x1: float
    units: int
    tab_lines: int
    printed_first: int | None
    ink_ratio: float
    band_top: int
    band_bottom: int
    patch: np.ndarray | None = field(default=None, repr=False, compare=False)


@dataclass(frozen=True)
class FrameProfile:
    """一帧的画像：系统带 + 墨线行投影（互相关用）；印刷号从链里取。"""

    input_frame: int
    path: str
    width: int
    height: int
    deg: float
    systems: tuple[FrameSystem, ...]
    row_profile: tuple[float, ...]

    @property
    def printed_values(self) -> tuple[int, ...]:
        return tuple(system.printed_first for system in self.systems
                     if system.printed_first is not None)


@dataclass(frozen=True)
class SystemBand:
    """去重后的输出系统带：帧页号、帧内系统号、印刷首号、来源帧。"""

    page: int
    system: int
    printed_first: int | None
    source_frame: int
    local_id: str
    staff_top: float
    staff_bottom: float
    tab_bottom: float
    x0: float
    x1: float
    units: int
    tab_lines: int
    band_top: int
    band_bottom: int


@dataclass(frozen=True)
class DedupeRecord:
    """一次跨帧去重：保留哪个、丢了哪个、为什么（供报告/验收对照 guidance）。"""

    kept: str
    dropped: tuple[str, ...]
    reason: str

    def as_dict(self) -> dict:
        return {"kept": self.kept, "dropped": list(self.dropped), "reason": self.reason}


@dataclass(frozen=True)
class PageAssembly:
    """一次 class-5 拼页结果：去重后的系统带 + 去重记录 + 帧顺序（去重顺序）。"""

    bands: tuple[SystemBand, ...]
    dedupe: tuple[DedupeRecord, ...]
    frame_order: tuple[int, ...]
    order_source: str
    warnings: tuple[str, ...] = ()

    def first_systems(self, count: int) -> tuple[SystemBand, ...]:
        return self.bands[:count]

    def summary(self) -> dict:
        pages: dict[str, list[dict]] = {}
        for band in self.bands:
            pages.setdefault(str(band.page), []).append({
                "system": band.system, "printed_first": band.printed_first,
                "source_frame": band.source_frame, "local_id": band.local_id,
                "units": band.units, "tab_lines": band.tab_lines,
                "band": [band.band_top, band.band_bottom, band.x0, band.x1],
            })
        return {
            "frames": len(self.frame_order),
            "frameOrder": list(self.frame_order),
            "orderSource": self.order_source,
            "systems": len(self.bands),
            "pages": pages,
            "dedupe": [record.as_dict() for record in self.dedupe],
            "warnings": list(self.warnings),
        }


def _row_profile(arr: np.ndarray, cut: float) -> tuple[float, ...]:
    """横向墨线行投影：厚度过滤后的谱线/TAB 行记 1，UI 条带行被厚度过滤排除。"""
    profile = np.zeros(arr.shape[0], dtype=np.float64)
    for run in line_runs(arr, cut=cut):
        profile[int(run.row)] = 1.0
    return tuple(profile.tolist())


def _patch_iou(left: FrameSystem, right: FrameSystem) -> float:
    """两个系统带的墨迹块 IoU：同一系统跨帧接近 1，版式相同但内容不同明显更低。"""
    if left.patch is None or right.patch is None:
        return 0.0
    dx = int(round(left.x0 - right.x0))
    height = min(left.patch.shape[0], right.patch.shape[0])
    width = (min(left.patch.shape[1], right.patch.shape[1] - dx) if dx >= 0
             else min(left.patch.shape[1] + dx, right.patch.shape[1]))
    if height <= 0 or width <= 0:
        return 0.0
    left_x = 0 if dx >= 0 else -dx
    right_x = dx if dx >= 0 else 0
    a = left.patch[:height, left_x:left_x + width]
    b = right.patch[:height, right_x:right_x + width]
    union = int((a | b).sum())
    return float((a & b).sum()) / union if union else 0.0


def read_frame(image_path: str, input_frame: int) -> FrameProfile:
    """一帧 → `FrameProfile`：定位系统、读印刷号链、算墨线行投影（都是现有 CV 函数）。"""
    pageset, images = locate([str(image_path)], 5)
    page = pageset.pages[0] if pageset.pages else None
    if page is None or not images:
        return FrameProfile(input_frame=input_frame, path=str(image_path),
                            width=0, height=0, deg=1.0, systems=(), row_profile=())
    image = images[0]
    arr = np.asarray(image.convert("L"))
    cut = adaptive_cut(arr)
    chain = read_printed_chain(pageset, images)
    deg = float(page.deg) if page.deg > 0 else 1.0
    systems = tuple(_system_of(page_system, input_frame, chain, arr, cut)
                    for page_system in page.systems)
    return FrameProfile(input_frame=input_frame, path=str(image_path),
                        width=int(arr.shape[1]), height=int(arr.shape[0]), deg=deg,
                        systems=systems, row_profile=_row_profile(arr, cut))


def _system_of(system, input_frame: int, chain, arr: np.ndarray, cut: float) -> FrameSystem:
    system_deg = max(1.0, (float(system.y1) - float(system.y0)) / 4.0)
    printed = chain.system_start(system.id) if chain is not None else None
    measures = list(system.measures)
    x0 = min((float(box.x0) for box in measures), default=float(system.headerX0))
    x1 = max((float(box.x1) for box in measures), default=float(system.headerX1))
    staff_top = float(system.staffLines[0]) if system.staffLines else float(system.y0)
    staff_bottom = float(system.staffLines[-1]) if system.staffLines else float(system.y1)
    tab_bottom = float(system.tabY1) if system.tabLines else staff_bottom + 4.0 * system_deg
    top, bottom = int(round(staff_top)), int(round(tab_bottom))
    left, right = int(round(x0)), int(round(x1))
    band = arr[max(0, top):max(0, bottom) + 1, max(0, left):max(0, right) + 1]
    return FrameSystem(
        input_frame=input_frame, system=int(system.id),
        local_id=f"p{input_frame}s{int(system.id)}",
        staff_top=staff_top, staff_bottom=staff_bottom, tab_bottom=tab_bottom,
        x0=x0, x1=x1, units=len(measures), tab_lines=len(system.tabLines),
        printed_first=None if printed is None else printed.value,
        ink_ratio=float((band < cut).mean()) if band.size else 0.0,
        band_top=max(0, int(round(staff_top - _BAND_MARGIN_DEG * system_deg))),
        band_bottom=min(int(arr.shape[0]) - 1,
                        int(round(tab_bottom + _BAND_MARGIN_DEG * system_deg))),
        patch=band < cut if band.size else None,
    )


def _best_shift(profile_a: Sequence[float], profile_b: Sequence[float]) -> tuple[int, float]:
    """墨线行投影互相关：`d` 使 `a[y]` 对齐 `b[y-d]`；返回 (d, 归一化得分)。"""
    a = np.asarray(profile_a, dtype=np.float64)
    b = np.asarray(profile_b, dtype=np.float64)
    height = int(a.size)
    if height == 0 or b.size == 0:
        return 0, 0.0
    correlation = np.correlate(a, b, mode="full")
    best_shift, best_score = 0, -1.0
    min_overlap = max(1, int(0.05 * height))
    for index, numerator in enumerate(correlation):
        shift = index - (height - 1)
        start = max(0, shift)
        stop = min(height, height + shift)
        if stop - start < min_overlap:
            continue
        left = a[start:stop]
        right = b[start - shift:stop - shift]
        energy = float((left * left).sum() * (right * right).sum())
        if energy <= 0:
            continue
        score = float(numerator) / energy ** 0.5
        if score > best_score:
            best_shift, best_score = shift, score
    return int(best_shift), float(best_score)


def _boundary_pairs(earlier: FrameProfile, later: FrameProfile) -> list[tuple[FrameSystem, FrameSystem]]:
    """帧边界重叠对：前一帧末尾 k 个系统 ↔ 后一帧开头 k 个系统。

    三条证据一起用：①印刷号相等（k≥1 即可，最直接）；②谱线顶/底的相对位移一致；
    ③同一系统的墨迹块 IoU ≥ `_PATCH_MIN_IOU`（区分"版式相同但内容不同"的相邻页）。
    纯几何路径还要求 |位移| ≥ `_MIN_OVERLAP_SHIFT_DEG`，防止同版式不同页的 0 位移被当重叠。
    """
    printed_pairs: list[tuple[FrameSystem, FrameSystem]] = []
    for system_a in earlier.systems:
        for system_b in later.systems:
            if (system_a.printed_first is not None
                    and system_a.printed_first == system_b.printed_first):
                printed_pairs.append((system_a, system_b))
    if printed_pairs:
        return printed_pairs
    tolerance = _SYSTEM_MATCH_TOL_DEG * earlier.deg
    min_shift = _MIN_OVERLAP_SHIFT_DEG * earlier.deg
    max_k = min(len(earlier.systems), len(later.systems))
    for count in range(max_k, _MIN_SYSTEM_MATCHES - 1, -1):
        tail = earlier.systems[-count:]
        head = later.systems[:count]
        shifts = [system_a.staff_top - system_b.staff_top
                  for system_a, system_b in zip(tail, head)]
        if max(shifts) - min(shifts) > tolerance:
            continue
        if abs(float(np.median(shifts))) < min_shift:
            continue
        if any(_patch_iou(system_a, system_b) < _PATCH_MIN_IOU
               for system_a, system_b in zip(tail, head)):
            continue
        return list(zip(tail, head))
    return []


def _pairs_score(pairs: Sequence[tuple[FrameSystem, FrameSystem]]) -> float:
    """一对重叠系统的证据强度：有印刷号相等视为最强，否则取墨迹块 IoU 均值。"""
    if not pairs:
        return 0.0
    if all(system_a.printed_first is not None
           and system_a.printed_first == system_b.printed_first
           for system_a, system_b in pairs):
        return 1.0
    return float(np.mean([_patch_iou(system_a, system_b)
                          for system_a, system_b in pairs]))


def _order_frames(profiles: Sequence[FrameProfile]) -> tuple[tuple[int, ...], str, list[str]]:
    """帧顺序：全部帧有印刷号时按最小号排；否则用"边界重叠"有向图，组件按输入顺序兜底。"""
    warnings: list[str] = []
    if profiles and all(profile.printed_values for profile in profiles):
        ordered = sorted(profiles, key=lambda item: min(item.printed_values))
        numbers = [min(item.printed_values) for item in ordered]
        if numbers != sorted(numbers):
            warnings.append("印刷号链顺序与输入顺序不一致，已按号链重排")
        return tuple(item.input_frame for item in ordered), "printed_chain", warnings
    frames = [profile.input_frame for profile in profiles]
    remaining = list(frames)
    edges: dict[int, set[int]] = {frame: set() for frame in frames}
    used_graph = False
    for position, left in enumerate(profiles):
        for right in profiles[position + 1:]:
            forward = _boundary_pairs(left, right)
            backward = _boundary_pairs(right, left)
            if max(len(forward), len(backward)) < _MIN_SYSTEM_MATCHES:
                continue
            forward_score, backward_score = _pairs_score(forward), _pairs_score(backward)
            if forward_score == backward_score:
                warnings.append(
                    f"帧{left.input_frame}与帧{right.input_frame}重叠方向两可，跳过该对")
                continue
            if forward_score > backward_score:
                edges[left.input_frame].add(right.input_frame)
            else:
                edges[right.input_frame].add(left.input_frame)
            used_graph = True
            profile_shift, _score = _best_shift(left.row_profile, right.row_profile)
            if profile_shift < 0:
                warnings.append(
                    f"帧{left.input_frame}→{right.input_frame}谱线互相关方向与边界系统对齐不一致，"
                    "以边界系统墨迹块证据为准")
    remaining = list(frames)
    order: list[int] = []
    while remaining:
        incoming = {target for targets in edges.values() for target in targets}
        ready = [frame for frame in remaining if frame not in incoming]
        frame = ready[0] if ready else remaining[0]
        if not ready:
            warnings.append("帧顺序图有环，按输入顺序兜底")
        order.append(frame)
        remaining.remove(frame)
        edges[frame] = set()
        for targets in edges.values():
            targets.discard(frame)
    source = "overlap" if used_graph else "input"
    if not any(profile.printed_values for profile in profiles):
        warnings.append("印刷号链无可信号：帧顺序用谱线重叠图，无法判序处按输入顺序兜底")
    return tuple(order), source, warnings


def _keeper_score(system: FrameSystem, page: int) -> tuple:
    """重复系统保留优先级：号可读 > TAB 完整 > 小节单位多 > 墨迹完整 > 靠后帧。"""
    return (
        1 if system.printed_first is not None else 0,
        1 if system.tab_lines >= 4 else 0,
        system.units,
        round(system.ink_ratio, 3),
        page,
    )


def align_frames(image_paths: Sequence[str]) -> PageAssembly:
    """帧图列表 → 去重后的系统带与拼页顺序（运行时唯一入口，纯几何 + 号链）。"""
    profiles = [read_frame(str(path), index + 1)
                for index, path in enumerate(image_paths)]
    order, order_source, warnings = _order_frames(profiles)
    page_of = {frame: page for page, frame in enumerate(order, start=1)}
    ordered = sorted(profiles, key=lambda item: page_of[item.input_frame])
    bands: list[SystemBand] = []
    band_page: list[int] = []
    dedupe: list[DedupeRecord] = []
    for index, profile in enumerate(ordered):
        page = page_of[profile.input_frame]
        previous = ordered[index - 1] if index > 0 else None
        duplicates = _boundary_pairs(previous, profile) if previous is not None else []
        duplicate_b: dict[str, FrameSystem] = {
            system_b.local_id: system_a for system_a, system_b in duplicates}
        for system in profile.systems:
            candidate = duplicate_b.get(system.local_id)
            if candidate is None:
                bands.append(_band(system, page))
                band_page.append(page)
                continue
            position = _find_band(bands, candidate)
            candidate_page = band_page[position]
            if _keeper_score(system, page) > _keeper_score(candidate, candidate_page):
                bands[position] = _band(system, page)
                band_page[position] = page
                dedupe.append(DedupeRecord(
                    kept=system.local_id, dropped=(candidate.local_id,),
                    reason="跨帧同一系统：号可读/TAB 完整/单位/墨迹优先，平手取靠后帧"))
            else:
                dedupe.append(DedupeRecord(
                    kept=candidate.local_id, dropped=(system.local_id,),
                    reason="跨帧同一系统：号可读/TAB 完整/单位/墨迹优先，平手取靠后帧"))
    return PageAssembly(bands=tuple(bands), dedupe=tuple(dedupe), frame_order=order,
                        order_source=order_source, warnings=tuple(warnings))


def _band(system: FrameSystem, page: int) -> SystemBand:
    return SystemBand(page=page, system=system.system,
                      printed_first=system.printed_first,
                      source_frame=system.input_frame, local_id=system.local_id,
                      staff_top=system.staff_top, staff_bottom=system.staff_bottom,
                      tab_bottom=system.tab_bottom, x0=system.x0, x1=system.x1,
                      units=system.units, tab_lines=system.tab_lines,
                      band_top=system.band_top, band_bottom=system.band_bottom)


def _find_band(bands: Sequence[SystemBand], system: FrameSystem) -> int:
    for index, band in enumerate(bands):
        if band.local_id == system.local_id and band.source_frame == system.input_frame:
            return index
    raise ValueError(f"去重记录引用了不在保留列表里的系统：{system.local_id}")
