"""外观形态的宽分布软分与按页自校准（R-15/R-16/R-17/R-18 的形态侧）。

窄带固定阈值换字体/渲染会整体平移，落在带外就直接弃权或误判。这里按**本页/本系统**
已检符号做鲁棒统计（median、MAD、分位），给出宽支撑带和 0-1 plausibility 分数：
极值只剪"物理不可能/明显离群"（控制候选组合数），分数只用于候选召回与排序，
接受/弃权仍由结构/语义层决定。样本不足或退化时回落固定 prior；class-3
（`deg > APPEARANCE_VIDEO_DEG_MAX`）不接线，`build_calibration` 返回 `None`。
"""

from __future__ import annotations

import json
import logging
from collections.abc import Iterable, Mapping, Sequence
from dataclasses import dataclass

LOGGER = logging.getLogger(__name__)

#: 视频尺度门：超过这个 deg 的页面（class-3）完全走原窄带口径，不建校准。
APPEARANCE_VIDEO_DEG_MAX = 24.0
#: 少于这么多符号就认为分布不可信，回落固定 prior。
APPEARANCE_MIN_SAMPLES = 8
#: MAD 换算正态 sigma 的系数。
APPEARANCE_MAD_TO_SIGMA = 1.4826
#: 软分衰减宽度（sigma 倍数）。
APPEARANCE_SOFT_SIGMA = 3.0
#: 极端离群带宽（sigma 倍数），用于候选召回上限。
APPEARANCE_EXTREME_SIGMA = 6.0
#: sigma 下限（相对中心），避免同质样本把 soft 分数打爆。
APPEARANCE_MIN_SIGMA_RATIO = 0.05


@dataclass(frozen=True)
class FeaturePrior:
    """单特征的固定回落值（center/low/high）与物理边界（不可越过的极值）。"""

    center: float
    low: float
    high: float
    physical_low: float
    physical_high: float


#: 固定 prior：center/low/high 用三语料实测（雨爱/花火/SWM 固定页）校准到宽支撑区间；
#: 换字体/渲染时由本页分布接管，退化样本回落这里。
PRIORS: dict[str, FeaturePrior] = {
    "stem_thickness_deg": FeaturePrior(0.16, 0.08, 0.30, 0.03, 0.60),
    "stem_length_spacing": FeaturePrior(3.6, 3.0, 5.8, 1.20, 12.0),
    "head_width_deg": FeaturePrior(1.30, 1.05, 1.75, 0.60, 3.20),
    "head_height_deg": FeaturePrior(1.02, 0.75, 1.55, 0.30, 2.60),
    "beam_thickness_deg": FeaturePrior(0.60, 0.20, 1.10, 0.08, 2.60),
    "dot_side_deg": FeaturePrior(0.42, 0.25, 0.60, 0.12, 1.20),
    "rest_bulb_area_deg2": FeaturePrior(0.08, 0.02, 0.30, 0.004, 1.40),
    "flag_hook_height_deg": FeaturePrior(1.60, 0.60, 3.20, 0.15, 5.00),
}

_feature_names = tuple(PRIORS)


@dataclass(frozen=True)
class FeatureStats:
    """一个特征的鲁棒分布摘要；`supported/soft` 只做召回/排序，不做接受门。"""

    feature: str
    n: int
    center: float
    sigma: float
    low: float
    high: float
    q05: float
    q95: float
    fallback: bool

    def supported(self, value: float) -> bool:
        return self.low <= value <= self.high

    def soft(self, value: float) -> float:
        """0-1 plausibility：中心 1，越远越低；极端带外给 0（只用于排序）。"""
        if not self.supported(value):
            return 0.0
        z = (value - self.center) / (self.sigma * APPEARANCE_SOFT_SIGMA / 3.0)
        return float(max(0.0, min(1.0, 2.718281828459045 ** (-0.5 * z * z))))

    def as_dict(self) -> dict[str, float | int | bool]:
        return {
            "n": self.n, "center": round(self.center, 4), "sigma": round(self.sigma, 4),
            "low": round(self.low, 4), "high": round(self.high, 4),
            "q05": round(self.q05, 4), "q95": round(self.q95, 4),
            "fallback": self.fallback,
        }


