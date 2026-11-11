"""TAB onset x 锚点对账（R-20）：TAB 数字是权威 onset x，只产出证据。

TAB 数字块中心（页面坐标）按 x 聚类成 onset（同一时刻多弦 = 和弦）；用单弦 1:1
配对的中位数校准系统级 Δx 偏置；然后对每个 onset 检查 ±0.9 格内有没有足够符头。
产出 `MissingOnset`（有 anchor 无符头 = 缺口清单）与 `unanchored` 符头（有符头无
anchor，连音后半/密集段允许出现），供验算层/审核脚本量化。

`recover_missing_heads` 在缺口 onset 的窄 x 窗口里做二次扫描（R-20）：只补几何证据
（模板分/形状/线间网格/实心空心），补不回就留在 `still_missing`，**不许按 anchor 造音符**。
密集段 TAB 数字并块时（块覆盖字形数 < 逐字形数）用 `supplementary_onsets` 的逐字形 x
当补充搜索提示（不改读值语义）；这类窗口允许"邻头贴连"的宽度例外（≥`_ONSET_MERGED_WIDTH_MAX_DEG`）。
**纯函数**：不调模型、不读写文件、不改符头、不补音符（SP-07 的独立对账证据口径）。
"""

from __future__ import annotations

from collections.abc import Sequence
from dataclasses import dataclass

import numpy as np

from ...kernel.contracts import System
from ..locate.staff.heads import NoteHead, find_noteheads_in_window

# ---- §5.2 登记的固定常量（改这些先改规格）-------------------------------------
# 同一 onset 的 x 聚类间距：同一时刻多弦（和弦）的 TAB 数字中心横向抖动实测 <0.3 格。
_ONSET_CLUSTER_DX_DEG = 0.35
# Δx 校准的 1:1 配对半径：单弦 onset 与 ±1.5 格内**唯一**符头配对。
_ONSET_CALIB_DX_DEG = 1.5
# 校准样本下限：不足 3 个样本没有统计意义，offset 取 0（不猜）。
_ONSET_CALIB_MIN_SAMPLES = 3
# 对账命中半径：gallery 实测 Δx 中位数 2.0 px = 0.056 格、p10/p90 ≈ ∓0.1/+0.1 格。
_ONSET_MATCH_DX_DEG = 0.9
# 缺口窄窗二次扫描（R-20 补扫）：窗口 x = onset 中心 + Δx 偏置 ±0.6 格。
_ONSET_SCAN_PAD_X_DEG = 0.6
# 窗口 y = 五线谱首末线上下各 8.5 格（下方在 tabY0 前截断）——覆盖常见加线区。
_ONSET_SCAN_PAD_Y_DEG = 8.5
# 补回头与已检出符头合并时判"同一位置"的容差（与 heads.py 的 `_DEDUP_EPS_DEG` 同口径）。
_DEDUP_EPS_DEG = 0.05


@dataclass(frozen=True)
class TabOnset:
    """一个 TAB onset：小节号、页面 x（簇内块中心中位数）、出现的弦号与连音标记。"""

    measure: int
    x: float
    strings: tuple[int, ...]   # 升序、去重
    tied: tuple[bool, ...]      # 与 strings 同序（同弦多块取 OR）


@dataclass(frozen=True)
class MissingOnset:
    """有 anchor、符头不够的缺口：期望数 = 不同弦数，`heads` 是已命中的符头 x（证据）。"""

    onset: TabOnset
    expected: int
    found: int
    heads: tuple[float, ...]


@dataclass(frozen=True)
class Reconciliation:
    """一个系统（或一段）的 x-anchor 对账结果；只做证据，不改符头。"""

    offset: float                    # Δx 偏置（页面 px，中位数；样本不足时 0.0）
    matched: int                     # 1:1 配对成功的 onset 数（校准样本数）
    missing: tuple[MissingOnset, ...]
    unanchored: tuple[float, ...]    # 没有 onset 命中的符头中心 x


@dataclass(frozen=True)
class Recovery:
    """缺口窄窗补扫结果（R-20）：合并后的符头、新补回的头、补扫后仍缺的 onset。

    `heads` 按 x 升序，含原已检出符头 + `recovered`；`still_missing` 必须保留为证据，
    不许因为"有 anchor"就造音符/补时值。列表字段只在构造后读取，不再改写。
    """

    heads: list[NoteHead]
    recovered: list[NoteHead]
    still_missing: tuple[MissingOnset, ...]
    offset: float = 0.0


