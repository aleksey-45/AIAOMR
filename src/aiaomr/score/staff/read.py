"""符头 → 小节归属 → 发声音高（规格 §2.11 SP-02..SP-08）。

分工（SP-06）：几何候选在 `score/locate/staff/heads.py`，音高换算在 `score/staff/pitch.py`，
本文件只做两件"组织"的事：把符头按 x 归进 `MeasureBox`（半开区间），把小节生效的调号
套到每个头上，并把 abstain 原因写进 `evidence`。判不准就 abstain，不补拍、不猜（SP-08）。
"""

from __future__ import annotations

from dataclasses import dataclass

import cv2
import numpy as np

from ...kernel.contracts import System
from ...kernel.ir import KeySignature
from ..locate.preprocess import adaptive_cut
from ..locate.staff.heads import NoteHead, find_noteheads
from .pitch import key_alterations, sounding_of_step, step_of

# 临时记号判定窗口（SP-05、§5.2 `score/staff/read.py::_ACCIDENTAL_*`）：
# 以符头外接框左边缘为起点，向左 0.2–1.3 格（近端留出符头描边，远端包住整个升降号），
# 纵向 ±0.75 格。窗口只用来找"候选墨迹块"，是不是临时记号由下面的字形判据定。
_ACCIDENTAL_LEFT_NEAR_DEG = 0.2
_ACCIDENTAL_LEFT_FAR_DEG = 1.3
_ACCIDENTAL_DY_DEG = 0.75
# 临时记号字形尺寸（格）：升号/降号/还原号是窄高的独立墨迹块。
_ACCIDENTAL_MIN_WIDTH_DEG = 0.15
_ACCIDENTAL_MAX_WIDTH_DEG = 1.2
_ACCIDENTAL_MIN_HEIGHT_DEG = 0.35
_ACCIDENTAL_MAX_HEIGHT_DEG = 1.6
# 墨迹块面积下限，单位是格²；一个升降号在 deg=35.5 时约 0.6 格²。
_ACCIDENTAL_MIN_AREA_DEG2 = 0.03
# 墨迹块中心与符头中心的 y 偏差上限。
_ACCIDENTAL_CENTER_DY_DEG = 0.45
# 与已检出符头外接框（外扩这么多格）重叠的墨迹块一定是音符本身，排除。
_ACCIDENTAL_HEAD_CLEARANCE_DEG = 0.1
# 抹横线时每行左右各看 2 格：谱线/加线/横梁在这个跨度里是连续墨迹。
_ACCIDENTAL_LINE_SPAN_DEG = 2.0
# "墨迹"取窗口局部背景亮度的一半，且不比页面自适应阈值更松：
# 扫描页的纸色底纹（灰度 130 上下）不是墨迹，而符头/临时记号都在 100 以下。
_ACCIDENTAL_CONTRAST = 0.5

# 判定成功的证据标记；其余取值都是 abstain 原因（SP-08 要求 abstain 必须带原因）。
_EVIDENCE_OK = "grid_ok"
_EVIDENCE_OFF_GRID = "off_grid"
_EVIDENCE_NO_KEY = "no_key"
_EVIDENCE_UNKNOWN_KEY = "unknown_key"
_EVIDENCE_ACCIDENTAL = "accidental_unrecognized"


@dataclass(frozen=True)
class StaffNote:
    """一个符头的读数：位置、步数、发声音高与证据。"""

    measure: int
    x: float
    y: float
    step: int | None
    pitch: int | None
    filled: bool | None
    evidence: str


@dataclass(frozen=True)
class MeasurePitchSet:
    """一个小节的几何读音：`pitches` 升序，只含判出来的发声音高。"""

    measure: int
    notes: tuple[StaffNote, ...]
    pitches: tuple[int, ...]


def _infer_deg(system: System) -> float | None:
    """不传 deg 时由五条谱线反算：deg = (last - first) / 4。"""
    lines = list(system.staffLines)
    if len(lines) < 5:
        return None
    deg = (float(lines[-1]) - float(lines[0])) / 4.0
    return deg if deg > 0 else None


