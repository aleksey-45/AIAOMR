"""class-5 几何池的谱带 payload 编解码（`BandRead` + 子进程入参/出参）。

facade 行数预算拆出：本模块只做数据搬运，读数逻辑在 `score/staff/rhythm.py`。
"""

from __future__ import annotations

from dataclasses import dataclass

import cv2
import numpy as np

from ..kernel.contracts import System
from ..kernel.ir import TimeSignature
from .staff.rhythm import read_system_rhythm
from .staff.rhythm_types import MeasureRhythm


@dataclass(frozen=True)
class BandRead:
    """一个系统带要读的系统几何 + 该页整页 cut；class-3 默认路径 `cut=None`（旧行为）。"""

    system: System
    cut: float | None
    video_scale: bool = False


def read_band_task(
        payload: tuple[bytes, str, list[dict], float | None, bool],
        reader=read_system_rhythm) -> list[MeasureRhythm]:
    """子进程入口：payload → 逐小节几何节奏；`reader` 由 facade 注入（测试 monkeypatch 缝）。"""
    png, system_json, signatures, cut, video_scale = payload
    band = cv2.imdecode(np.frombuffer(png, np.uint8), cv2.IMREAD_GRAYSCALE).astype(np.float32)
    system = System.model_validate_json(system_json)
    time_signatures = [TimeSignature.model_validate(item) for item in signatures]
    return list(reader(band, system, time_signatures, cut=cut,
                       group_beam_layers=video_scale))


def band_payload(band: tuple[np.ndarray, BandRead], signatures
                 ) -> tuple[bytes, str, list[dict], float | None, bool]:
    """一个谱带 + 系统几何 + 拍号 + 该页 cut → 子进程 payload（PNG 无损 8U，比 raw 小两个数量级）。"""
    data, read = band
    return (cv2.imencode(".png", data)[1].tobytes(),
            read.system.model_dump_json(), signatures, read.cut, read.video_scale)
