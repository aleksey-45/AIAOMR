"""符头候选的判定与输出：外接框验收、实心/空心分类、rest-first 排除（R-12/R-20）。

只做几何（SP-06）：输出位置、外接框尺寸、实心/空心、模板分，**不输出**音高/时值/谱号语义。
"""

from __future__ import annotations

from collections.abc import Sequence
from dataclasses import dataclass

import numpy as np

from ....kernel.contracts import System
from ..preprocess import cut_of
from .head_measure import measure_head
from .head_scan import (
    Accepted,
    Band,
    Candidate,
    accept_candidates,
    band_index,
    ledger_bands,
    merge_ledger_heads,
    scan_band,
)
from .head_templates import (
    DEDUP_EPS_DEG,
    HEAD_FILL_MARGIN,
    HEAD_MAX_HEIGHT_DEG,
    HEAD_MAX_WIDTH_DEG,
    HEAD_MIN_HEIGHT_DEG,
    HEAD_MIN_WIDTH_DEG,
    HEAD_PEAK_WIN_DEG,
    HOLLOW_ACCEPT_WIDTH_DEG,
    HOLLOW_MAX_WIDTH_DEG,
    ONSET_MERGED_WIDTH_MAX_DEG,
    templates,
    templates_for_scan,
)
from .raster import ink

# ---- task-20：视频尺度（deg≤24）符头补扫；class-3（deg≈35.5）不进入，结果逐字节不变 ----
#: 视频尺度门控。
HEAD_RESCUE_DEG_MAX = 24.0
#: 贴连对救援：宽度超出验收上界的候选，若同 y（±0.35 格）有已收符头、水平距 0.85–3.0 格，
#: 按 merged_aware 口径收回（宽度截到上界）——干净导出版 16 分对相邻符头被量宽撑大 1–2 px。
HEAD_RESCUE_NEIGHBOR_DY_DEG = 0.35
HEAD_RESCUE_NEIGHBOR_DX_DEG = (0.85, 3.0)
#: header 区 hollow 头补扫：`headerX1` 把紧跟谱号/调号的 half/whole 头挡在搜索窗左界外
#: （SWM d10 低音 half 头中心 x≈208、headerX1=222.9）；只收 hollow 候选，避免谱号误检。


def _same_head(first: NoteHead, second: NoteHead, deg: float) -> bool:
    """两个候选是否同一符头（(x,y) 双条件，与 head_scan 的去重口径一致）。"""
    return (abs(first.x - second.x) <= DEDUP_EPS_DEG * deg
            and abs(first.y - second.y) <= DEDUP_EPS_DEG * deg)


def _with_rescued_merged_heads(
    accepted: Sequence[Accepted],
    bands: Sequence[Band],
    deg: float,
    exclude: Sequence[tuple[float, float, float, float]],
    heads: list[NoteHead],
) -> list[NoteHead]:
    """补收"贴连 16 分对"里被量宽撑大而丢的符头（只视频尺度；带 (x,y) 去重）。"""
    merged = heads_from_accepted(accepted, bands, deg, exclude, merged_aware=True)
    existing = list(heads)
    for head in merged:
        if any(_same_head(head, other, deg) for other in existing):
            continue
        neighbours = [other for other in existing
                      if abs(other.y - head.y) <= HEAD_RESCUE_NEIGHBOR_DY_DEG * deg]
        if not any(HEAD_RESCUE_NEIGHBOR_DX_DEG[0] * deg
                   <= abs(other.x - head.x) <= HEAD_RESCUE_NEIGHBOR_DX_DEG[1] * deg
                   for other in neighbours):
            continue
        existing.append(head)
    existing.sort(key=lambda head: head.x)
    return existing


def _header_hollow_heads(
    arr: np.ndarray, system: System, deg: float, cut: float,
    y0: int, y1: int, all_templates: Sequence,
) -> list[NoteHead]:
    """header 区（首盒左端→headerX1）只收 hollow 符头：补回被 headerX1 挡住的高/低音 half/whole。"""
    header_x1 = getattr(system, "headerX1", None)
    if not header_x1 or not system.measures:
        return []
    left = int(np.floor(float(system.measures[0].x0)))
    right = int(np.ceil(float(header_x1)))
    if right - left < 3:
        return []
    sub = arr[y0:y1, left:right]
    region = Band(x0=left, y0=y0, ink=ink(sub), dark=sub < cut)
    window = max(1, int(round(HEAD_PEAK_WIN_DEG * deg)))
    accepted = accept_candidates(
        scan_band(region, all_templates, window, 0), [region],
        float(system.staffLines[-1]), deg,
    )
    hollow = [entry for entry in accepted if entry.hollow_score > entry.filled_score]
    return heads_from_accepted(hollow, [region], deg)


def _merge_extra_heads(
    heads: Sequence[NoteHead], extra: Sequence[NoteHead], deg: float
) -> list[NoteHead]:
    """把补扫候选并入已有符头（(x,y) 去重），按 x 升序。"""
    merged = list(heads)
    for head in extra:
        if any(_same_head(head, other, deg) for other in merged):
            continue
        merged.append(head)
    merged.sort(key=lambda head: head.x)
    return merged


