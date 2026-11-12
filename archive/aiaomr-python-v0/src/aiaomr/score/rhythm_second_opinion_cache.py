"""几何节奏读数的磁盘缓存序列化（从 `rhythm_second_opinion` 拆出，守住 400 行预算）。

原模块继续 re-export `to_cache`/`from_cache`。缓存版本 8 起：P0b 双 cut 共识改变了 class-5
的读数口径，旧（版本 7）缓存必须整体作废，否则会绕过补正。
"""

from __future__ import annotations

from .staff.rhythm_types import MeasureRhythm, RhythmBeat

#: 几何节奏读数只裁到谱线上下各 8 格（检测带最大 pad 6 格 + 符尾窗 1.8 格，留余量）。
SECOND_OPINION_BAND_DEG = 8.0
#: 缓存格式版本：读数口径或序列化形状变了就 +1，旧文件自然当没缓存。
CACHE_VERSION = 8


def to_cache(geometry: dict[int, MeasureRhythm]) -> dict:
    """几何节奏读数 → 可落盘的 JSON 结构（按系统裁带版的缓存，跨运行复用）。"""
    measures = {}
    for index, measure in sorted(geometry.items()):
        measures[str(index)] = {
            "status": measure.status,
            "abstain": measure.abstain,
            "sumMatches": measure.sumMatches,
            "sumReason": measure.sumReason,
            "beats": [[beat.x, beat.duration, beat.dots, beat.rest, bool(beat.tie),
                       list(beat.evidence)]
                      for beat in measure.beats],
        }
    return {"version": CACHE_VERSION, "bandDeg": SECOND_OPINION_BAND_DEG,
            "measures": measures}


def from_cache(data: dict) -> dict[int, MeasureRhythm]:
    """缓存 JSON → 逐小节读数；版本/读数带不符时返回空（当作没缓存）。"""
    if (data.get("version") != CACHE_VERSION
            or data.get("bandDeg") != SECOND_OPINION_BAND_DEG):
        return {}
    found: dict[int, MeasureRhythm] = {}
    for key, item in data.get("measures", {}).items():
        beats = tuple(
            RhythmBeat(
                x=float(beat[0]), duration=beat[1], dots=int(beat[2]),
                rest=bool(beat[3]), tie=bool(beat[4]), evidence=tuple(beat[5]),
            )
            for beat in item["beats"]
        )
        found[int(key)] = MeasureRhythm(
            measure=int(key), beats=beats, status=item["status"],
            abstain=item["abstain"], sumMatches=item["sumMatches"],
            sumReason=item["sumReason"],
        )
    return found
