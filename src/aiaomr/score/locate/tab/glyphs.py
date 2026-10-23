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
_CLEAN_ROUNDS = 3

# 字形切分的尺寸范围（单位：弦距）。与 `digits.py` 的 `_GLYPH_*` 对齐。
_GLYPH_MIN_WIDTH_DEG = 0.12
_GLYPH_MAX_WIDTH_DEG = 0.90
_GLYPH_MIN_HEIGHT_DEG = 0.45
_GLYPH_MAX_HEIGHT_DEG = 1.05
_GLYPH_MIN_AREA_DEG2 = 0.025
# 已知 TAB 线行：抹掉线行 ±2px，再用竖直闭运算把被线切断的数字接回来。
_LINE_ROW_PAD = 2
_VERTICAL_CLOSE_KERNEL = (1, 9)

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
    """返回 (stats, labels)：过滤掉非字形尺寸的连通域由调用方做。"""
    count, labels, stats, _centroids = cv2.connectedComponentsWithStats(region, connectivity=8)
    return count, labels, stats


def glyphs_of(
    image: np.ndarray,
    blocks: list[DigitBlock],
    spacing: float,
    line_rows: list[float],
) -> list[GlyphBox]:
    """把每个数字块切成 1–2 个字形。

    `spacing`：TAB 弦距（裁片像素）。`line_rows`：该裁片里 TAB 弦线的行坐标（裁片像素），
    用来抹掉穿线的行——有些刻印的数字和线是粘在一起的，不抹线就切不干净。
    """
    if spacing <= 1.0:
        return []
    ink = ink_mask(image)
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
        region = ink[top:bottom, left:right].astype(np.uint8)
        if region.size == 0:
            continue
        touched_line = False
        for row in line_rows:
            offset = int(round(row)) - top
            if -_LINE_ROW_PAD <= offset <= region.shape[0] + _LINE_ROW_PAD:
                low = max(0, offset - _LINE_ROW_PAD)
                high = min(region.shape[0], offset + _LINE_ROW_PAD + 1)
                if high > low:
                    region[low:high, :] = 0
                    touched_line = True
        if touched_line:
            region = cv2.morphologyEx(
                region, cv2.MORPH_CLOSE,
                cv2.getStructuringElement(cv2.MORPH_RECT, _VERTICAL_CLOSE_KERNEL),
            )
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


def template_priors(style: str = "gp") -> dict[str, np.ndarray]:
    """仓库内 SVG 字形数据 → 归一化模板（R-14 的冷启动先验，不依赖 TTF/系统字体）。

    `style="gp"`：默认刻印字体（NIGHT DANCER / 六兆年 共用），资产在 `assets/glyphs/`；
    `style="kletka"`：另一种字体（Клетка），资产在 `assets/glyphs/kletka/`，缺的类别用 GP 兜底。
    只返回字形库支持的标签（`0`–`9`、`X`）；括号资产能加载，但括号不是字形类别。
    """
    from .glyph_svg import KLETKA_DIR, load_glyph_svgs

    masks = load_glyph_svgs()
    if style == "kletka" and KLETKA_DIR.exists():
        merged = dict(masks)
        merged.update(load_glyph_svgs(KLETKA_DIR))
        masks = merged
    return {label: normalize(mask) for label, mask in masks.items() if label in LABELS}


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

    def add_priors(self, style: str = "gp") -> None:
        """把 SVG 字形模板作为冷启动先验加进库（origin="svg:<label>:<variant>"）。

        每个类加 3 个笔画粗细变体：模板本身 + 两次阈值二值化。这样既满足"每类 ≥3 样本"的
        投票门槛（否则 X 这种语料里原本没有的类永远 abstain），也对实际刻印的笔画粗细更稳。
        """
        for label, mask in template_priors(style).items():
            for variant, threshold in enumerate((0.30, 0.50, 0.70)):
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
        """返回 (标签 | None, 分数, margin)。样本不足/分数或 margin 不够 → None（不猜）。"""
        scored = [
            (_similarity(mask, other), label)
            for index, (other, label, _origin) in enumerate(self.samples)
            if exclude is None or index not in exclude
        ]
        if not scored:
            return None, 0.0, 0.0
        per_class: dict[str, list[float]] = defaultdict(list)
        for score, label in scored:
            per_class[label].append(score)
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
