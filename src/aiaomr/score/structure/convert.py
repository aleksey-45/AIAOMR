"""检测器输出 → 结构候选的数据转换（只读；不改检测器、不跑旧决策）。

检测器没有的分数/框一律写 None 并记入 evidence/`UNAVAILABLE`，不伪造；坐标可加
`y_offset` 从谱带坐标平移到页面坐标。几何判据的常量优先复用检测器已登记值。

code-health: 本模块是实现体；对外稳定 import 面见 `adapters.py`。
"""

from __future__ import annotations

from dataclasses import dataclass, field

import numpy as np

from ...kernel.contracts import System
from ..locate.staff.beam_geometry import Beam
from ..locate.staff.dots import DotMark
from ..locate.staff.flags import FlagMark
from ..locate.staff.head_candidates import NoteHead
from ..locate.staff.rest_types import RestMark
from ..locate.staff.stem_model import Stem
from ..staff.grid import measure_of
from .candidates import (
    TIE_RECONSTRUCT_DY_DEG,
    TIE_RECONSTRUCT_GAP_DEG,
    BBox,
    BeamSegmentCandidate,
    DotCandidate,
    FlagCandidate,
    HeadCandidate,
    RestCandidate,
    StemCandidate,
    TabBlockCandidate,
    TieCandidate,
    make_id,
)

#: 检测器明确给不出的数据项（写进 dump/judgements 汇报，不静默当 0）。
UNAVAILABLE = (
    "head:margin",
    "stem:score",
    "beam_segment:score",
    "rest:score",
    "dot:score",
    "tie_arc:bbox",
    "tie_arc:margin",
    "tab_block:technique_edges",
    "chord:beat",
    "accidental:node",
)


@dataclass
class TabInputs:
    """TAB 数字块与机器字形标签（运行期 `TabFacts` / 离线 `tab-geometry.json` 的公共视图）。"""

    blocks_by_measure: dict[int, list[dict]] = field(default_factory=dict)
    labels_by_measure: dict[int, list] = field(default_factory=dict)


def _shift_bbox(bbox: BBox, y_offset: float) -> BBox:
    return (bbox[0], bbox[1] + y_offset, bbox[2], bbox[3] + y_offset)


def head_candidates(
    notes: list[NoteHead], system: System, *, y_offset: float = 0.0
) -> list[HeadCandidate]:
    """符头输出 → 候选：NCC 分保留；检测器没有 top1-top2 margin（记不可得）。"""
    candidates: list[HeadCandidate] = []
    for index, note in enumerate(notes):
        fill = "fill_unknown" if note.filled is None else (
            "filled" if note.filled else "hollow")
        bbox = (note.x - note.width / 2.0, note.y - note.height / 2.0 + y_offset,
                note.x + note.width / 2.0, note.y + note.height / 2.0 + y_offset)
        candidates.append(HeadCandidate(
            id=make_id("head", index), measure=measure_of(note.x, system),
            bbox=bbox, score=float(note.score), margin=None,
            evidence=("notehead_ncc", fill, "margin_unavailable"), filled=note.filled))
    return candidates


def stem_candidates(
    stems: list[Stem], system: System, *, y_offset: float = 0.0
) -> list[StemCandidate]:
    """符干输出 → 候选：没有分数；`head_ids` 保留多符头（和弦共享干）。"""
    candidates: list[StemCandidate] = []
    for index, stem in enumerate(stems):
        half = max(stem.thickness / 2.0, 0.5)
        candidates.append(StemCandidate(
            id=make_id("stem", index), measure=measure_of(stem.x, system),
            bbox=(stem.x - half, stem.top + y_offset, stem.x + half, stem.bottom + y_offset),
            score=None, margin=None,
            evidence=("stem_geometry", f"direction:{stem.direction}", "score_unavailable"),
            x=float(stem.x), thickness=float(stem.thickness), direction=stem.direction,
            head_ids=tuple(make_id("head", head_index) for head_index in stem.head_indices)))
    return candidates


