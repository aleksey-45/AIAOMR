"""class-5 截图滚动拼页：图像级 offset 估计（行投影候选 + 2D 模板校验）与安全白缝拼接。

行投影只看行墨量，周期版式下会出现混叠假峰（真实样本 2→3/3→4/6→7/8→9/9→10 的
旧全局最大峰是 ±0.6~0.84 相关，11→12 的 210 也是周期性真峰、并非错误）。这里对每对
相邻帧同时保留行投影 top-K 候选与 2D 小块模板候选，用中央 ROI 的相关性复核并做整数
微调；仍无可靠证据时退回旧 `_pitch_fallback`。

拼页只在**旧行为被证明有缺陷**（旧 seam 切穿墨迹）时才采用新 offsets，否则保持旧的
行投影 offsets 与 seam，保证已冻结语料（花火 v6 / 雨爱）拼页产物逐字节不变。
"""

from __future__ import annotations

from collections.abc import Sequence
from pathlib import Path

import cv2
import numpy as np
from PIL import Image

_PAGE_DIR = "class5-pages"
_PAGE_NAME = "page01.png"
_MIN_OVERLAP = 0.25
_MIN_SCORE = 0.60
_DARK = 120
_LINE_DARK = 180
_X_MARGIN = 0.11
#: 行投影 top-K 候选（峰间距 < 该值合并）。
_ROW_TOP_K = 6
_ROW_PEAK_GAP = 12
#: 候选 shift 的最小可用重叠（行）与 2D 匹配带高。
_MIN_VALID_OVERLAP = 32
_MATCH_BAND = 160
_MIN_MATCH_SCORE = 0.80
#: 2D 边缘候选：小重叠时必须用帧底/帧顶的窄带去找。
_EDGE_BANDS = (24, 32, 48, 64, 96)
_EDGE_OFFSETS = (0, 8, 16)
_EDGE_SEARCH = 440
_EDGE_MIN_SCORE = 0.87
_EDGE_CLUSTER_TOL = 8
#: 旧 seam 切穿墨迹的判定阈值与安全白缝搜索半径。
_SEAM_CUT_DARK = 4
_SEAM_SEARCH = 160


def _load_gray(path: str) -> np.ndarray:
    return np.asarray(Image.open(path).convert("L"), dtype=np.uint8)


def _profile_of(gray: np.ndarray) -> np.ndarray:
    width = gray.shape[1]
    left = int(width * _X_MARGIN)
    right = int(width * (1.0 - _X_MARGIN))
    return (gray[:, left:right] < _DARK).sum(axis=1).astype(np.float64)


def _profile(path: str) -> np.ndarray:
    """中央区域的墨迹行投影（保留给旧调用/测试；内部批量时用 `_profile_of`）。"""
    return _profile_of(_load_gray(path))


def _row_candidates(previous: np.ndarray, current: np.ndarray,
                    top_k: int = _ROW_TOP_K) -> list[tuple[float, int]]:
    """行投影归一化相关的 top-K 局部峰（峰间距至少 `_ROW_PEAK_GAP`）。"""
    height = len(previous)
    scored: list[tuple[float, int]] = []
    for shift in range(-height + 1, height):
        if shift >= 0:
            left, right = previous[shift:], current[: len(previous) - shift]
        else:
            left, right = previous[: height + shift], current[-shift:]
        overlap = min(len(left), len(right))
        if overlap < _MIN_OVERLAP * height:
            continue
        left, right = left[:overlap], right[:overlap]
        if left.std() == 0 or right.std() == 0:
            continue
        scored.append((float(np.corrcoef(left, right)[0, 1]), int(shift)))
    scored.sort(reverse=True)
    picked: list[tuple[float, int]] = []
    for score, shift in scored:
        if len(picked) >= top_k:
            break
        if all(abs(shift - other) > _ROW_PEAK_GAP for _score, other in picked):
            picked.append((score, shift))
    return picked


