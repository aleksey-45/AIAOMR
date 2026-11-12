"""系统谱带裁切 + 检测器串联 → 结构候选（只读；不改检测器、不跑旧决策）。

`extract_system_candidates` 按 read 链同样的顺序跑一遍几何检测器（休止先出 → 符头 →
符干 → 横梁 → 符尾 → 横梁裁决休止 → tie → 附点），转换交给 `convert.py`。

code-health: 本模块是实现体；对外稳定 import 面见 `adapters.py`。
"""

from __future__ import annotations

from dataclasses import dataclass

import numpy as np

from ...kernel.contracts import System
from ..locate.staff.beam_detect import find_beams
from ..locate.staff.dots import find_dots
from ..locate.staff.flags import find_flags
from ..locate.staff.head_candidates import find_noteheads
from ..locate.staff.rest_types import exclusion_boxes
from ..locate.staff.rests import find_rests, settle_rests
from ..locate.staff.stem_detect import find_stems
from ..locate.staff.ties import find_ties_scored
from ..rhythm_second_opinion_cache import SECOND_OPINION_BAND_DEG
from .candidates import SystemCandidates
from .convert import (
    UNAVAILABLE,
    TabInputs,
    beam_candidates,
    dot_candidates,
    flag_candidates,
    head_candidates,
    rest_candidates,
    stem_candidates,
    tab_candidates,
    tie_candidates,
)


@dataclass(frozen=True)
class BandView:
    """系统谱带裁片：数组 + 平移到带坐标系的 `System` + 原系统 TAB 弦线（带坐标）。"""

    array: np.ndarray
    system: System
    y_top: float
    tab_lines: tuple[float, ...] = ()


def system_band(arr: np.ndarray, system: System, deg: float) -> BandView | None:
    """裁系统谱带到谱线上下各 8 格（同 read 链口径）；TAB 区在带下方，不参与五线谱检测。"""
    staff = [float(line) for line in system.staffLines]
    if len(staff) < 2 or deg <= 0:
        return None
    y_top = max(0, int(np.floor(staff[0] - SECOND_OPINION_BAND_DEG * deg)))
    y_bottom = min(arr.shape[0], int(np.ceil(staff[-1] + SECOND_OPINION_BAND_DEG * deg)) + 1)
    if system.tabLines:
        y_bottom = min(y_bottom, int(np.floor(system.tabY0)) - 1)
    if y_bottom <= y_top:
        return None
    band = arr[y_top:y_bottom, :]
    shifted = [line - y_top for line in staff]
    sub_system = System(
        id=system.id, page=system.page, y0=shifted[0], y1=shifted[-1],
        staffLines=shifted, tabY0=float(band.shape[0]), tabY1=float(band.shape[0]),
        tabLines=[], measures=list(system.measures),
        headerX0=system.headerX0, headerX1=system.headerX1,
    )
    tab_lines = tuple(float(line) - y_top for line in system.tabLines)
    return BandView(array=band, system=sub_system, y_top=float(y_top), tab_lines=tab_lines)


def _tabs_of_system(tab: TabInputs, system: System) -> TabInputs:
    """只保留该系统小节框里的 TAB 块（多系统页每个系统各取一份）。"""
    wanted = {box.index for box in system.measures}
    return TabInputs(
        {measure: blocks for measure, blocks in tab.blocks_by_measure.items()
         if measure in wanted},
        {measure: labels for measure, labels in tab.labels_by_measure.items()
         if measure in wanted},
    )


def extract_system_candidates(
    view: BandView, deg: float, *, cut: float | None = None,
    tab: TabInputs | None = None,
) -> SystemCandidates:
    """一个系统带 → 候选集：检测器顺序与 read 链一致，输出只读候选（不写 IR/不决策）。"""
    arr, system = view.array, view.system
    rests = find_rests(arr, system, deg, cut=cut)
    exclude = exclusion_boxes(rests)
    heads = find_noteheads(arr, system, deg, exclude=exclude, cut=cut)
    stems = find_stems(arr, system, deg, heads, cut=cut)
    beams = find_beams(arr, system, deg, stems, cut=cut)
    flags = find_flags(arr, system, deg, stems, beams, cut=cut)
    settled = settle_rests(rests, heads, stems, beams, deg)
    tied_scores = find_ties_scored(arr, system, deg, heads, stems, cut=cut)
    dots = find_dots(arr, system, deg, heads, rests=settled, stems=stems,
                     beams=beams, flags=flags, cut=cut)
    tab_system = system.model_copy(update={"tabLines": list(view.tab_lines)})
    tab_blocks = (tab_candidates(_tabs_of_system(tab, system), tab_system)
                  if tab is not None else [])
    candidates = SystemCandidates(
        heads=head_candidates(heads, system, y_offset=view.y_top),
        stems=stem_candidates(stems, system, y_offset=view.y_top),
        beam_segments=beam_candidates(beams, system, y_offset=view.y_top),
        flags=flag_candidates(flags, stems, system, y_offset=view.y_top),
        rests=rest_candidates(settled, system, y_offset=view.y_top),
        dots=dot_candidates(dots, heads, settled, system, y_offset=view.y_top),
        ties=tie_candidates(tied_scores, heads, system, deg),
        tab_blocks=tab_blocks,
        unavailable=UNAVAILABLE,
    )
    candidates.stats = {
        "heads": len(candidates.heads),
        "stems": len(candidates.stems),
        "beamSegments": len(candidates.beam_segments),
        "flags": len(candidates.flags),
        "rests": len(candidates.rests),
        "dots": len(candidates.dots),
        "ties": len(candidates.ties),
        "tabBlocks": len(candidates.tab_blocks),
    }
    return candidates