def onsets_of_blocks(
    blocks_by_measure: dict[int, list[dict]], deg: float
) -> list[TabOnset]:
    """TAB 块 → onset 列表（按 (小节, x) 升序）。

    每个块字典需要页面坐标 `"x"`（`read_tab_facts` 已补）；同小节内按 x 单链聚类，
    相邻块间距 ≤ `_ONSET_CLUSTER_DX_DEG` 格算同一 onset，簇内 x 取中位数。
    """
    onsets: list[TabOnset] = []
    for measure, blocks in blocks_by_measure.items():
        ordered = sorted(blocks, key=lambda block: float(block["x"]))
        clusters: list[list[dict]] = []
        for block in ordered:
            if clusters and (
                float(block["x"]) - float(clusters[-1][-1]["x"])
                <= _ONSET_CLUSTER_DX_DEG * deg
            ):
                clusters[-1].append(block)
            else:
                clusters.append([block])
        for cluster in clusters:
            flags: dict[int, bool] = {}
            for block in cluster:
                string = int(block["string"])
                flags[string] = flags.get(string, False) or bool(block.get("tied", False))
            strings = tuple(sorted(flags))
            onsets.append(
                TabOnset(
                    measure=int(measure),
                    x=float(np.median([float(block["x"]) for block in cluster])),
                    strings=strings,
                    tied=tuple(flags[string] for string in strings),
                )
            )
    onsets.sort(key=lambda onset: (onset.measure, onset.x))
    return onsets


def calibration_samples(
    onsets: Sequence[TabOnset], heads_x: Sequence[float], deg: float
) -> tuple[float, ...]:
    """Δx 校准样本：单弦 onset 与 ±`_ONSET_CALIB_DX_DEG` 格内**唯一**符头的 x 差。"""
    limit = _ONSET_CALIB_DX_DEG * deg
    samples: list[float] = []
    for onset in onsets:
        if len(onset.strings) != 1:
            continue
        near = [float(head) for head in heads_x if abs(float(head) - onset.x) <= limit]
        if len(near) == 1:
            samples.append(near[0] - onset.x)
    return tuple(samples)


def calibrate_offset(
    onsets: Sequence[TabOnset], heads_x: Sequence[float], deg: float
) -> float:
    """系统级 Δx 偏置：校准样本中位数；样本 < `_ONSET_CALIB_MIN_SAMPLES` 时 0.0。"""
    samples = calibration_samples(onsets, heads_x, deg)
    if len(samples) < _ONSET_CALIB_MIN_SAMPLES:
        return 0.0
    return float(np.median(samples))


def reconcile(
    onsets: Sequence[TabOnset], heads_x: Sequence[float], deg: float
) -> Reconciliation:
    """按 onset 对账符头：命中半径 ±0.9 格；期望数 = 不同弦数。

    `missing`：期望数（不同弦数）> 命中符头数的 onset；`unanchored`：没有被任何
    onset 命中的符头 x（连音后半/密集段允许出现，只作证据）。
    """
    heads = [float(head) for head in heads_x]
    samples = calibration_samples(onsets, heads, deg)
    offset = float(np.median(samples)) if len(samples) >= _ONSET_CALIB_MIN_SAMPLES else 0.0
    limit = _ONSET_MATCH_DX_DEG * deg
    matched_heads: set[int] = set()
    missing: list[MissingOnset] = []
    for onset in onsets:
        target = onset.x + offset
        near = [
            (index, head)
            for index, head in enumerate(heads)
            if abs(head - target) <= limit
        ]
        expected = len(onset.strings)
        found = len(near)
        matched_heads.update(index for index, _head in near)
        if found < expected:
            missing.append(
                MissingOnset(
                    onset=onset,
                    expected=expected,
                    found=found,
                    heads=tuple(head for _index, head in near),
                )
            )
    unanchored = tuple(head for index, head in enumerate(heads) if index not in matched_heads)
    return Reconciliation(
        offset=offset,
        matched=len(samples),
        missing=tuple(missing),
        unanchored=unanchored,
    )