def _shift_between(previous: np.ndarray, current: np.ndarray) -> tuple[float, int]:
    """旧接口：行投影全局最大相关峰（保留给兼容/回退）。"""
    candidates = _row_candidates(previous, current, top_k=1)
    if not candidates:
        return 0.0, 0
    score, shift = candidates[0]
    return float(score), int(shift)


def _overlap_ncc(prev: np.ndarray, cur: np.ndarray, shift: int,
                 step: int = 1) -> float:
    """候选 shift 下的全重叠区归一化相关（只比中央内容列）。"""
    height, width = prev.shape
    overlap = height - shift
    if overlap < _MIN_VALID_OVERLAP:
        return -1.0
    left, right = int(width * _X_MARGIN), int(width * (1.0 - _X_MARGIN))
    left_part = prev[shift:shift + overlap, left:right]
    right_part = cur[:overlap, left:right]
    if step > 1:
        left_part = left_part[::step, ::step]
        right_part = right_part[::step, ::step]
    a = left_part.astype(np.float32).ravel()
    b = right_part.astype(np.float32).ravel()
    a -= a.mean()
    b -= b.mean()
    denom = float(np.sqrt((a * a).sum()) * np.sqrt((b * b).sum()))
    return float((a * b).sum() / denom) if denom else 0.0


def _refine_shift(prev: np.ndarray, cur: np.ndarray, shift: int,
                  radius: int = 16) -> tuple[int, float]:
    """在 ±radius 内用全重叠区相关做整数微调，返回 (最优 shift, 分数)。"""
    height = prev.shape[0]
    candidates = range(max(1, shift - radius), min(height - _MIN_VALID_OVERLAP, shift + radius + 1))
    best_shift, best_score = shift, -1.0
    for candidate in candidates:
        score = _overlap_ncc(prev, cur, candidate, step=2)
        if score > best_score:
            best_shift, best_score = candidate, score
    for candidate in range(best_shift - 2, best_shift + 3):
        if candidate < 1 or candidate > height - _MIN_VALID_OVERLAP:
            continue
        score = _overlap_ncc(prev, cur, candidate)
        if score > best_score:
            best_shift, best_score = candidate, score
    return best_shift, best_score


def _edge_candidates(prev: np.ndarray, cur: np.ndarray) -> list[dict]:
    """小重叠专用：帧底窄带 → cur 顶部大范围搜索（双向），按 shift 聚类。"""
    height, width = prev.shape
    left, right = int(width * _X_MARGIN), int(width * (1.0 - _X_MARGIN))
    hits: list[dict] = []
    for band in _EDGE_BANDS:
        for offset in _EDGE_OFFSETS:
            if band + offset >= height or height < band + offset + 1:
                continue
            shift = height - band - offset
            if shift <= 0:
                continue
            template = prev[shift:shift + band, left:right]
            search = cur[: min(height, _EDGE_SEARCH), left:right]
            if search.shape[0] <= band:
                continue
            response = cv2.matchTemplate(search, template, cv2.TM_CCOEFF_NORMED)
            _min_v, max_v, _min_loc, max_loc = cv2.minMaxLoc(response)
            hits.append({"shift": int(shift - max_loc[1]), "score": float(max_v)})
            top = cur[offset:offset + band, left:right]
            y0 = max(0, height - band - _EDGE_SEARCH)
            bottom = prev[y0:, left:right]
            if bottom.shape[0] <= band:
                continue
            response = cv2.matchTemplate(bottom, top, cv2.TM_CCOEFF_NORMED)
            _min_v, max_v, _min_loc, max_loc = cv2.minMaxLoc(response)
            hits.append({"shift": int(y0 + max_loc[1] - offset), "score": float(max_v)})
    strong = [hit for hit in hits if hit["score"] >= _EDGE_MIN_SCORE]
    strong.sort(key=lambda item: item["shift"])
    clusters: list[dict] = []
    for hit in strong:
        if clusters and abs(hit["shift"] - clusters[-1]["mean"]) <= _EDGE_CLUSTER_TOL:
            cluster = clusters[-1]
            cluster["shifts"].append(hit["shift"])
            cluster["scores"].append(hit["score"])
            cluster["mean"] = float(np.mean(cluster["shifts"]))
        else:
            clusters.append({"mean": float(hit["shift"]), "shifts": [hit["shift"]],
                             "scores": [hit["score"]]})
    return [{"shift": int(round(np.mean(cluster["shifts"]))),
             "support": len(cluster["shifts"]),
             "score": max(cluster["scores"])} for cluster in clusters]