def _measure_of(x: float, system: System) -> int | None:
    """半开区间归属：`x0 <= x < x1`；落在所有小节框外面的候选丢掉。"""
    for box in system.measures:
        if box.x0 <= x < box.x1:
            return box.index
    return None


def _effective_key(key_signatures: list[KeySignature], measure: int) -> str | None:
    """调号事件列表里该小节生效的值：最后一条 `measure <= 本小节` 的事件（SP-04）。"""
    effective: str | None = None
    for event in key_signatures:
        if event.measure <= measure:
            effective = event.key
    return effective


def _clean_lines(row_dark: np.ndarray, max_run: int) -> np.ndarray:
    """把一行里长度超过 `max_run` 的连续墨迹抹掉（谱线、加线、横梁、休止横条）。

    只抹横线像素本身，同一行上窄的笔画（升降号的横杠、符干）保留。
    """
    cleaned = row_dark.copy()
    padded = np.concatenate(([False], row_dark, [False]))
    changes = np.diff(padded.astype(np.int8))
    starts = np.flatnonzero(changes == 1)
    ends = np.flatnonzero(changes == -1)
    for start, end in zip(starts, ends):
        if end - start > max_run:
            cleaned[start:end] = False
    return cleaned


def _overlaps_any_head(
    component_x: float,
    component_y: float,
    component_w: float,
    component_h: float,
    heads: list[NoteHead],
    clearance: float,
) -> bool:
    """墨迹块与其它符头的外接框（外扩 clearance）是否重叠。"""
    for other in heads:
        if (
            component_x < other.x + other.width / 2.0 + clearance
            and component_x + component_w > other.x - other.width / 2.0 - clearance
            and component_y < other.y + other.height / 2.0 + clearance
            and component_y + component_h > other.y - other.height / 2.0 - clearance
        ):
            return True
    return False


def _has_accidental_candidate(
    arr: np.ndarray,
    head: NoteHead,
    heads: list[NoteHead],
    deg: float,
    page_cut: float,
) -> bool:
    """符头左侧窗口里有没有"像临时记号"的独立墨迹块（SP-05）。

    横线（谱线、加线、横梁、休止横条）先按"长横线像素"抹掉；剩下的墨迹做连通域，
    只认尺寸像升降号、纵向对齐符头、不贴窗口左边界、且不与任何已检出符头重叠的块。
    这样连音弧、符干、邻音、滑音斜线都不会被误当成临时记号。
    """
    left_edge = head.x - head.width / 2.0
    height, width = arr.shape
    x0 = max(0, int(np.floor(left_edge - _ACCIDENTAL_LEFT_FAR_DEG * deg)))
    x1 = min(width, int(np.ceil(left_edge - _ACCIDENTAL_LEFT_NEAR_DEG * deg)))
    y0 = max(0, int(np.floor(head.y - _ACCIDENTAL_DY_DEG * deg)))
    y1 = min(height, int(np.ceil(head.y + _ACCIDENTAL_DY_DEG * deg)))
    if x1 <= x0 or y1 <= y0:
        return False

    # 扫描页的纸色底纹很亮但不是墨迹：取窗口局部背景亮度的一半作为"墨迹"阈值，
    # 同时不松于页面自适应阈值。
    window = arr[y0:y1, x0:x1]
    if window.size == 0:
        return False
    local_cut = min(page_cut, _ACCIDENTAL_CONTRAST * float(np.median(window)))

    # 判断横线要看窗口左右各 2 格的跨度，所以先取一段更宽的图。
    span = int(round(_ACCIDENTAL_LINE_SPAN_DEG * deg))
    ext_x0 = max(0, x0 - span)
    ext_x1 = min(width, x1 + span)
    dark = arr[y0:y1, ext_x0:ext_x1] < local_cut
    max_run = _ACCIDENTAL_MAX_WIDTH_DEG * deg
    for row in range(dark.shape[0]):
        dark[row] = _clean_lines(dark[row], int(max_run))

    window_dark = dark[:, x0 - ext_x0 : x1 - ext_x0]
    if window_dark.size == 0:
        return False
    count, _labels, stats, centroids = cv2.connectedComponentsWithStats(
        window_dark.astype(np.uint8), connectivity=8
    )
    min_width = _ACCIDENTAL_MIN_WIDTH_DEG * deg
    max_width = _ACCIDENTAL_MAX_WIDTH_DEG * deg
    min_height = _ACCIDENTAL_MIN_HEIGHT_DEG * deg
    max_height = _ACCIDENTAL_MAX_HEIGHT_DEG * deg
    min_area = _ACCIDENTAL_MIN_AREA_DEG2 * deg * deg
    max_center_dy = _ACCIDENTAL_CENTER_DY_DEG * deg
    clearance = _ACCIDENTAL_HEAD_CLEARANCE_DEG * deg
    for label in range(1, count):
        block_x, block_y, block_w, block_h, block_area = stats[label]
        if not (min_width <= block_w <= max_width):
            continue
        if not (min_height <= block_h <= max_height):
            continue
        if block_area < min_area:
            continue
        if block_x <= 0 or block_x + block_w >= window_dark.shape[1]:
            continue  # 贴窗口左右边界：是被切了一半的邻音/符干/连音弧
        if abs(centroids[label][1] + y0 - head.y) > max_center_dy:
            continue
        if _overlaps_any_head(
            float(block_x + x0),
            float(block_y + y0),
            float(block_w),
            float(block_h),
            heads,
            clearance,
        ):
            continue
        return True
    return False