@dataclass(frozen=True)
class AppearanceCalibration:
    """一页（或一系统）的形态分布集合；`deg<=0` 或 class-3 时调用方拿到 `None`。"""

    deg: float
    stats: Mapping[str, FeatureStats]

    def soft(self, feature: str, value: float) -> float:
        item = self.stats.get(feature)
        return 0.0 if item is None else item.soft(value)

    def supported(self, feature: str, value: float) -> bool:
        item = self.stats.get(feature)
        return False if item is None else item.supported(value)

    def band(self, feature: str) -> tuple[float, float] | None:
        item = self.stats.get(feature)
        return None if item is None else (item.low, item.high)

    def summary(self) -> dict[str, object]:
        return {
            "deg": round(self.deg, 4),
            "features": {name: item.as_dict() for name, item in sorted(self.stats.items())},
        }


def _median(ordered: Sequence[float]) -> float:
    count = len(ordered)
    middle = count // 2
    if count % 2 == 1:
        return float(ordered[middle])
    return 0.5 * (float(ordered[middle - 1]) + float(ordered[middle]))


def _quantile(ordered: Sequence[float], fraction: float) -> float:
    if not ordered:
        return 0.0
    if len(ordered) == 1:
        return float(ordered[0])
    position = fraction * (len(ordered) - 1)
    lower = int(position)
    upper = min(lower + 1, len(ordered) - 1)
    weight = position - lower
    return float(ordered[lower] * (1.0 - weight) + ordered[upper] * weight)


def feature_stats(feature: str, values: Iterable[float]) -> FeatureStats:
    """鲁棒统计；样本不足或退化时回落固定 prior（`fallback=True`）。"""
    prior = PRIORS[feature]
    data = sorted(float(value) for value in values
                  if value is not None and float(value) > 0.0)
    if len(data) < APPEARANCE_MIN_SAMPLES:
        spread = max(prior.high - prior.center, prior.center - prior.low)
        return FeatureStats(feature, len(data), prior.center,
                            max(spread / 3.0, prior.center * APPEARANCE_MIN_SIGMA_RATIO),
                            prior.low, prior.high, prior.low, prior.high, True)
    center = _median(data)
    sigma = max(_median(sorted(abs(value - center) for value in data))
                * APPEARANCE_MAD_TO_SIGMA, prior.center * APPEARANCE_MIN_SIGMA_RATIO)
    low = max(prior.physical_low,
              min(prior.low, _quantile(data, 0.05) - APPEARANCE_EXTREME_SIGMA * sigma))
    high = min(prior.physical_high,
               max(prior.high, _quantile(data, 0.95) + APPEARANCE_EXTREME_SIGMA * sigma))
    if low >= high:
        low, high = prior.low, prior.high
    return FeatureStats(feature, len(data), center, sigma, low, high,
                        _quantile(data, 0.05), _quantile(data, 0.95), False)


def build_calibration(
    deg: float, samples: Mapping[str, Iterable[float]]
) -> AppearanceCalibration | None:
    """按页/系统建分布；video 尺度外（class-3）返回 `None`，调用方保持旧口径。"""
    if deg <= 0.0 or deg > APPEARANCE_VIDEO_DEG_MAX:
        return None
    stats = {
        feature: feature_stats(feature, values)
        for feature, values in samples.items() if feature in PRIORS
    }
    if not stats:
        return None
    return AppearanceCalibration(deg=deg, stats=stats)


def staff_spacing(system) -> float:
    """本系统五线谱间距（px）；不足两条线时回落到 deg 占位（调用方可覆盖）。"""
    lines = [float(line) for line in getattr(system, "staffLines", ())]
    if len(lines) < 2:
        return 0.0
    diffs = [abs(second - first) for first, second in zip(lines[1:], lines)]
    diffs = sorted(diff for diff in diffs if diff > 0.0)
    return _median(diffs) if diffs else 0.0