def _pair_shift(prev: np.ndarray, cur: np.ndarray,
                prev_profile: np.ndarray, cur_profile: np.ndarray) -> dict:
    """一对相邻帧：返回行投影旧结果与 2D 校验后的最佳 shift。"""
    row_best = _shift_between(prev_profile, cur_profile)
    candidates: dict[int, float] = {}
    for score, shift in _row_candidates(prev_profile, cur_profile):
        if shift > 0:
            candidates.setdefault(shift, score)
    for hit in _edge_candidates(prev, cur):
        candidates.setdefault(hit["shift"], hit["score"])
    best: tuple[int, float] | None = None
    for shift in candidates:
        refined, score = _refine_shift(prev, cur, shift, radius=12)
        if score >= _MIN_MATCH_SCORE and (best is None or score > best[1]):
            best = (refined, score)
    return {"row": row_best, "validated": best}


def _legacy_offsets(row_shifts: Sequence[tuple[float, int]],
                    frame_paths: Sequence[str]) -> list[int] | None:
    """旧行为：行投影峰 ≥0.85 直接用，否则 `_pitch_fallback`；任一步失败返回 None。"""
    cumulative = [0]
    for index, (score, shift) in enumerate(row_shifts):
        if score < 0.85 or shift == 0:
            fallback = _pitch_fallback(str(frame_paths[index]),
                                       str(frame_paths[index + 1]))
            if fallback is None:
                return None
            shift = fallback
        if abs(shift) < 10:
            return None
        cumulative.append(cumulative[-1] + int(shift))
    return cumulative


def _dark_rows(gray: np.ndarray, x0: int, x1: int) -> np.ndarray:
    return (gray[:, x0:x1] < _DARK).sum(axis=1)


def _legacy_seam_ok(offsets: Sequence[int], dark_rows: Sequence[np.ndarray]) -> bool:
    """旧 seam 是否切穿墨迹：任一 seam 落点在两侧帧上都有墨则判缺陷。"""
    base = min(offsets)
    tops = [int(offset - base) for offset in offsets]
    heights = [len(rows) for rows in dark_rows]
    for index in range(len(offsets) - 1):
        start = max(tops[index], tops[index + 1])
        end = min(tops[index] + heights[index], tops[index + 1] + heights[index + 1])
        if end <= start + 1:
            continue
        middle = (start + end) // 2
        seam = min(range(start + 1, end),
                   key=lambda row: (int(dark_rows[index][row - tops[index]])
                                    + int(dark_rows[index + 1][row - tops[index + 1]])
                                    + abs(row - middle) * 0.01))
        cut = (int(dark_rows[index][seam - tops[index]])
               + int(dark_rows[index + 1][seam - tops[index + 1]]))
        if cut > _SEAM_CUT_DARK:
            return False
    return True