@dataclass(frozen=True)
class NoteHead:
    """一个符头候选：中心坐标与外接框尺寸（与传入 `arr` 同一坐标系，像素）。

    `filled` 为 True/False 表示实心/空心；两种模板的最高分分不开时为 None（位置照留）。
    `score` 是归一化互相关分。
    """

    x: float
    y: float
    width: float
    height: float
    filled: bool | None
    score: float


def heads_from_accepted(
    accepted: Sequence[Accepted],
    bands: Sequence[Band],
    deg: float,
    exclude: Sequence[tuple[float, float, float, float]] = (),
    merged_aware: bool = False,
) -> list[NoteHead]:
    """通过闸门的候选 → `NoteHead`（量外接框、判实心/空心、rest-first 排除），按 x 升序。

    `merged_aware=True` 只放宽"宽度上界"这一道：相邻符头贴连把 `measure_head` 的宽度撑大时，
    只要 ≤`ONSET_MERGED_WIDTH_MAX_DEG` 就保留位置、宽度截到验收上界；其余闸门全部不变。
    只供 R-20 补充 anchor 窗口用（默认 False，全局路径不变）。
    """
    heads: list[NoteHead] = []
    for entry in accepted:
        if exclude and any(
            left <= entry.x <= right and top <= entry.y <= bottom
            for left, top, right, bottom in exclude
        ):
            # rest-first：非 unknown 休止区域已占用，不再从这里出符头。
            continue
        region = bands[entry.band]
        # 用两类模板分先判"空心倾向"，决定量外接框时的最大宽度与验收带：空心排版字形
        # 比实心宽（whole 实测 1.66–1.72 格），实心验收带保持原样，不因放宽误检实心。
        hollow_like = entry.hollow_score > entry.filled_score
        max_width_deg = HOLLOW_MAX_WIDTH_DEG if hollow_like else HEAD_MAX_WIDTH_DEG
        accept_width_deg = HOLLOW_ACCEPT_WIDTH_DEG if hollow_like else HEAD_MAX_WIDTH_DEG
        head_width, head_height = measure_head(
            region.dark, entry.x - region.x0, entry.y - region.y0, deg, max_width_deg
        )
        if not (
            HEAD_MIN_HEIGHT_DEG * deg <= head_height <= HEAD_MAX_HEIGHT_DEG * deg
            and HEAD_MIN_WIDTH_DEG * deg <= head_width
        ):
            continue
        if head_width > accept_width_deg * deg:
            if not merged_aware or head_width > ONSET_MERGED_WIDTH_MAX_DEG * deg:
                continue
            # 邻头贴连：模板峰 + 形状 + 网格都过的真头，只把量到的宽度截到验收上界。
            head_width = accept_width_deg * deg
        best = max(entry.filled_score, entry.hollow_score)
        if abs(entry.filled_score - entry.hollow_score) < HEAD_FILL_MARGIN * best:
            filled: bool | None = None
        else:
            filled = entry.filled_score > entry.hollow_score
        heads.append(
            NoteHead(
                x=entry.x,
                y=entry.y,
                width=head_width,
                height=head_height,
                filled=filled,
                score=float(best),
            )
        )
    heads.sort(key=lambda head: head.x)
    return heads


