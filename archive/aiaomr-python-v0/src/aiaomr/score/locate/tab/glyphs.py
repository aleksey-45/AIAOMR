"""TAB 数字字形的切分、归一化与自举字形库（R-14）。

**为什么要自举。** 产品不能依赖外部字体文件（R-12/R-13 的红线），而同一首谱里字体、字号完全一致，
所以"第一次真实读数"给出的 digit 字符串就是天然的弱标签：同形字形聚在一起，用 kNN 投票固化成一个
小字形库。之后它既能给 A8 提供"字形模板标签"，也能反过来抓模型读错的品数（见 `verify/digit_check.py`）。

**闷音 X 和数字一样。** TAB 里闷音/哑音写成 `X`，它和品数数字走**同一条分类链**：同样扫描成块、同样切字形、
同样进库、同样 kNN 投票/abstain、A8 同样按"标签相等"对账；种子也可以来自模型 digit 的 `"X"`。
唯一不同的是**下游语义**：`value_of_digits` 对 X 返回 `None`（它不是品数，不参与音高计算），
`BlockValue.mute` 只做标记，交给后续闷音/技巧规则处理；读音层先按"任意时长的普通音"处理，
五线谱上的闷音符头 X 暂不处理（当前无样本）。

纯几何：无模型、无文件 IO；输入是灰度数组与 `DigitBlock`，输出是字形掩码与标签。
"""

from __future__ import annotations

from collections import Counter, defaultdict
from dataclasses import dataclass

import cv2
import numpy as np

from .digits import DigitBlock, ink_mask

# 归一化画布：spike 实测 16×24 与 20×28/24×32 的 LOO 完全一致，取小的省内存。
_CANVAS_WIDTH = 16
_CANVAS_HEIGHT = 24
# 高斯模糊 σ：0.8 比 1.2 略好（spike 实测）。
_BLUR_SIGMA = 0.8

# kNN 投票与 abstain（spike 在 NIGHT DANCER / 六兆年真图上定的阈值）。
_KNN_K = 5
_MIN_SAMPLES_PER_CLASS = 3
_ACCEPT_SCORE = 0.80
_ACCEPT_MARGIN = 0.02

# 自举库清理：按类 medoid 去掉离群样本（模型第一遍读错值 = 错标签种子）。
_CLEAN_MEDOID_SIMILARITY = 0.55

# 字形切分的尺寸范围（单位：弦距）。与 `digits.py` 的 `_GLYPH_*` 对齐。
_GLYPH_MIN_WIDTH_DEG = 0.12
_GLYPH_MAX_WIDTH_DEG = 0.90
_GLYPH_MIN_HEIGHT_DEG = 0.45
_GLYPH_MAX_HEIGHT_DEG = 1.05
_GLYPH_MIN_AREA_DEG2 = 0.025
# 已知 TAB 线行：只擦"纵向行程 < 3×线厚"的线行像素（含线行上下各 1 行抗锯齿边），
# 数字自己的竖笔画（行程 ≥3×线厚）保留，所以不需要竖直闭运算把数字接回来（R-14 修订）。
# 线厚由 `_line_thickness` 在整张裁片上实测。
_LINE_KEEP_RUN_RATIO = 3.0

DIGIT_LABELS = "0123456789"
# 闷音/哑音字形：和数字同一条分类链（入库/投票/abstain/A8 都按标签），只是下游不当品数（R-14）。
MUTE_LABEL = "X"
LABELS = DIGIT_LABELS + MUTE_LABEL


@dataclass(frozen=True)
class GlyphBox:
    """一个字形（块内第几块、第几个字形）在裁片里的位置与墨迹掩码。"""

    block_index: int
    glyph_index: int
    left: int
    right: int
    top: int
    bottom: int
    mask: np.ndarray  # 0/1 uint8，原始尺寸

    @property
    def width(self) -> int:
        return self.right - self.left + 1

    @property
    def height(self) -> int:
        return self.bottom - self.top + 1


def _components(region: np.ndarray):
    """返回 (count, labels, stats)：过滤掉非字形尺寸的连通域由调用方做。"""
    count, labels, stats, _centroids = cv2.connectedComponentsWithStats(region, connectivity=8)
    return count, labels, stats