def onsets_of_glyphs(
    glyphs_by_measure: dict[int, list[dict]], deg: float
) -> list[TabOnset]:
    """逐字形 anchor → onset 列表（R-20 补充 anchor；按 (小节, x) 升序）。

    `glyphs_by_measure` 的每个字形需要页面坐标 `"x"` 与弦号 `"string"`（来自
    `scan_digit_glyphs`）。聚类口径与 `onsets_of_blocks` 相同：同小节相邻字形 x 差
    ≤`_ONSET_CLUSTER_DX_DEG` 格算同一 onset，x 取中位数、strings 去重升序。
    """
    onsets: list[TabOnset] = []
    for measure, glyphs in glyphs_by_measure.items():
        ordered = sorted(glyphs, key=lambda glyph: float(glyph["x"]))
        clusters: list[list[dict]] = []
        for glyph in ordered:
            if clusters and (
                float(glyph["x"]) - float(clusters[-1][-1]["x"])
                <= _ONSET_CLUSTER_DX_DEG * deg
            ):
                clusters[-1].append(glyph)
            else:
                clusters.append([glyph])
        for cluster in clusters:
            strings = tuple(sorted({int(glyph["string"]) for glyph in cluster}))
            onsets.append(
                TabOnset(
                    measure=int(measure),
                    x=float(np.median([float(glyph["x"]) for glyph in cluster])),
                    strings=strings,
                    tied=tuple(False for _string in strings),
                )
            )
    onsets.sort(key=lambda onset: (onset.measure, onset.x))
    return onsets


def supplementary_onsets(
    blocks_by_measure: dict[int, list[dict]],
    glyphs_by_measure: dict[int, list[dict]],
    deg: float,
) -> list[TabOnset]:
    """R-20 补充 anchor：逐字形数 > 块内 glyph 总数的小节，用逐字形 x 当额外搜索提示。

    触发判据是"数据不一致"：某小节的原始逐字形数比 `scan_digits` 块覆盖的字形总数多，
    说明有字形被并块/整组丢掉（`_assemble_blocks` 会把 3+ 字形组整组丢弃）。这些逐字形 x
    仍然可靠，但**只当"去哪里找符头"的搜索提示**，不进 `reconcile` 主 anchor 证据，也不改
    onset/时值语义（SP-09 边界）。
    """
    lost: dict[int, list[dict]] = {}
    for measure, glyphs in glyphs_by_measure.items():
        covered = sum(
            int(block.get("glyphs", 1))
            for block in blocks_by_measure.get(int(measure), [])
        )
        if len(glyphs) > covered:
            lost[int(measure)] = glyphs
    return onsets_of_glyphs(lost, deg)


def _unsorted_recovery(
    heads: Sequence[NoteHead], missing: tuple[MissingOnset, ...], offset: float
) -> Recovery:
    """没有可补扫空间时的收尾：已检出头 + 缺口清单原样返回（不造音符）。"""
    return Recovery(
        heads=sorted(heads, key=lambda head: head.x),
        recovered=[],
        still_missing=missing,
        offset=offset,
    )


def _scan_bounds(system: System, deg: float, height: int) -> tuple[float, float] | None:
    """窄窗的 y 范围：谱线上下各 `_ONSET_SCAN_PAD_Y_DEG` 格，TAB 带顶前截断、按页边裁剪。"""
    staff_lines = [float(line) for line in system.staffLines]
    if len(staff_lines) < 2:
        return None
    y_top = staff_lines[0] - _ONSET_SCAN_PAD_Y_DEG * deg
    y_bottom = staff_lines[-1] + _ONSET_SCAN_PAD_Y_DEG * deg
    if system.tabLines:
        # 不把 TAB 数字/弦线当符头扫进来。
        y_bottom = min(y_bottom, float(system.tabY0))
    y_top = max(0.0, y_top)
    y_bottom = min(float(height), y_bottom)
    if y_bottom <= y_top:
        return None
    return y_top, y_bottom


def _scan_window(
    arr: np.ndarray,
    system: System,
    deg: float,
    centre: float,
    x_pad: float,
    y_top: float,
    y_bottom: float,
    exclude: Sequence[tuple[float, float, float, float]],
    merged: list[NoteHead],
    merged_aware: bool,
    cut: float | None = None,
) -> list[NoteHead]:
    """窄窗补扫：新头与 `merged` 按 (x,y) `_DEDUP_EPS_DEG` 容差去重后并入，返回新增头。"""
    fresh = find_noteheads_in_window(
        arr,
        system,
        deg,
        centre - x_pad,
        centre + x_pad,
        y_top,
        y_bottom,
        exclude=exclude,
        stack_aware=True,
        merged_aware=merged_aware,
        cut=cut,
    )
    added: list[NoteHead] = []
    for head in fresh:
        duplicate = any(
            abs(existing.x - head.x) <= _DEDUP_EPS_DEG * deg
            and abs(existing.y - head.y) <= _DEDUP_EPS_DEG * deg
            for existing in merged
        )
        if duplicate:
            continue
        merged.append(head)
        added.append(head)
    return added