def beam_candidates(
    beams: list[Beam], system: System, *, y_offset: float = 0.0
) -> list[BeamSegmentCandidate]:
    """横梁输出 → 梁段候选：`layer` 仍是旧检测器逐梁判据，P2 组级层数投票在
    `beam_groups` 另算（不改检测器）。"""
    return [
        BeamSegmentCandidate(
            id=make_id("beam_segment", index),
            measure=measure_of((beam.x0 + beam.x1) / 2.0, system),
            bbox=_shift_bbox((beam.x0, beam.top, beam.x1, beam.bottom), y_offset),
            score=None, margin=None,
            evidence=("beam_geometry", f"layer:{beam.layer}", "score_unavailable"),
            layer=int(beam.layer),
            stem_ids=tuple(make_id("stem", stem_index) for stem_index in beam.stems))
        for index, beam in enumerate(beams)
    ]


def flag_candidates(
    flags: list[FlagMark], stems: list[Stem], system: System, *, y_offset: float = 0.0
) -> list[FlagCandidate]:
    """符尾输出 → 候选：钩数可能 abstain；分数是墨密度分（未校准，只作排序）。"""
    candidates: list[FlagCandidate] = []
    for index, mark in enumerate(flags):
        if not 0 <= mark.stem < len(stems):
            continue
        proof = ["flag_mark", "ink_density_score"]
        proof.append("hooks_unknown" if mark.hooks is None else f"hooks:{mark.hooks}")
        candidates.append(FlagCandidate(
            id=make_id("flag", index), measure=measure_of(stems[mark.stem].x, system),
            bbox=_shift_bbox(mark.bbox, y_offset), score=float(mark.score), margin=None,
            evidence=tuple(proof), stem_id=make_id("stem", mark.stem), hooks=mark.hooks))
    return candidates


def rest_candidates(
    rests: list[RestMark], system: System, *, y_offset: float = 0.0
) -> list[RestCandidate]:
    """休止输出 → 候选：检测器没有分数，类别/钩数原样保留。"""
    return [
        RestCandidate(
            id=make_id("rest", index),
            measure=measure_of(rest.x + rest.width / 2.0, system),
            bbox=_shift_bbox((rest.x, rest.y, rest.x + rest.width, rest.y + rest.height),
                             y_offset),
            score=None, margin=None,
            evidence=(f"rest_kind:{rest.kind}", "score_unavailable"),
            rest_kind=rest.kind, hooks=rest.hooks, dots=rest.dots)
        for index, rest in enumerate(rests)
    ]


def _anchor_of(heads: list[NoteHead], rests: list[RestMark], kind: str, index: int):
    items = heads if kind == "head" else rests
    if not 0 <= index < len(items):
        return None
    return items[index]


def dot_candidates(
    dots: list[DotMark], heads: list[NoteHead], rests: list[RestMark], system: System,
    *, y_offset: float = 0.0,
) -> list[DotCandidate]:
    """附点输出 → 候选：锚点保留检测器给出的宿主；检测器没有字形分数。"""
    candidates: list[DotCandidate] = []
    for index, mark in enumerate(dots):
        anchor = _anchor_of(heads, rests, mark.anchor, mark.anchor_index)
        if anchor is None:
            continue
        anchor_x = anchor.x if mark.anchor == "head" else anchor.x + anchor.width / 2.0
        candidates.append(DotCandidate(
            id=make_id("dot", index), measure=measure_of(anchor_x, system),
            bbox=_shift_bbox(mark.bbox, y_offset), score=None, margin=None,
            evidence=("dot_geometry", f"count:{mark.count}", "score_unavailable"),
            anchor_kind=mark.anchor,
            anchor_id=make_id(mark.anchor, mark.anchor_index), count=int(mark.count)))
    return candidates