def _line_thickness(ink: np.ndarray, line_rows: list[float]) -> float:
    """整页实测 TAB 线厚：已知线行上暗列的**纵向连续行程**的 20 分位（像素）。

    线行只给"大概第几行"；每一列的行程长度里，纯线墨迹的列 = 线厚，数字/符干穿过的列
    会明显更长，所以 20 分位就是线厚本身（gallery≈2、NIGHT DANCER≈1）。
    必须整页估：块内只有数字墨迹时，列行程全是数字高度，会把线厚估成 20 px+。
    找不到任何线墨时退化为 1.0（此时也没有线可擦，不影响结果）。
    """
    height, _width = ink.shape
    runs: list[int] = []
    for row in line_rows:
        line_row = int(round(row))
        if not (0 <= line_row < height):
            continue
        for column in np.flatnonzero(ink[line_row]):
            column = int(column)
            start = line_row
            while start - 1 >= 0 and ink[start - 1, column]:
                start -= 1
            end = line_row
            while end + 1 < height and ink[end + 1, column]:
                end += 1
            runs.append(end - start + 1)
    if not runs:
        return 1.0
    return max(1.0, float(np.percentile(runs, 20)))


def _vertical_run_lengths(region: np.ndarray) -> np.ndarray:
    """逐像素的纵向连续墨迹行程长度（同一列同一行程里的像素共享长度）。"""
    run_lengths = np.zeros(region.shape, dtype=np.int32)
    for column in range(region.shape[1]):
        column_mask = region[:, column]
        rows = np.flatnonzero(column_mask)
        if rows.size == 0:
            continue
        breaks = np.flatnonzero(np.diff(rows) != 1)
        starts = np.concatenate(([0], breaks + 1))
        ends = np.concatenate((breaks, [rows.size - 1]))
        for start_index, end_index in zip(starts, ends):
            first = int(rows[start_index])
            last = int(rows[end_index])
            run_lengths[first : last + 1, column] = last - first + 1
    return run_lengths


def _erase_line_rows(
    region: np.ndarray,
    line_rows: list[float],
    top: int,
    thickness: float,
) -> None:
    """局部投票擦线：只擦线行（±1 行走廊）上纵向行程 < `_LINE_KEEP_RUN_RATIO`×线厚的像素。

    数字与弦线粘连时，数字的竖笔画行程远大于线厚 → 保留；纯线墨迹 → 擦掉。
    不做任何形态学闭运算（闭运算会在数字内部合成墨迹，污染自举字形库）。
    """
    keep_limit = _LINE_KEEP_RUN_RATIO * thickness
    run_lengths = _vertical_run_lengths(region)
    for row in line_rows:
        offset = int(round(row)) - top
        for delta in (-1, 0, 1):
            region_row = offset + delta
            if not (0 <= region_row < region.shape[0]):
                continue
            erase = region[region_row].astype(bool) & (run_lengths[region_row] < keep_limit)
            region[region_row][erase] = 0


def glyphs_of(
    image: np.ndarray,
    blocks: list[DigitBlock],
    spacing: float,
    line_rows: list[float],
) -> list[GlyphBox]:
    """把每个数字块切成 1–2 个字形。

    `spacing`：TAB 弦距（裁片像素）。`line_rows`：该裁片里 TAB 弦线的行坐标（裁片像素）。
    除线方式：整张裁片实测线厚后，只擦"线行 ±1 行走廊里纵向行程 < 3×线厚"的像素——
    数字与线粘连时竖笔画保留，纯线擦掉；不做竖直闭运算（不合成新墨迹）。
    """
    if spacing <= 1.0:
        return []
    ink = ink_mask(image)
    thickness = _line_thickness(ink, line_rows)
    min_width = _GLYPH_MIN_WIDTH_DEG * spacing
    max_width = _GLYPH_MAX_WIDTH_DEG * spacing
    min_height = _GLYPH_MIN_HEIGHT_DEG * spacing
    max_height = _GLYPH_MAX_HEIGHT_DEG * spacing
    min_area = _GLYPH_MIN_AREA_DEG2 * spacing * spacing
    out: list[GlyphBox] = []
    for block_index, block in enumerate(blocks):
        top = max(0, block.top)
        bottom = min(image.shape[0], block.bottom + 1)
        left = max(0, block.left)
        right = min(image.shape[1], block.right + 1)
        region = ink[top:bottom, left:right].astype(np.uint8).copy()
        if region.size == 0:
            continue
        _erase_line_rows(region, line_rows, top, thickness)
        count, labels, stats = _components(region)
        pieces: list[tuple[int, int, int, int, int, np.ndarray]] = []
        for index in range(1, count):
            width = int(stats[index, cv2.CC_STAT_WIDTH])
            height = int(stats[index, cv2.CC_STAT_HEIGHT])
            area = int(stats[index, cv2.CC_STAT_AREA])
            x = int(stats[index, cv2.CC_STAT_LEFT])
            y = int(stats[index, cv2.CC_STAT_TOP])
            if not (
                min_width <= width <= max_width
                and min_height <= height <= max_height
                and area >= min_area
            ):
                continue
            mask = (labels[y : y + height, x : x + width] == index).astype(np.uint8)
            pieces.append((x, y, width, height, area, mask))
        pieces.sort(key=lambda item: item[0])
        if len(pieces) > block.glyphs:
            # 多出来的小碎片按面积留最大的几个，再按位置排序。
            pieces = sorted(pieces, key=lambda item: -item[4])[: block.glyphs]
            pieces.sort(key=lambda item: item[0])
        for glyph_index, (x, y, width, height, _area, mask) in enumerate(pieces):
            out.append(
                GlyphBox(
                    block_index=block_index,
                    glyph_index=glyph_index,
                    left=left + x,
                    right=left + x + width - 1,
                    top=top + y,
                    bottom=top + y + height - 1,
                    mask=mask,
                )
            )
    return out


