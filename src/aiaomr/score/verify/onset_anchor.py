"""TAB onset x 锚点对账（R-20）：TAB 数字是权威 onset x，只产出证据。

TAB 数字块中心（页面坐标）按 x 聚类成 onset（同一时刻多弦 = 和弦）；用单弦 1:1
配对的中位数校准系统级 Δx 偏置；然后对每个 onset 检查 ±0.9 格内有没有足够符头。
产出 `MissingOnset`（有 anchor 无符头 = 缺口清单）与 `unanchored` 符头（有符头无
anchor，连音后半/密集段允许出现），供验算层/审核脚本量化。**纯函数**：不调模型、
不读写文件、不改符头、不补音符（SP-07 的独立对账证据口径）。
"""

from __future__ import annotations

from collections.abc import Sequence
from dataclasses import dataclass

import numpy as np

# ---- §5.2 登记的固定常量（改这些先改规格）-------------------------------------
# 同一 onset 的 x 聚类间距：同一时刻多弦（和弦）的 TAB 数字中心横向抖动实测 <0.3 格。
_ONSET_CLUSTER_DX_DEG = 0.35
# Δx 校准的 1:1 配对半径：单弦 onset 与 ±1.5 格内**唯一**符头配对。
_ONSET_CALIB_DX_DEG = 1.5
# 校准样本下限：不足 3 个样本没有统计意义，offset 取 0（不猜）。
_ONSET_CALIB_MIN_SAMPLES = 3
# 对账命中半径：gallery 实测 Δx 中位数 2.0 px = 0.056 格、p10/p90 ≈ ∓0.1/+0.1 格。
_ONSET_MATCH_DX_DEG = 0.9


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