def read_system(
    arr: np.ndarray,
    system: System,
    key_signatures: list[KeySignature],
    clef_transpose: int,
    deg: float | None = None,
) -> list[MeasurePitchSet]:
    """把五线谱带上的符头读成逐小节的发声音高候选（SP-01..SP-05）。

    `arr` 是灰度图（与 `System` 同一坐标系）；`deg` 不传时由 `staffLines` 反算。
    每个 `MeasureBox` 都交一条 `MeasurePitchSet`（空小节也交），方便逐盒对账。
    """
    if deg is None:
        inferred = _infer_deg(system)
        if inferred is None:
            return [MeasurePitchSet(measure=box.index, notes=(), pitches=()) for box in system.measures]
        deg = inferred

    page_cut = adaptive_cut(arr)
    heads = find_noteheads(arr, system, deg)
    staff_lines = [float(line) for line in system.staffLines]

    notes_by_measure: dict[int, list[StaffNote]] = {box.index: [] for box in system.measures}
    for head in heads:
        measure = _measure_of(head.x, system)
        if measure is None:
            continue
        step = step_of(head.y, staff_lines)
        key = _effective_key(key_signatures, measure)

        if _has_accidental_candidate(arr, head, heads, deg, page_cut):
            # SP-05：可能是临时记号，本版不识别，abstain（step 仍保留，位置本身是确定的）。
            evidence = _EVIDENCE_ACCIDENTAL
            pitch = None
        elif key is None:
            evidence = _EVIDENCE_NO_KEY
            pitch = None
        else:
            alterations = key_alterations(key)
            if alterations is None:
                evidence = _EVIDENCE_UNKNOWN_KEY
                pitch = None
            elif step is None:
                evidence = _EVIDENCE_OFF_GRID
                pitch = None
            else:
                evidence = _EVIDENCE_OK
                pitch = sounding_of_step(step, alterations, clef_transpose)

        notes_by_measure[measure].append(
            StaffNote(
                measure=measure,
                x=float(head.x),
                y=float(head.y),
                step=step,
                pitch=pitch,
                filled=head.filled,
                evidence=evidence,
            )
        )

    result: list[MeasurePitchSet] = []
    for box in system.measures:
        notes = tuple(sorted(notes_by_measure[box.index], key=lambda note: note.x))
        pitches = tuple(sorted(note.pitch for note in notes if note.pitch is not None))
        result.append(MeasurePitchSet(measure=box.index, notes=notes, pitches=pitches))
    return result