def _scan_anchors(
    arr: np.ndarray,
    system: System,
    deg: float,
    gaps: Reconciliation,
    supplementary: Sequence[TabOnset],
    x_pad: float,
    y_top: float,
    y_bottom: float,
    exclude: Sequence[tuple[float, float, float, float]],
    merged: list[NoteHead],
    cut: float | None = None,
) -> list[NoteHead]:
    """主 anchor 缺口用普通窗口；R-20 补充 anchor 只当搜索提示、允许邻头贴连量宽例外。"""
    recovered: list[NoteHead] = []
    for gap in gaps.missing:
        recovered.extend(_scan_window(
            arr, system, deg, gap.onset.x + gaps.offset, x_pad,
            y_top, y_bottom, exclude, merged, merged_aware=False, cut=cut,
        ))
    match_limit = _ONSET_MATCH_DX_DEG * deg
    for onset in supplementary:
        target = onset.x + gaps.offset
        found = sum(1 for head in merged if abs(head.x - target) <= match_limit)
        if found >= len(onset.strings):
            continue
        recovered.extend(_scan_window(
            arr, system, deg, target, x_pad,
            y_top, y_bottom, exclude, merged, merged_aware=True, cut=cut,
        ))
    return recovered


def recover_missing_heads(
    arr: np.ndarray,
    system: System,
    deg: float,
    onsets: Sequence[TabOnset],
    heads: Sequence[NoteHead],
    exclude: Sequence[tuple[float, float, float, float]] = (),
    supplementary: Sequence[TabOnset] = (),
    cut: float | None = None,
) -> Recovery:
    """对 `reconcile` 报出的缺口做窄 x 窗口二次扫描，补回被基础带/全局 x-NMS 漏掉的符头。

    每个缺口 onset 的窗口：x = `onset.x + offset ± 0.6 格`；y = 谱线上下各 8.5 格
    （下方在 TAB 带顶 `system.tabY0` 前截断、再按页边裁剪）。窗口内用
    `find_noteheads_in_window(stack_aware=True)`（(x,y) 双条件去重，同 x 叠置和弦各自保留），
    新头与已检出符头按 (x,y) `_DEDUP_EPS_DEG` 格合并。补扫后重跑 `reconcile`，仍不足的
    onset 留在 `still_missing`（**只留证据，不造音符**；红线：不许因为"有 anchor"补音/补时值）。

    `supplementary` 是 R-20 补充 anchor（`supplementary_onsets` 产出，逐字形 x）：**只做
    搜索提示**，不进入 `still_missing` 的主 anchor 口径；这类窗口允许 merged-aware 量宽例外
    （邻头贴连的密集和弦/32 分音符段），其余闸门与基础带完全相同。

    `cut` 给了就透传给窄窗 `find_noteheads_in_window`（class-5 每页一次；与整页读同一阈值）。
    """
    heads_list = list(heads)
    supplementary = tuple(supplementary)
    gaps = reconcile(onsets, [head.x for head in heads_list], deg)
    if not gaps.missing and not supplementary:
        return _unsorted_recovery(heads_list, (), gaps.offset)
    bounds = _scan_bounds(system, deg, int(arr.shape[0]))
    if bounds is None:
        return _unsorted_recovery(heads_list, gaps.missing, gaps.offset)
    y_top, y_bottom = bounds
    merged = list(heads_list)
    recovered = _scan_anchors(
        arr, system, deg, gaps, supplementary,
        _ONSET_SCAN_PAD_X_DEG * deg, y_top, y_bottom, exclude, merged, cut=cut,
    )
    merged.sort(key=lambda head: head.x)
    recovered.sort(key=lambda head: head.x)
    still_missing = reconcile(onsets, [head.x for head in merged], deg).missing
    return Recovery(
        heads=merged,
        recovered=recovered,
        still_missing=still_missing,
        offset=gaps.offset,
    )