def tie_candidates(
    tied_scores: dict[int, float], heads: list[NoteHead], system: System, deg: float,
    *, y_offset: float = 0.0,
) -> list[TieCandidate]:
    """tie 后半集合 → `tie_arc` 候选：from 只在几何候选唯一时重建，否则记 ambiguous。

    `score` 用弧线采样命中分（`find_ties_scored`）；弧线 bbox 检测器仍不提供 →
    写 None 并记 `arc_bbox_unavailable`。`y_offset` 只为与其他转换签名一致。
    """
    del y_offset
    if deg <= 0:
        return []
    dy_limit = TIE_RECONSTRUCT_DY_DEG * deg
    min_gap = TIE_RECONSTRUCT_GAP_DEG[0] * deg
    max_gap = TIE_RECONSTRUCT_GAP_DEG[1] * deg
    ordered = sorted(range(len(heads)), key=lambda item: (heads[item].x, item))
    candidates: list[TieCandidate] = []
    for order_position, head_index in enumerate(ordered):
        if head_index not in tied_scores:
            continue
        to_head = heads[head_index]
        sources = [
            other for other in ordered[:order_position]
            if min_gap <= to_head.x - heads[other].x <= max_gap
            and abs(heads[other].y - to_head.y) <= dy_limit
        ]
        from_id = make_id("head", sources[-1]) if len(sources) == 1 else None
        proof = ["tie_pair",
                 "from_unique" if from_id is not None else f"from_ambiguous:{len(sources)}",
                 "arc_bbox_unavailable"]
        candidates.append(TieCandidate(
            id=make_id("tie_arc", len(candidates)),
            measure=measure_of(to_head.x, system), bbox=None,
            score=float(tied_scores[head_index]), margin=None,
            evidence=tuple(proof), from_head_id=from_id,
            to_head_id=make_id("head", head_index)))
    return candidates


def _label_fields(label) -> dict:
    """机器字形标签：运行期是 `BlockValue`，离线 artifact 是 dict；缺省返回空。"""
    if label is None:
        return {}
    if isinstance(label, dict):
        return label
    return {
        "labels": getattr(label, "labels", ()),
        "value": getattr(label, "value", None),
        "mute": getattr(label, "mute", False),
        "score": getattr(label, "score", None),
        "margin": getattr(label, "margin", None),
    }


def _tab_line_y(tab_lines: tuple[float, ...], line_number: int) -> float | None:
    if not 1 <= line_number <= len(tab_lines):
        return None
    return tab_lines[line_number - 1]


def tab_inputs(tab) -> TabInputs | None:
    """运行期 `TabFacts` / 离线 `tab-geometry.json` / 多遍元组 → 合并 `TabInputs`。

    传序列时逐项合并、后者覆盖前者（read 链的 pass2 块可能只覆盖部分小节，pass1 补齐；
    两遍的块来自同一几何扫描，逐小节列表顺序一致，标签可以按小节对齐）。
    """
    if tab is None:
        return None
    if isinstance(tab, (list, tuple)):
        merged = TabInputs()
        for item in tab:
            part = tab_inputs(item)
            if part is None:
                continue
            merged.blocks_by_measure.update(part.blocks_by_measure)
            merged.labels_by_measure.update(part.labels_by_measure)
        return merged

    def field(snake: str, camel: str):
        value = getattr(tab, snake, None)
        if value is None and isinstance(tab, dict):
            value = tab.get(camel)
        return value

    blocks = field("blocks_by_measure", "blocksByMeasure") or {}
    labels = field("machine_labels_by_measure", "machineLabelsByMeasure") or {}
    return TabInputs(
        {int(key): list(value) for key, value in blocks.items()},
        {int(key): list(value) for key, value in labels.items()},
    )


def tab_candidates(tab: TabInputs, system: System) -> list[TabBlockCandidate]:
    """TAB 数字块 → 候选：弦号/品数/闷音/括号连音 + 机器字形 score/margin。"""
    tab_lines = tuple(float(line) for line in system.tabLines)
    spacing = float(np.median(np.diff(tab_lines))) if len(tab_lines) >= 2 else 0.0
    candidates: list[TabBlockCandidate] = []
    for measure in sorted(tab.blocks_by_measure):
        labels = tab.labels_by_measure.get(measure) or []
        for block_index, block in enumerate(tab.blocks_by_measure[measure]):
            label = labels[block_index] if block_index < len(labels) else None
            fields = _label_fields(label)
            proof = ["tab_glyph"]
            if label is None:
                proof.append("label_abstain")
            line_y = _tab_line_y(tab_lines, int(block.get("string", 0)))
            if line_y is None:
                bbox = None
                proof.append("tab_line_unavailable")
            else:
                bbox = (float(block["xLeft"]), line_y - spacing / 2.0,
                        float(block["xRight"]), line_y + spacing / 2.0)
            candidates.append(TabBlockCandidate(
                id=make_id("tab_block", len(candidates)), measure=int(measure),
                bbox=bbox, score=fields.get("score"), margin=fields.get("margin"),
                evidence=tuple(proof), string=int(block["string"]),
                fret=fields.get("value"), mute=bool(fields.get("mute", False)),
                tied=bool(block.get("tied", False))))
    return candidates