def stem_length_ok(
    length_px: float,
    lines: Sequence[float],
    headed: bool,
    calibration: AppearanceCalibration | None,
    deg: float,
    min_length_deg: float,
    max_length_deg: float,
    headed_max_deg: float,
) -> bool:
    """符干长度软验证：本页 spacing 归一的宽支撑带；class-3/退化时保持原窄带。

    有头且长度在宽支撑带内 → support；短但有符头支撑（线擦除/裁切断段、先按列组
    共线接合再量）→ 弱/中性，不硬拒；无头且落带外才算明显离群。所有阈值都只是
    召回上界，时值/接受仍由结构与语义层裁决。
    """
    spacing_px = (float(lines[1]) - float(lines[0])) if len(lines) >= 2 else deg
    length_deg = length_px / deg if deg > 0.0 else length_px
    if min_length_deg <= length_deg <= max_length_deg:
        return True
    if calibration is None or spacing_px <= 0.0 or deg <= 0.0:
        return headed and max_length_deg < length_deg <= headed_max_deg
    item = calibration.stats.get("stem_length_spacing")
    if item is not None and item.supported(length_px / spacing_px):
        return True
    return headed and length_deg <= headed_max_deg


def stem_length_calibration(
    deg: float, groups: Sequence, lines: Sequence[float]
) -> AppearanceCalibration | None:
    """用列组合后的候选长度（按本页五线间距归一）建分布；class-3 返回 `None`。"""
    spacing = (float(lines[1]) - float(lines[0])) if len(lines) >= 2 else deg
    if spacing <= 0.0:
        spacing = deg
    lengths = [(float(group["bottom"]) - float(group["top"]) + 1.0) / spacing
               for group in groups]
    return build_calibration(deg, {"stem_length_spacing": lengths})


def collect_samples(
    *,
    stems: Sequence = (),
    heads: Sequence = (),
    beams: Sequence = (),
    flags: Sequence = (),
    deg: float,
    spacing_px: float,
) -> dict[str, list[float]]:
    """从已检符号抽取特征样本（px 一律除以 deg 归一到格）。"""
    samples: dict[str, list[float]] = {feature: [] for feature in _feature_names}
    if deg <= 0.0:
        return samples
    for stem in stems:
        thickness = float(getattr(stem, "thickness", 0.0) or 0.0)
        if thickness > 0.0:
            samples["stem_thickness_deg"].append(thickness / deg)
        if spacing_px > 0.0:
            length = float(getattr(stem, "bottom", 0.0)) - float(getattr(stem, "top", 0.0)) + 1.0
            samples["stem_length_spacing"].append(length / spacing_px)
    for head in heads:
        samples["head_width_deg"].append(float(getattr(head, "width", 0.0)) / deg)
        samples["head_height_deg"].append(float(getattr(head, "height", 0.0)) / deg)
    for beam in beams:
        thickness = float(getattr(beam, "bottom", 0.0)) - float(getattr(beam, "top", 0.0))
        if thickness > 0.0:
            samples["beam_thickness_deg"].append(thickness / deg)
    for flag in flags:
        ink_bbox = getattr(flag, "ink_bbox", None)
        hooks = int(getattr(flag, "hooks", 0) or 0)
        if ink_bbox is not None and hooks > 0:
            samples["flag_hook_height_deg"].append(
                (float(ink_bbox[3]) - float(ink_bbox[1])) / (deg * hooks))
    return samples


def log_page_appearance(symbols, system, deg: float) -> dict[str, object] | None:
    """class-5 页/系统漂移可观测：把特征分布摘要写进日志（`read.appearance`）。"""
    calibration = build_calibration(
        deg,
        collect_samples(stems=getattr(symbols, "stems", ()),
                        heads=getattr(symbols, "heads", ()),
                        beams=getattr(symbols, "beams", ()),
                        flags=getattr(symbols, "flags", ()),
                        deg=deg,
                        spacing_px=staff_spacing(system)),
    )
    if calibration is None:
        return None
    summary = calibration.summary()
    summary["system"] = int(getattr(system, "id", 0))
    LOGGER.info("read.appearance %s", json.dumps(summary, ensure_ascii=False, sort_keys=True))
    return summary
