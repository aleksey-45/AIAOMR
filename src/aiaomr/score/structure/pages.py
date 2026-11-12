"""页级候选/符号图提取：read 阶段 class-5 接线与 `tools/structure_dump.py` 共用。

只做几何：每页一次灰度/整页 cut，逐系统裁带 → 候选 → 符号图；不调模型、不写 IR、
不改旧决策。class-3 不进入本模块（接线判断在 `cli/stage_read.build_read_relations`）。
"""

from __future__ import annotations

import numpy as np

from ..locate.page import detection_gray
from ..locate.preprocess import adaptive_cut
from .adapters import extract_system_candidates, system_band, tab_inputs
from .graph import (
    MAX_EDGES_PER_SYSTEM,
    MAX_NODES_PER_SYSTEM,
    SymbolGraph,
    build_system_graph,
)

#: class-5 视频尺度上限：超过就不传整页 cut（与 read 链的 video_scale 判据同值）。
VIDEO_SCALE_DEG_MAX = 24.0


def _page_gray(image) -> np.ndarray:
    """页图 → 检测灰度：PIL 走检测灰度（彩色 UI 置白），数组输入直接当灰度。"""
    if hasattr(image, "convert"):
        return detection_gray(image)
    array = np.asarray(image)
    if array.ndim == 3:
        return array[..., 0]
    return array


def extract_page_graphs(
    pageset,
    images: list,
    tab=None,
    *,
    max_nodes: int = MAX_NODES_PER_SYSTEM,
    max_edges: int = MAX_EDGES_PER_SYSTEM,
) -> list[SymbolGraph]:
    """页集 + 页图 → 每系统一张符号图（顺序 = 页序 + 系统序，确定性）。"""
    inputs = tab_inputs(tab)
    graphs: list[SymbolGraph] = []
    for page_index, (page, image) in enumerate(zip(pageset.pages, images)):
        deg = float(page.deg)
        if deg <= 0 or not page.systems:
            continue
        gray = _page_gray(image)
        cut = adaptive_cut(gray) if 0.0 < deg <= VIDEO_SCALE_DEG_MAX else None
        for system in page.systems:
            view = system_band(gray, system, deg)
            if view is None:
                continue
            candidates = extract_system_candidates(view, deg, cut=cut, tab=inputs)
            graphs.append(build_system_graph(
                candidates, system=system.id, page=page_index, deg=deg,
                max_nodes=max_nodes, max_edges=max_edges))
    return graphs
