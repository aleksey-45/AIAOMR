"""骨架字形的基础工具：模板解码/打分、谱带掩码、孔洞特征（L3 locate 内部实现）。

§5.2 的路径锚点与全部固定常量留在 `skeleton.py`（`detectors.md` 按文件名校验），
这里只放纯函数，尺寸/阈值都由调用方传入，所以本模块不 import facade。
"""

from __future__ import annotations

import cv2
import numpy as np

from .tab.glyphs import normalize


def decode(hex_text: str, height: int, width: int) -> np.ndarray:
    """hex 模板 → 归一化画布的 float32 二值掩码。"""
    bits = np.unpackbits(np.frombuffer(bytes.fromhex(hex_text), dtype=np.uint8))
    return (bits.reshape(height, width) > 0.30).astype(np.float32)


def score(piece: np.ndarray, templates: dict[str, np.ndarray]) -> list[tuple[float, str]]:
    """归一化后的模板分 `[(分, 标签)]`，降序。"""
    norm = normalize(piece)
    return sorted(
        ((float(np.dot(norm.ravel(), t.ravel()) / (np.linalg.norm(norm) * np.linalg.norm(t) + 1e-9)), label)
         for label, t in templates.items()),
        reverse=True,
    )


def band(arr, top, bottom, left, right, cut, row_pad, staff_lines=None):
    """一条带（墨迹掩码 0/1）；给了 `staff_lines` 就抹掉这些行 ±`row_pad` px。"""
    y0, y1 = max(0, int(top)), min(arr.shape[0], int(bottom))
    x0, x1 = max(0, int(left)), min(arr.shape[1], int(right))
    mask = (arr[y0:y1, x0:x1] < cut).astype(np.uint8)
    for line in staff_lines or ():
        row = int(round(float(line))) - y0
        for delta in range(-row_pad, row_pad + 1):
            if 0 <= row + delta < mask.shape[0]:
                mask[row + delta, :] = 0
    return mask, y0, x0


def runs(mask: np.ndarray, min_width: int = 2) -> list[tuple[int, int]]:
    cols = (mask.sum(axis=0) > 0).astype(np.uint8)
    found, start = [], None
    for column, value in enumerate(cols):
        if value and start is None:
            start = column
        elif not value and start is not None:
            found.append((start, column - 1))
            start = None
    if start is not None:
        found.append((start, len(cols) - 1))
    return [run for run in found if run[1] - run[0] + 1 >= min_width]


def trim(sub: np.ndarray) -> np.ndarray | None:
    rows = np.flatnonzero(sub.any(axis=1))
    return None if rows.size == 0 else sub[rows[0]: rows[-1] + 1]


def holes(mask: np.ndarray) -> int:
    _contours, hierarchy = cv2.findContours(
        (mask > 0).astype(np.uint8), cv2.RETR_CCOMP, cv2.CHAIN_APPROX_SIMPLE)
    return 0 if hierarchy is None else int(sum(1 for row in hierarchy[0] if row[3] >= 0))


def hole_centroid(mask: np.ndarray) -> float | None:
    """最大内孔的纵向重心（0=顶、1=底）；没有孔返回 None。"""
    contours, hierarchy = cv2.findContours(
        (mask > 0).astype(np.uint8), cv2.RETR_CCOMP, cv2.CHAIN_APPROX_SIMPLE
    )
    if hierarchy is None:
        return None
    best: np.ndarray | None = None
    for index, row in enumerate(hierarchy[0]):
        if row[3] < 0:
            continue
        filled = np.zeros_like(mask)
        cv2.drawContours(filled, contours, index, 1, -1)
        if best is None or filled.sum() > best.sum():
            best = filled
    if best is None or best.sum() == 0:
        return None
    return float(np.nonzero(best)[0].mean()) / float(mask.shape[0])


def digit(piece: np.ndarray, templates: dict[str, np.ndarray], accept: float) -> str | None:
    scores = score(piece, templates)
    return scores[0][1] if scores and scores[0][0] >= accept else None