def normalize(mask: np.ndarray) -> np.ndarray:
    """等比 letterbox 到固定画布 + 高斯模糊；空掩码返回全零画布。"""
    if mask.size == 0:
        return np.zeros((_CANVAS_HEIGHT, _CANVAS_WIDTH), dtype=np.float32)
    height, width = mask.shape
    scale = min(_CANVAS_WIDTH / width, _CANVAS_HEIGHT / height)
    new_width = max(1, int(round(width * scale)))
    new_height = max(1, int(round(height * scale)))
    resized = cv2.resize(mask.astype(np.float32), (new_width, new_height), interpolation=cv2.INTER_AREA)
    canvas = np.zeros((_CANVAS_HEIGHT, _CANVAS_WIDTH), dtype=np.float32)
    x0 = (_CANVAS_WIDTH - new_width) // 2
    y0 = (_CANVAS_HEIGHT - new_height) // 2
    canvas[y0 : y0 + new_height, x0 : x0 + new_width] = resized
    return cv2.GaussianBlur(canvas, (0, 0), _BLUR_SIGMA)


def _similarity(first: np.ndarray, second: np.ndarray) -> float:
    denominator = float(np.linalg.norm(first) * np.linalg.norm(second))
    if denominator <= 0:
        return 0.0
    return float(np.dot(first.ravel(), second.ravel()) / denominator)


def _translation_variants(norm: np.ndarray, radius: int = 1) -> list[np.ndarray]:
    """归一化画布的 ±radius px 平移变体（共 9 个）：抗 1 px 分割抖动（m34 的 9 压线 0.800）。"""
    height, width = norm.shape
    variants: list[np.ndarray] = []
    for dy in range(-radius, radius + 1):
        for dx in range(-radius, radius + 1):
            shifted = np.zeros_like(norm)
            xs0, xs1 = max(0, dx), min(width, width + dx)
            ys0, ys1 = max(0, dy), min(height, height + dy)
            shifted[ys0:ys1, xs0:xs1] = norm[ys0 - dy:ys1 - dy, xs0 - dx:xs1 - dx]
            variants.append(shifted)
    return variants


def template_priors() -> dict[str, np.ndarray]:
    """仓库内 SVG 字形数据 → 归一化模板（R-14 的冷启动先验，不依赖 TTF/系统字体）。

    只返回字形库支持的标签（`0`–`9`、`X`）；括号资产能加载，但括号不是字形类别。
    资产来自本项目刻印字体（GP 导出），跨曲同字体直接可用；不做字体判定。
    """
    from .glyph_svg import load_glyph_svgs

    return {label: normalize(mask) for label, mask in load_glyph_svgs().items() if label in LABELS}


def value_of_digits(labels) -> int | None:
    """`("1","2")` → 12；`("0",)` → 0；含 `X` 或非数字标签 → None（不是品数）。"""
    text = "".join(labels)
    if not text or not text.isdigit():
        return None
    return int(text)


@dataclass(frozen=True)
class BlockValue:
    """一个数字块的分类结果：标签原文、品数值（X/认不出为 None）、闷音标志、置信度。"""

    labels: tuple[str, ...]
    value: int | None
    mute: bool
    score: float
    margin: float


