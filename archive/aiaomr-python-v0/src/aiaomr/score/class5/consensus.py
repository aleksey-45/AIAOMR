"""class-5 多帧一致性拼页（P2）：跨帧行投影匹配 + 逐像素中值，抑制压缩噪声与移动水印。

固定屏幕上的水印/叠字（播放器水印、弹幕、UI 条）在对齐到谱面坐标后会随帧移动：同一页位置
在不同帧里被不同帧的水印盖住，多帧中值把它当离群值压掉，顺带压低视频压缩噪声。对齐只用机械量：
每帧灰度图的行墨量投影做一维互相关求竖直位移，再用列墨量投影确认横向结构一致（防止“版式相同
但内容不同”的系统被当成同一系统）。对不上、越界、覆盖不足一律回退来源帧像素，产物几何与旧拼页
完全一致；只用于 class-5，失败由调用方回退旧拼页。
"""

from __future__ import annotations

from collections.abc import Mapping, Sequence

import numpy as np
from PIL import Image

from .align import PageAssembly

#: 纸色归一化的淡墨余量（待标定）：半透明水印/浅灰叠字比这更浅，几乎不计入墨量。
_FAINT_MARGIN = 0.25
#: 行墨量投影的平滑窗口（px，待标定）：抹掉压缩噪声造成的单行抖动。
_PROFILE_SMOOTH = 3
#: 带模板与候选帧行投影的归一化互相关下限（待标定）。
DEFAULT_MIN_SCORE = 0.90
#: 带模板与候选帧列墨量投影的相关系数下限（待标定）：横向结构不同即判不同系统。
DEFAULT_MIN_AGREEMENT = 0.85
#: 每带参与中值的帧数下限（待标定）：只有来源帧一帧覆盖时直接回退。
DEFAULT_MIN_SAMPLES = 2


def frame_shift(profile_a: Sequence[float], profile_b: Sequence[float],
                *, min_overlap: float = 0.5) -> tuple[int, float]:
    """一维投影互相关：`profile_a[y]` 对齐 `profile_b[y + shift]`，返回 (shift, 归一化峰值)。

    `min_overlap` 是较短投影至少要重合的比例（1.0 = 整段带模板必须落在候选帧里）；
    相关系数按重合段去均值算（Pearson），对整体亮度/墨量差异不敏感。完全对不上时返回 (0, 0.0)。
    """
    a = np.asarray(profile_a, dtype=np.float64)
    b = np.asarray(profile_b, dtype=np.float64)
    if a.size == 0 or b.size == 0:
        return 0, 0.0
    if min_overlap >= 1.0 and a.size <= b.size:
        return _full_overlap_shift(a, b)
    need = max(1, int(round(float(min_overlap) * min(a.size, b.size))))
    best_shift, best_score = 0, 0.0
    for shift in range(-(a.size - 1), b.size):
        start = max(0, -shift)
        stop = min(a.size, b.size - shift)
        if stop - start < need:
            continue
        left = a[start:stop]
        right = b[start + shift:stop + shift]
        left = left - left.mean()
        right = right - right.mean()
        energy = float(left @ left) * float(right @ right)
        if energy <= 0.0:
            continue
        score = float(left @ right) / energy ** 0.5
        if score > best_score:
            best_shift, best_score = shift, score
    return int(best_shift), float(best_score)


def _full_overlap_shift(a: np.ndarray, b: np.ndarray) -> tuple[int, float]:
    """整段模板在候选帧内滑动（一致性拼页的主路径）：窗口均值用前缀和算。"""
    span = a.size
    centered_a = a - a.mean()
    energy_a = float(centered_a @ centered_a)
    if energy_a <= 0.0:
        return 0, 0.0
    prefix = np.concatenate(([0.0], np.cumsum(b)))
    best_shift, best_score = 0, 0.0
    for shift in range(0, b.size - span + 1):
        window = b[shift:shift + span]
        centered = window - (prefix[shift + span] - prefix[shift]) / span
        energy = energy_a * float(centered @ centered)
        if energy <= 0.0:
            continue
        score = float(centered_a @ centered) / energy ** 0.5
        if score > best_score:
            best_shift, best_score = shift, score
    return int(best_shift), float(best_score)


