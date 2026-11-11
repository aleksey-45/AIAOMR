"""定位层共用的像素预处理：二值化、谱线行 run、墨迹跨度（规格 §2.1 R-02/R-03）。

这里**不带任何带语义**：不知道哪个是五线谱、哪个是 TAB，只回答"哪些行是贯穿的墨线、每行的墨迹从哪到哪"；把两个带配成系统是 `system.py` 的事。"""

from __future__ import annotations

from dataclasses import dataclass
from typing import Any

import numpy as np

# 两行算同一组谱线的最大间隔（像素）。谱线本身是 1~3 px，间断只可能来自抗锯齿。
_ROW_MERGE_GAP = 2


@dataclass(frozen=True)
class LineRun:
    """一条横向墨线：`center` 是中心行（浮点），`top`/`bottom` 是它覆盖的行范围。

    `extent` 是中心行上墨迹的跨度（first..last）；覆盖率拿墨迹数除以**这一行自己的跨度**，
    只画了页面三成宽的短末行也不会被判成噪声。"""

    center: float
    top: int
    bottom: int
    extent: int

    @property
    def row(self) -> int:
        """取整后的中心行；定位层的纵向比较历史上一律用整数像素，这里保持同一口径。"""
        return int(round(self.center))


def adaptive_cut(arr: np.ndarray) -> float:
    """行分割的灰度阈值取页面自己亮度的低分位，不用固定 128。

    旧教训：视频截图里的谱线可能只有 150 左右，而播放器界面比它还黑，拿 128 去切会切掉界面、留下噪声。"""
    return float(max(60.0, min(200.0, np.percentile(arr, 80) - 60.0)))


def cut_of(arr: np.ndarray, cut: float | None = None) -> float:
    """行分割阈值：给了 `cut` 就按页复用（每页一次），缺省才按本图自适应（旧行为）。"""
    return adaptive_cut(arr) if cut is None else cut


def _ink_spans(dark: np.ndarray) -> tuple[np.ndarray, np.ndarray]:
    """每行 first/last 墨迹列。空行按旧实现的约定得到 (0, width-1)。"""
    width = dark.shape[1]
    first = np.argmax(dark, axis=1)
    last = width - 1 - np.argmax(dark[:, ::-1], axis=1)
    return first, last


def ink_extents(arr: np.ndarray, *, cut: float | None = None) -> list[int]:
    """每行墨迹跨度（last - first + 1）的列表，下标就是行号；`cut` 给了就复用（每页一次），缺省自算。"""
    if cut is None:
        cut = adaptive_cut(arr)
    first, last = _ink_spans(arr < cut)
    return (last - first + 1).tolist()


def line_runs(
    arr: np.ndarray,
    frac: float = 0.60,
    max_thickness: int | None = None,
    *,
    cut: float | None = None,
) -> list[LineRun]:
    """页面上所有横向墨线（五线谱线与 TAB 线混在一起，按 y 升序）；`cut` 给了就复用（每页一次）。

    覆盖率用"墨迹像素 / 该行墨迹跨度"，短末行也能算进来；厚度按"中位线距的倍数"过滤，
    多小节休止条、黑边、播放器进度条都会被丢掉。"""
    if cut is None:
        cut = adaptive_cut(arr)
    dark = arr < cut
    height, width = dark.shape
    counts = dark.sum(axis=1)

    first, last = _ink_spans(dark)
    extents = np.where(counts > 0, last - first + 1, 0)
    coverage = np.divide(counts, extents, out=np.zeros(height), where=extents > 0)

    min_extent = max(20, int(width * 0.10))
    line_rows = (counts > 0) & (extents >= min_extent) & (coverage > frac)

    rows: list[list[int]] = []
    for row in np.flatnonzero(line_rows):
        row = int(row)
        if rows and row - rows[-1][-1] <= _ROW_MERGE_GAP:
            rows[-1].append(row)
        else:
            rows.append([row])
    if not rows:
        return []
    centers = [float(np.mean(run)) for run in rows]
    gaps = np.diff(centers) if len(centers) > 1 else np.array([60.0])
    limit = max_thickness or max(6, int(round(2.5 * float(np.percentile(gaps, 25)))))
    runs: list[LineRun] = []
    for center, run in zip(centers, rows):
        if len(run) > limit:
            continue
        runs.append(
            LineRun(
                center=center,
                top=run[0],
                bottom=run[-1],
                extent=int(extents[int(round(center))]),
            )
        )
    return runs


@dataclass(frozen=True)
class PageFacts:
    """定位阶段已算过的整页像素事实：画像/后续判据只读复用，不再重算整页扫描。"""

    arr: np.ndarray
    cut: float
    dark: np.ndarray
    runs: list[LineRun]
    extents: list[int]
    color: float


def uniform_spacing(runs: list[LineRun], start: int, count: int, tol: float) -> float | None:
    """`runs[start:start+count]` 是否等距；是则返回线距（中位数），否则 None。

    五线谱与 TAB 带共用：两边只差"组内线数"与"等距容差"，几何判据完全相同。
    """
    if start + count > len(runs):
        return None
    centers = [runs[start + offset].row for offset in range(count)]
    gaps = [centers[offset + 1] - centers[offset] for offset in range(count - 1)]
    median = float(np.median(gaps))
    if median <= 0:
        return None
    if all(abs(gap - median) <= tol * median for gap in gaps):
        return median
    return None


def color_ratio(image: Any, detection: np.ndarray) -> float:
    """彩色覆盖比例：被 `detection_gray` 当白底、但原图不是纯白的像素占比。"""
    gray = np.asarray(image.convert("L"))
    return float(((detection == 255) & (gray != 255)).mean())


def page_facts(image: Any, arr: np.ndarray, cut: float) -> PageFacts:
    """从定位阶段已算好的检测灰度与行分割阈值提取整页事实（每页一次）。"""
    return PageFacts(
        arr=arr,
        cut=cut,
        dark=arr < cut,
        runs=line_runs(arr, cut=cut),
        extents=ink_extents(arr, cut=cut),
        color=color_ratio(image, arr),
    )