class GlyphLibrary:
    """自举字形库：kNN 投票 + 类 medoid 清理 + abstain。

    标签是字符串（`0`–`9` 或保留的 `X`）；样本按"一次 run/一首歌"自建，不跨曲混。
    """

    def __init__(self) -> None:
        self.samples: list[tuple[np.ndarray, str, str]] = []

    def add_priors(self) -> None:
        """SVG 字形模板 → 冷启动先验：每类 3 个笔画粗细变体（阈值 0.25/0.35/0.50）。

        0.70 这类硬阈值会把细笔画蚀掉，三变体类内相似度低，会把 kNN 类均值拖到 accept
        边界（六兆年 m34/m146 的 9 实测 0.800 压线）；三个阈值都收在笔画内部纹理的范围。
        """
        for label, mask in template_priors().items():
            for variant, threshold in enumerate((0.25, 0.35, 0.50)):
                binary = (mask > threshold).astype(np.float32)
                self.add(binary, label, origin=f"svg:{label}:{variant}")

    def add(self, mask: np.ndarray, label: str, origin: str = "") -> None:
        if label not in LABELS:
            raise ValueError(f"未知字形标签：{label!r}（允许 {LABELS!r}）")
        self.samples.append((mask, label, origin))

    def counts(self) -> dict[str, int]:
        return dict(sorted(Counter(label for _m, label, _o in self.samples).items()))

    def clean(self) -> int:
        """按类 medoid 去掉离群样本，返回删除数量；类样本不足 `min_samples` 的不动。"""
        groups: dict[str, list[tuple[int, np.ndarray, str, str]]] = defaultdict(list)
        for index, (mask, label, origin) in enumerate(self.samples):
            groups[label].append((index, mask, label, origin))
        kept: list[tuple[int, np.ndarray, str, str]] = []
        removed = 0
        for _label, items in groups.items():
            if len(items) <= _MIN_SAMPLES_PER_CLASS:
                kept.extend(items)
                continue
            matrix = np.stack([item[1] for item in items])
            mean = matrix.mean(axis=0)
            medoid = items[int(np.argmax([_similarity(item[1], mean) for item in items]))][1]
            for item in items:
                if _similarity(item[1], medoid) >= _CLEAN_MEDOID_SIMILARITY:
                    kept.append(item)
                else:
                    removed += 1
        self.samples = [(mask, label, origin) for _index, mask, label, origin in kept]
        return removed

    def classify(
        self,
        mask: np.ndarray,
        *,
        exclude: set[int] | None = None,
        k: int = _KNN_K,
        min_samples: int = _MIN_SAMPLES_PER_CLASS,
        accept_score: float = _ACCEPT_SCORE,
        accept_margin: float = _ACCEPT_MARGIN,
    ) -> tuple[str | None, float, float]:
        """返回 (标签 | None, 分数, margin)；样本不足/分数或 margin 不够 → None（不猜）。"""
        indices = [index for index, _sample in enumerate(self.samples)
                   if exclude is None or index not in exclude]
        if not indices:
            return None, 0.0, 0.0
        variants = _translation_variants(mask)
        patches = np.stack([variant.ravel() for variant in variants])
        samples = np.stack([self.samples[index][0].ravel() for index in indices])
        similarities = (patches @ samples.T) / np.outer(
            np.linalg.norm(patches, axis=1) + 1e-9, np.linalg.norm(samples, axis=1) + 1e-9)
        per_class: dict[str, list[float]] = defaultdict(list)
        for column, index in enumerate(indices):
            per_class[self.samples[index][1]].append(float(similarities[:, column].max()))
        best_label, best_score, second_score = None, -2.0, -2.0
        for label, scores in per_class.items():
            if len(scores) < min_samples:
                continue
            scores.sort(reverse=True)
            value = float(sum(scores[: min(k, len(scores))]) / min(k, len(scores)))
            if value > best_score:
                best_label, second_score = label, best_score
                best_score = value
            elif value > second_score:
                second_score = value
        if best_label is None or best_score < accept_score:
            return None, 0.0, 0.0
        margin = best_score - second_score
        if margin < accept_margin:
            return None, 0.0, 0.0
        return best_label, best_score, margin

    def classify_block(self, masks: list[np.ndarray], **kwargs) -> BlockValue | None:
        """把一个数字块的 1–2 个字形一起分类；任一 abstain → 整块 None。"""
        labels: list[str] = []
        scores: list[float] = []
        margins: list[float] = []
        for mask in masks:
            label, score, margin = self.classify(mask, **kwargs)
            if label is None:
                return None
            labels.append(label)
            scores.append(score)
            margins.append(margin)
        text = "".join(labels)
        return BlockValue(
            labels=tuple(labels),
            value=value_of_digits(labels),
            mute=text == MUTE_LABEL,
            score=min(scores) if scores else 0.0,
            margin=min(margins) if margins else 0.0,
        )