def _ink_weights(gray: np.ndarray) -> np.ndarray:
    """像素墨量：纸色归一化后的相对对比度减去淡墨余量（半透明水印贡献很小）。"""
    values = np.asarray(gray, dtype=np.float32)
    paper = float(np.percentile(values, 90))
    if paper <= 1.0:
        return np.zeros_like(values)
    return np.clip((paper - values) / paper - _FAINT_MARGIN, 0.0, None)


def _row_profile(gray: np.ndarray) -> np.ndarray:
    """行墨量投影（平滑后），给一维互相关求竖直位移。"""
    profile = _ink_weights(gray).sum(axis=1, dtype=np.float64)
    if _PROFILE_SMOOTH <= 1:
        return profile
    return np.convolve(profile, np.ones(_PROFILE_SMOOTH) / _PROFILE_SMOOTH, mode="same")


def _column_profile(gray: np.ndarray) -> np.ndarray:
    """列墨量投影（去均值），横向结构校验用；屏固定水印只改 y、不改 x，所以列结构跨帧可辨。"""
    profile = _ink_weights(gray).sum(axis=0, dtype=np.float64)
    return profile - profile.mean()


def _column_agreement(template: np.ndarray, gray_window: np.ndarray) -> float:
    """模板带与候选帧窗口的列投影相关系数：同一系统接近 1，不同系统明显更低。"""
    columns = _column_profile(gray_window)
    energy = float(template @ template) * float(columns @ columns)
    if energy <= 0.0:
        return 0.0
    return float(template @ columns) / energy ** 0.5


def _open_frame(path: str) -> Image.Image:
    return Image.open(path).convert("RGB")


def _load_frames(frame_paths: Sequence[str],
                 images: Mapping[int, Image.Image] | None
                 ) -> tuple[list[np.ndarray], list[np.ndarray], list[Image.Image]]:
    """帧图 → (RGB 数组, 灰度数组, 需要关闭的图像)；`images` 是调用方已打开的 1 基帧图。"""
    provided = images or {}
    rgb: list[np.ndarray] = []
    gray: list[np.ndarray] = []
    opened: list[Image.Image] = []
    for index, path in enumerate(frame_paths, start=1):
        image = provided.get(index)
        if image is None:
            image = _open_frame(path)
            opened.append(image)
        rgb.append(np.asarray(image.convert("RGB")))
        gray.append(np.asarray(image.convert("L")))
    return rgb, gray, opened


def _page_shape(frames: Sequence[np.ndarray], bands: Sequence[dict],
                page_size: tuple[int, int] | None) -> tuple[int, int]:
    """拼页尺寸：优先用调用方给的尺寸；否则宽度取最宽帧、高度取末带下沿 + 页首白缝。"""
    if page_size is not None:
        return int(page_size[0]), int(page_size[1])
    width = max(int(frame.shape[1]) for frame in frames)
    height = int(bands[-1]["y"][1]) + int(bands[0]["y"][0])
    return width, height


