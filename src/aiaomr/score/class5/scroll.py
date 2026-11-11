"""class-5 截图滚动拼页：只依赖图像行投影估帧间位移，不依赖系统定位/对齐结果。"""

from __future__ import annotations

from collections.abc import Sequence
from pathlib import Path

import numpy as np
from PIL import Image

_PAGE_DIR = "class5-pages"
_PAGE_NAME = "page01.png"
_MIN_OVERLAP = 0.25
_MIN_SCORE = 0.60
_DARK = 120
_LINE_DARK = 180
_X_MARGIN = 0.11


def _profile(path: str) -> np.ndarray:
    """中央区域的墨迹行投影（去掉两侧黑边/UI；只用于纵向相关）。"""
    gray = np.asarray(Image.open(path).convert("L"), dtype=np.float32)
    width = gray.shape[1]
    left = int(width * _X_MARGIN)
    right = int(width * (1.0 - _X_MARGIN))
    return (gray[:, left:right] < _DARK).sum(axis=1).astype(np.float64)


def _shift_between(previous: np.ndarray, current: np.ndarray) -> tuple[float, int]:
    """前帧行投影与后帧行投影的归一化相关：返回 (得分, d)，a[y+d] 对齐 b[y]。"""
    height = len(previous)
    best_score, best_shift = -1.0, 0
    for shift in range(-height + 1, height):
        if shift >= 0:
            left = previous[shift:]
            right = current[: len(left)]
        else:
            right = current[-shift:]
            left = previous[: len(right)]
        overlap = min(len(left), len(right))
        if overlap < _MIN_OVERLAP * height:
            continue
        left = left[:overlap]
        right = right[:overlap]
        if left.std() == 0 or right.std() == 0:
            continue
        score = float(np.corrcoef(left, right)[0, 1])
        if score > best_score:
            best_score, best_shift = score, shift
    return best_score, best_shift


def _system_tops(path: str) -> list[int]:
    """图像级谱线组顶行：横向长暗线聚类，按系统间距取每簇首行。"""
    gray = np.asarray(Image.open(path).convert("L"), dtype=np.float32)
    height, width = gray.shape
    central = gray[:, int(width * _X_MARGIN):int(width * (1 - _X_MARGIN))]
    rows = np.flatnonzero((central < _LINE_DARK).mean(axis=1) > 0.7)
    if rows.size == 0:
        return []
    groups: list[list[int]] = [[int(rows[0])]]
    for row in rows[1:]:
        if row - groups[-1][-1] <= 3:
            groups[-1].append(int(row))
        else:
            groups.append([int(row)])
    lines = [int(np.mean(group)) for group in groups]
    systems = [lines[0]]
    for line in lines[1:]:
        if line - systems[-1] > 30:
            systems.append(line)
    return systems


def _pitch_fallback(previous: str, current: str) -> int | None:
    """无重叠内容时，用帧内系统间距把后帧首系统接在前帧末系统之后。"""
    before = _system_tops(previous)
    after = _system_tops(current)
    if len(before) < 2 or not after:
        return None
    pitch = int(np.median(np.diff(before)))
    return int(before[-1] + pitch - after[0])


def estimate_offsets(frame_paths: Sequence[str]) -> list[int] | None:
    """相邻帧滚动量 → 累计偏移；不可靠（无滚动/相关低）时返回 None，退回旧拼页。"""
    profiles = [_profile(str(path)) for path in frame_paths]
    cumulative = [0]
    for previous, current, previous_path, current_path in zip(
            profiles, profiles[1:], frame_paths, frame_paths[1:]):
        score, shift = _shift_between(previous, current)
        if score < 0.85 or shift == 0:
            fallback = _pitch_fallback(str(previous_path), str(current_path))
            if fallback is None:
                return None
            shift = fallback
        if abs(shift) < 10:
            return None
        cumulative.append(cumulative[-1] + shift)
    return cumulative


def _page_columns(path: str) -> tuple[int, int]:
    gray = np.asarray(Image.open(path).convert("L"), dtype=np.float32)
    column = gray.mean(axis=0)
    page = np.flatnonzero(column > 80)
    if page.size == 0:
        return 0, gray.shape[1]
    return int(page[0]), int(page[-1]) + 1


def stitch_scroll(frame_paths: Sequence[str], offsets: Sequence[int],
                  out_dir: Path) -> tuple[Path, int, int]:
    """按累计偏移做单源拼页：相邻帧在重叠区内选白缝硬切，避免双影/重影。"""
    frames = [str(path) for path in frame_paths]
    opened = [Image.open(path).convert("RGB") for path in frames]
    x0, x1 = _page_columns(frames[0])
    base = min(offsets)
    tops = [int(offset - base) for offset in offsets]
    height = max(top + image.height for top, image in zip(tops, opened))
    width = x1 - x0
    canvas = Image.new("RGB", (width, height), (255, 255, 255))
    dark_rows = [
        (np.asarray(image.crop((x0, 0, x1, image.height)).convert("L")) < _DARK).sum(axis=1)
        for image in opened
    ]
    seams: list[int] = []
    try:
        for index in range(len(opened) - 1):
            start = max(tops[index], tops[index + 1])
            end = min(tops[index] + opened[index].height,
                      tops[index + 1] + opened[index + 1].height)
            middle = (start + end) // 2 if end > start else tops[index + 1]
            best = middle
            if end > start + 1:
                best = min(
                    range(start + 1, end),
                    key=lambda row: (
                        int(dark_rows[index][row - tops[index]])
                        + int(dark_rows[index + 1][row - tops[index + 1]])
                        + abs(row - middle) * 0.01,
                    ),
                )
            seams.append(best)
        cuts = [tops[0], *seams, height]
        for index, image in enumerate(opened):
            top = max(tops[index], cuts[index])
            bottom = min(tops[index] + image.height, cuts[index + 1])
            if bottom <= top:
                continue
            piece = image.crop((x0, top - tops[index], x1, bottom - tops[index]))
            canvas.paste(piece, (0, top))
            piece.close()
    finally:
        for image in opened:
            image.close()
    array = np.asarray(canvas, dtype=np.uint8)
    gray = np.asarray(canvas.convert("L"), dtype=np.uint8)
    canvas.close()
    rows = np.flatnonzero((gray < _DARK).sum(axis=1) > 2)
    if rows.size:
        top = max(0, int(rows[0]) - 20)
        bottom = min(height, int(rows[-1]) + 21)
        array = array[top:bottom]
        height = bottom - top
    page_path = Path(out_dir) / _PAGE_DIR / _PAGE_NAME
    page_path.parent.mkdir(parents=True, exist_ok=True)
    Image.fromarray(array).save(page_path.with_name(page_path.name + ".tmp"), format="PNG")
    page_path.with_name(page_path.name + ".tmp").replace(page_path)
    return page_path, width, height