def _system_tops(path: str) -> list[int]:
    """图像级谱线组顶行：横向长暗线聚类，按系统间距取每簇首行。"""
    gray = _load_gray(path).astype(np.float32)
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
    """相邻帧滚动量 → 累计偏移；不可靠时返回 None，退回旧拼页。

    先按旧算法得到 legacy offsets；再求 2D 校验后的 offsets。旧拼接没有切穿墨迹的
    缺陷时保留 legacy（已冻结语料逐字节不变），有缺陷才用校验版；校验版缺项用
    legacy/`_pitch_fallback` 补。
    """
    paths = [str(path) for path in frame_paths]
    grays = [_load_gray(path) for path in paths]
    profiles = [_profile_of(gray) for gray in grays]
    row_shifts = [_shift_between(profiles[index], profiles[index + 1])
                  for index in range(len(grays) - 1)]
    legacy = _legacy_offsets(row_shifts, paths)
    if len(paths) < 5:  # 旧 4 帧及以下走系统带拼页，offsets 只做形状校验
        return legacy
    x0, x1 = _page_columns(paths[0])
    dark_rows = [_dark_rows(gray, x0, x1) for gray in grays]
    if legacy is not None and _legacy_seam_ok(legacy, dark_rows):
        return legacy
    pairs = [_pair_shift(grays[index], grays[index + 1],
                         profiles[index], profiles[index + 1])
             for index in range(len(grays) - 1)]
    if legacy is None:
        validated = [pair["validated"] for pair in pairs]
        if any(item is None for item in validated) or not validated:
            return None
        shifts = [int(item[0]) for item in validated]
        return [0] + list(np.cumsum(shifts))
    shifts: list[int] = []
    for index, pair in enumerate(pairs):
        if pair["validated"] is not None:
            shifts.append(int(pair["validated"][0]))
            continue
        shift = legacy[index + 1] - legacy[index]
        if pair["row"][0] < 0.85:
            fallback = _pitch_fallback(paths[index], paths[index + 1])
            if fallback is not None:
                shift = fallback
        shifts.append(int(shift))
    if any(abs(shift) < 10 for shift in shifts):
        return None
    cumulative = [0]
    for shift in shifts:
        cumulative.append(cumulative[-1] + shift)
    return cumulative


def _page_columns(path: str) -> tuple[int, int]:
    gray = _load_gray(path).astype(np.float32)
    column = gray.mean(axis=0)
    page = np.flatnonzero(column > 80)
    if page.size == 0:
        return 0, gray.shape[1]
    return int(page[0]), int(page[-1]) + 1


def _choose_seam(index: int, tops: Sequence[int], dark_rows: Sequence[np.ndarray],
                 start: int, end: int, middle: int) -> int:
    """旧 seam 切穿墨迹时改为附近两侧全白行；找不到就保持旧行为。"""
    if end <= start + 1:  # 两帧无重叠：保持旧行为，直接按边界切
        return middle
    old = min(range(start + 1, end),
              key=lambda row: (int(dark_rows[index][row - tops[index]])
                               + int(dark_rows[index + 1][row - tops[index + 1]])
                               + abs(row - middle) * 0.01))
    cut = (int(dark_rows[index][old - tops[index]])
           + int(dark_rows[index + 1][old - tops[index + 1]]))
    if cut <= _SEAM_CUT_DARK:
        return old
    span = range(max(start + 1, old - _SEAM_SEARCH), min(end, old + _SEAM_SEARCH))
    white = [row for row in span
             if int(dark_rows[index][row - tops[index]]) == 0
             and int(dark_rows[index + 1][row - tops[index + 1]]) == 0]
    return min(white, key=lambda row: abs(row - middle)) if white else old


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
    dark_rows = [_dark_rows(np.asarray(image.crop((x0, 0, x1, image.height))
                                      .convert("L"), dtype=np.uint8), 0, x1 - x0)
                 for image in opened]
    seams: list[int] = []
    try:
        for index in range(len(opened) - 1):
            start = max(tops[index], tops[index + 1])
            end = min(tops[index] + opened[index].height,
                      tops[index + 1] + opened[index + 1].height)
            middle = (start + end) // 2 if end > start else tops[index + 1]
            seams.append(_choose_seam(index, tops, dark_rows, start, end, middle))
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
