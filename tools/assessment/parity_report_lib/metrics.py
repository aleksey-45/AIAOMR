"""逐样本指标：分位数统计、阈值通过率、裁片几何代理量。"""

from __future__ import annotations

import json
from dataclasses import dataclass, field
from itertools import pairwise
from pathlib import Path
from typing import Any

import cv2
import numpy as np


@dataclass
class MetricBag:
    """一组 unit 的逐样本指标。"""

    values: dict[str, list[float]] = field(default_factory=dict)
    cells: int = 0
    systems: int = 0
    pages: int = 0

    def add(self, name: str, value: float | None) -> None:
        if value is None:
            return
        if not np.isfinite(value):
            return
        self.values.setdefault(name, []).append(float(value))


def _stats(values: list[float]) -> dict[str, Any]:
    if not values:
        return {"n": 0}
    arr = np.asarray(values, dtype=float)
    return {
        "n": int(arr.size),
        "p10": round(float(np.percentile(arr, 10)), 4),
        "p50": round(float(np.percentile(arr, 50)), 4),
        "p90": round(float(np.percentile(arr, 90)), 4),
    }


def _load_json(path: Path) -> Any:
    try:
        return json.loads(path.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError):
        return None


def _threshold_pass(value: float, op: str, threshold: Any) -> bool:
    if op == "<=":
        return value <= float(threshold)
    if op == ">=":
        return value >= float(threshold)
    if op == "in":
        low, high = float(threshold[0]), float(threshold[1])
        return low <= value <= high
    raise ValueError(f"unknown op {op}")


def _line_clusters(png: Path, min_coverage: float) -> tuple[list[dict[str, float]], float, float]:
    """返回 (线簇列表, contrast, blur_proxy)。

    线簇：整行墨占比 >= min_coverage 的连续行；thickness=簇行数，coverage=中心行墨占比。
    contrast/blur 从 staff.png 灰度直方图与线行过渡像素估计（成像域代理量）。
    """
    image = cv2.imread(str(png), cv2.IMREAD_GRAYSCALE)
    if image is None or image.size == 0:
        return [], 0.0, 0.0
    # 固定阈值足够：裁片已由 skeleton 给出，墨/纸对比稳定；不用 Otsu 以免把半页白当墨。
    dark = image < 128
    height, width = dark.shape
    if height == 0 or width == 0:
        return [], 0.0, 0.0
    fractions = dark.mean(axis=1)
    rows = np.where(fractions >= min_coverage)[0]
    clusters: list[list[int]] = []
    for row in rows.tolist():
        if clusters and row - clusters[-1][-1] <= 1:
            clusters[-1].append(row)
        else:
            clusters.append([row])
    lines = []
    for cluster in clusters:
        center = cluster[len(cluster) // 2]
        lines.append(
            {
                "thickness_px": float(len(cluster)),
                "coverage": float(fractions[center]),
                "center_px": float(center),
            }
        )
    ink = image[image < 80]
    paper = image[image > 200]
    contrast = 0.0
    if ink.size and paper.size:
        contrast = float(paper.mean() - ink.mean()) / 255.0
    blur = 0.0
    if lines:
        mids = [line["center_px"] for line in lines]
        band = image[np.clip(np.asarray(mids, dtype=int), 0, height - 1), :]
        mid_ratio = ((band > 80) & (band < 200)).mean()
        blur = float(mid_ratio)
    return lines, contrast, blur


def _line_thickness_deg(staff_png: Path, deg: float) -> tuple[list[float], float, float]:
    lines, contrast, blur = _line_clusters(staff_png, 0.85)
    if not lines or deg <= 0:
        return [], contrast, blur
    return [line["thickness_px"] / deg for line in lines], contrast, blur


def _tab_metrics(tab_png: Path, deg: float) -> tuple[list[float], list[float], float, float]:
    lines, contrast, blur = _line_clusters(tab_png, 0.50)
    if not lines:
        return [], [], contrast, blur
    coverages = [line["coverage"] for line in lines]
    spacings_deg: list[float] = []
    centers = [line["center_px"] for line in lines]
    for left, right in zip(centers, centers[1:]):
        if deg > 0:
            spacings_deg.append((right - left) / deg)
    return coverages, spacings_deg, contrast, blur


def _printed_digit_heights(crop_png: Path, staff_top_rel: int, deg: float) -> list[float]:
    """打印号字号代理：谱表上方条带里的小连通块高度 / deg（含误检，取中位）。"""
    if deg <= 0 or staff_top_rel <= 8:
        return []
    image = cv2.imread(str(crop_png), cv2.IMREAD_GRAYSCALE)
    if image is None or image.size == 0:
        return []
    y0 = max(0, int(staff_top_rel - 1.30 * deg))
    y1 = max(y0 + 1, int(staff_top_rel - 1))
    band = image[y0:y1, :]
    if band.size == 0:
        return []
    binary = (band < 128).astype(np.uint8)
    count, _, stats, _ = cv2.connectedComponentsWithStats(binary, connectivity=8)
    heights: list[float] = []
    for index in range(1, count):
        _, _, width, height, area = stats[index]
        if area < 3 or area > 300:
            continue
        if height < 3 or height > 2.4 * deg:
            continue
        if width > 1.8 * deg:
            continue
        heights.append(float(height) / deg)
    return heights