def _consensus_band(page: np.ndarray, band, meta: dict,
                    rgb: list[np.ndarray], gray: list[np.ndarray],
                    profiles: list[np.ndarray], *, min_score: float,
                    min_agreement: float, min_samples: int) -> dict:
    """一个系统带：以来源帧该带行投影为模板找各帧位移，覆盖够就取 RGB 中值。"""
    src = int(band.source_frame) - 1
    if int(meta["source_frame"]) != int(band.source_frame):
        raise ValueError("拼页落点与装配系统带的来源帧不一致")
    y0, y1 = (int(value) for value in meta["y"])
    top, bottom = (int(value) for value in meta["source_y"])
    height = bottom - top
    if not 0 <= src < len(rgb):
        raise ValueError(f"来源帧序号越界：{band.source_frame}")
    if height <= 0 or y1 - y0 != height or y0 < 0 or y1 > page.shape[0]:
        raise ValueError("拼页落点越界")
    source = rgb[src][top:bottom]
    width = source.shape[1]
    template = profiles[src][top:bottom]
    template_columns = _column_profile(gray[src][top:bottom])
    samples = [source]
    best_score = best_agreement = 0.0
    if float(template @ template) > 0.0:
        for index in range(len(rgb)):
            if index == src or rgb[index].shape[1] != width:
                continue
            limit = rgb[index].shape[0] - height
            if limit < 0:
                continue
            shift, score = frame_shift(template, profiles[index], min_overlap=1.0)
            if score < min_score or shift < 0 or shift > limit:
                continue
            agreement = _column_agreement(template_columns,
                                          gray[index][shift:shift + height])
            if agreement < min_agreement:
                continue
            samples.append(rgb[index][shift:shift + height])
            best_score = max(best_score, score)
            best_agreement = max(best_agreement, agreement)
    if len(samples) >= min_samples:
        merged = np.rint(np.median(np.stack(samples, axis=0), axis=0)).astype(np.uint8)
        fallback = False
    else:
        merged = source
        fallback = True
    page[y0:y1, :merged.shape[1]] = merged
    return {"pageY": [y0, y1], "sourceFrame": int(band.source_frame),
            "samples": len(samples), "score": round(best_score, 4),
            "agreement": round(best_agreement, 4), "fallback": fallback}


def build_consensus(assembly: PageAssembly, frame_paths: Sequence[str],
                    page_bands: Sequence[dict], *,
                    min_score: float = DEFAULT_MIN_SCORE,
                    min_agreement: float = DEFAULT_MIN_AGREEMENT,
                    min_samples: int = DEFAULT_MIN_SAMPLES,
                    images: Mapping[int, Image.Image] | None = None,
                    page_size: tuple[int, int] | None = None
                    ) -> tuple[np.ndarray, dict]:
    """按拼页落点逐带做多帧一致性，返回 (RGB 页数组, stats)。

    `page_bands` 是 `stitch_pages` 的逐带落点（`y`/`source_y`/`source_frame`）；`images` 可传
    调用方已打开的 1 基帧图以免重复解码。对不上/越界/样本不足的带回退来源帧像素（与旧拼页逐
    像素相同），stats 记录每带样本数与分数；产物几何与旧拼页一致。
    """
    bands = list(page_bands)
    systems = list(assembly.bands)
    frames = [str(path) for path in frame_paths]
    if len(bands) != len(systems):
        raise ValueError("装配系统带数量与拼页落点数量不一致")
    if not bands or not frames:
        raise ValueError("没有系统带或帧图，无法做多帧一致性")
    rgb, gray, opened = _load_frames(frames, images)
    try:
        width, height = _page_shape(rgb, bands, page_size)
        page = np.full((height, width, 3), 255, dtype=np.uint8)
        profiles = [_row_profile(item) for item in gray]
        band_stats = [
            _consensus_band(page, band, meta, rgb, gray, profiles,
                            min_score=min_score, min_agreement=min_agreement,
                            min_samples=min_samples)
            for band, meta in zip(systems, bands)]
    finally:
        for image in opened:
            image.close()
    consensus_bands = sum(1 for item in band_stats if not item["fallback"])
    return page, {
        "used": True,
        "frameCount": len(rgb),
        "bandCount": len(bands),
        "consensusBands": consensus_bands,
        "fallbackBands": len(band_stats) - consensus_bands,
        "minScore": float(min_score),
        "minAgreement": float(min_agreement),
        "minSamples": int(min_samples),
        "bands": band_stats,
    }


__all__ = ["DEFAULT_MIN_AGREEMENT", "DEFAULT_MIN_SAMPLES", "DEFAULT_MIN_SCORE",
           "build_consensus", "frame_shift"]