def find_noteheads(
    arr: np.ndarray,
    system: System,
    deg: float,
    exclude: Sequence[tuple[float, float, float, float]] = (),
    cut: float | None = None,
) -> list[NoteHead]:
    """在五线谱带里找符头候选，按 x 升序返回（R-12）。

    `arr` 是灰度图，`system` 的 `staffLines`/`headerX1`/`measures` 用来定搜索带与网格，
    `deg` 是谱线间距。`exclude` 是图像坐标的 bbox 列表 `(x0, y0, x1, y1)`：候选中心落在
    任一 bbox 内就丢弃——rest-first 下高置信休止区域（bar/rect_sits/rect_hangs）不再产出
    符头（默认空，保持兼容）。`cut` 给了就按页复用二值化阈值（class-5 每页一次）。
    判不准的候选（形状不像符头、落不进线/间网格、尺寸超范围）
    直接丢弃，不猜；实心/空心分不开时保留位置并标 `filled=None`。

    基础带仍是谱线上下各 2.5 格；带外音符靠加线感知动态带补。没有加线的系统只跑基础带，
    结果与旧实现逐字节一致。
    """
    if not system.measures or deg <= 0:
        return []
    staff_lines = [float(line) for line in system.staffLines]
    if len(staff_lines) < 2:
        return []
    bottom = staff_lines[-1]

    y0, y1, x0, x1 = band_index(system, deg, arr.shape)
    if y1 <= y0 or x1 <= x0:
        return []
    cut = cut_of(arr, cut)
    all_templates = templates(deg)
    window = max(1, int(round(HEAD_PEAK_WIN_DEG * deg)))

    # 第一块永远是基础带；有加线时才追加局部条带（R-12 动态带）。
    base_band = Band(
        x0=x0, y0=y0, ink=ink(arr[y0:y1, x0:x1]), dark=arr[y0:y1, x0:x1] < cut
    )
    ledger = ledger_bands(
        arr,
        system,
        deg,
        cut,
        x0,
        x1,
        max(template.shape[0] for _filled, template, _floor in all_templates),
    )
    bands = [base_band] + ledger

    # 基础带照旧走三步闸门（形状 → 网格 → x 方向去重）；加线条带是另一批候选，也走同一套
    # 闸门，最后与基础带结果按 (x, y) 合并。没有加线时加线批为空，结果与旧实现完全一致。
    # 和弦音同 x 不同 y：全局 NMS 也用 (x,y) 双条件（同 x 但纵向错开 >0.4 格不算重复）。
    # 基础带用确定性裁剪表（T29，22/90）：只换扫描模板集合，accept/NMS/heads 闸门原样；
    # 加线条带仍用全部模板（低频加线字形不赌裁剪表），R-20 窄窗补扫同理。
    accepted = accept_candidates(
        scan_band(base_band, templates_for_scan(deg), window, 0), bands, bottom, deg,
        stack_aware=True,
    )
    if ledger:
        ledger_candidates: list[Candidate] = []
        for band_number in range(1, len(bands)):
            ledger_candidates.extend(
                scan_band(bands[band_number], all_templates, window, band_number)
            )
        if ledger_candidates:
            merge_ledger_heads(
                accepted, accept_candidates(ledger_candidates, bands, bottom, deg), deg
            )

    heads = heads_from_accepted(accepted, bands, deg, exclude)
    if 0.0 < deg <= HEAD_RESCUE_DEG_MAX:
        # 视频尺度补扫（class-3 不进入）：贴连 16 分对宽度救援 + header 区 hollow 头。
        heads = _with_rescued_merged_heads(accepted, bands, deg, exclude, heads)
        extra = _header_hollow_heads(arr, system, deg, cut, y0, y1, all_templates)
        heads = _merge_extra_heads(heads, extra, deg)
    return heads


def find_noteheads_in_window(
    arr: np.ndarray,
    system: System,
    deg: float,
    x0: float,
    x1: float,
    y0: float,
    y1: float,
    exclude: Sequence[tuple[float, float, float, float]] = (),
    stack_aware: bool = True,
    merged_aware: bool = False,
    cut: float | None = None,
) -> list[NoteHead]:
    """在给定窗口里二次扫描符头候选（R-20 缺口窄窗补扫），按 x 升序返回。

    `x0..x1`/`y0..y1` 是**候选中心**允许的页面坐标窗口；ROI 会按最大模板半宽/半高外扩，
    保证模板完整放得进 ROI——但候选中心落在窗口外的一律丢弃，不把窗口外内容扫进来。
    `stack_aware=True` 时去重改 (x,y) 双条件（同 x 上下叠置的和弦/八度不会被 x-NMS 吃掉）；
    `False` 时沿用全局 0.8 格 x 口径。`exclude` 与 `find_noteheads` 同义（rest-first 屏蔽）。
    `merged_aware=True` 只用于 R-20 补充 anchor 窗口：邻头贴连把量宽撑大时允许宽度到
    3.0 格（位置保留、宽度截到验收上界），其余闸门不变。`cut` 给了就按页复用二值化阈值
    （class-5 每页一次；与整页读同一口径）。
    只返回候选，不写回 `system`；模板/形状/线间网格/实心空心判定与基础带完全相同。
    """
    staff_lines = [float(line) for line in system.staffLines]
    if not system.measures or deg <= 0 or len(staff_lines) < 2:
        return []
    height, width = arr.shape
    all_templates = templates(deg)
    max_template_w = max(template.shape[1] for _filled, template, _floor in all_templates)
    max_template_h = max(template.shape[0] for _filled, template, _floor in all_templates)
    wx0, wx1 = sorted((float(x0), float(x1)))
    wy0, wy1 = sorted((float(y0), float(y1)))
    left = max(0, int(np.floor(wx0)) - max_template_w // 2 - 1)
    right = min(width, int(np.ceil(wx1)) + max_template_w // 2 + 2)
    top = max(0, int(np.floor(wy0)) - max_template_h // 2 - 1)
    bottom_roi = min(height, int(np.ceil(wy1)) + max_template_h // 2 + 2)
    if right <= left or bottom_roi <= top:
        return []
    cut = cut_of(arr, cut)
    region = Band(
        x0=left,
        y0=top,
        ink=ink(arr[top:bottom_roi, left:right]),
        dark=arr[top:bottom_roi, left:right] < cut,
    )
    window = max(1, int(round(HEAD_PEAK_WIN_DEG * deg)))
    accepted = accept_candidates(
        scan_band(region, all_templates, window, 0), [region], staff_lines[-1], deg,
        stack_aware=stack_aware,
    )
    inside = [
        entry for entry in accepted
        if wx0 <= entry.x <= wx1 and wy0 <= entry.y <= wy1
    ]
    return heads_from_accepted(inside, [region], deg, exclude, merged_aware=merged_aware)
