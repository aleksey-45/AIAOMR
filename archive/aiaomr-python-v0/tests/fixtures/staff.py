"""真图五线谱样本的加载器（`tests/fixtures/staff/`）。

样本是 NIGHT DANCER 第 1 页系统 1-5 的五线谱带裁片（原图 4960×7015，deg = 35.5），真值来自
`corpus/truth/NIGHT DANCER.gp5`（`tools/dump.mjs` 导出）的第 1-26 小节。`manifest.json` 里存
原图坐标、逐小节期望音高与逐拍节奏真值（`truthRhythm`，含人工读图标注的横梁/符尾层数）；
本模块负责两件事：

1. 把裁片读成灰度数组；
2. 把 `manifest.json` 的原图坐标平移成**裁片坐标系**，造出可以直接喂给
   `score/locate/staff/heads.py` 与 `score/staff/read.py` 的 `System`。

期望音高一律是**发声音高**（MIDI，和 IR 的 `pitch` 同口径）。音名到音高的换算在
`score/staff/pitch.py`，这里只搬运真值，不重复实现音乐逻辑。
"""

from __future__ import annotations

import json
from dataclasses import dataclass
from pathlib import Path

import numpy as np
from PIL import Image

from aiaomr.kernel.contracts import MeasureBox, System
from aiaomr.kernel.ir import KeySignature

FIXTURE_DIR = Path(__file__).parent / "staff"
MANIFEST_PATH = FIXTURE_DIR / "manifest.json"


@dataclass(frozen=True)
class BeatSpec:
    """一个真值拍的期望：时值名、附点数、是否休止、横梁入射层数、符尾钩数。

    `beams`/`flags` 只对非休止拍有值（人工读图标注），休止拍是 `None`；层数与符尾钩数
    之和必须等于该时值的短音符层级（八分 1、十六分 2、三十二分 3）。
    """

    duration: str
    dots: int
    rest: bool
    beams: int | None = None
    flags: int | None = None


def _beats_of(box: dict, truth_rhythm: dict) -> tuple[BeatSpec, ...]:
    """把 manifest 的真值小节逐拍展开成这个盒的期望；多小节休止盒没有逐拍期望。"""
    if int(box["multiRest"]) > 1:
        return ()
    out: list[BeatSpec] = []
    for number in box["truthMeasures"]:
        for beat in truth_rhythm[str(number)]:
            out.append(BeatSpec(
                duration=beat["duration"],
                dots=int(beat["dots"]),
                rest=bool(beat["rest"]),
                beams=beat.get("beams"),
                flags=beat.get("flags"),
            ))
    return tuple(out)


@dataclass(frozen=True)
class MeasureExpectation:
    """一个小节框的期望：覆盖哪些真值小节、多小节休止条数、判出来的发声音高、逐拍时值。"""

    index: int
    truth_measures: tuple[int, ...]
    multi_rest: int
    pitches: tuple[int, ...]
    beats: tuple[BeatSpec, ...] = ()

    @property
    def is_rest_only(self) -> bool:
        """多小节休止 / 整小节休止：谱面上不该有符头。"""
        return len(self.pitches) == 0

    @property
    def note_beats(self) -> tuple[BeatSpec, ...]:
        """非休止拍（按谱面顺序），也就是谱面上有符头的那几拍。"""
        return tuple(beat for beat in self.beats if not beat.rest)


@dataclass(frozen=True)
class StaffCase:
    """一个系统样本：灰度裁片 + 裁片坐标系的 `System` + 期望。"""

    name: str
    arr: np.ndarray
    system: System
    key_signatures: list[KeySignature]
    clef_transpose: int
    deg: float
    measures: list[MeasureExpectation]

    @property
    def expected(self) -> dict[int, MeasureExpectation]:
        return {measure.index: measure for measure in self.measures}


def load_manifest() -> dict:
    return json.loads(MANIFEST_PATH.read_text(encoding="utf-8"))


def _system_from(entry: dict, left: float, top: float) -> System:
    """manifest 的原图坐标 → 裁片坐标。"""
    boxes = [
        MeasureBox(
            index=box["index"],
            printed=None,
            x0=box["x0"] - left,
            x1=box["x1"] - left,
            width=box["x1"] - box["x0"],
        )
        for box in entry["measureBoxes"]
    ]
    return System(
        id=1,
        page=0,
        y0=entry["y0"] - top,
        y1=entry["y1"] - top,
        staffLines=[line - top for line in entry["staffLines"]],
        tabY0=0.0,
        tabY1=0.0,
        tabLines=[],
        measures=boxes,
        headerX0=entry["headerX0"] - left,
        headerX1=entry["headerX1"] - left,
    )


def load_cases() -> list[StaffCase]:
    """读全部样本（3 个系统）。测试默认用这个；没有样本文件时返回空列表。"""
    if not MANIFEST_PATH.exists():
        return []
    manifest = load_manifest()
    cases: list[StaffCase] = []
    for entry in manifest["systems"]:
        left, top, _right, _bottom = entry["cropBox"]
        path = FIXTURE_DIR.parent / entry["image"]
        arr = np.asarray(Image.open(path).convert("L"))
        measures = [
            MeasureExpectation(
                index=box["index"],
                truth_measures=tuple(box["truthMeasures"]),
                multi_rest=int(box["multiRest"]),
                pitches=tuple(box["pitches"]),
                beats=_beats_of(box, manifest["truthRhythm"]),
            )
            for box in entry["measureBoxes"]
        ]
        cases.append(
            StaffCase(
                name=entry["name"],
                arr=arr,
                system=_system_from(entry, float(left), float(top)),
                key_signatures=[
                    KeySignature(measure=1, key=manifest["key"])
                ],
                clef_transpose=int(manifest["clefTranspose"]),
                deg=float(manifest["deg"]),
                measures=measures,
            )
        )
    return cases
