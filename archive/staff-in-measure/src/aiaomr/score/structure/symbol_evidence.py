"""P4-evidence-wire：class-5 read 后处理的证据图审核位（只读，不补音、不改 IR）。

按系统跑一遍只读检测链（与 task-26 pilot 同口径：`ink.observe` 归一化 + 页级 cut +
整带 TAB 扫描），用 `symbol_evidence.build_graph/evaluate` 产出 missing_head 候选与
credibility 统计。**只写审核/召回位**（`judgements.readEvidence` + `read.evidence`
事件计数），不改变 IR accepted beats、不改变 `read.parse` 决策。

口径来源：`out/tmp/p4-fix/evidence-graph/REPORT.md`（pilot：雨爱 8、SWM 16 个
missing_head 候选，R-20 只补回 0/1）。class-3 不接线（调用点在 `cli/stage_read`）。
"""

from __future__ import annotations

from dataclasses import dataclass, field
from types import SimpleNamespace

import numpy as np

from ...kernel.contracts import PageSet
from ..locate.ink import observe
from ..locate.page import detection_gray
from ..locate.staff.symbol_evidence import build_graph, evaluate
from ..locate.tab.digit_read import crop_layout, scan_blocks_in_crop
from ..verify.onset_anchor import calibrate_offset, onsets_of_blocks
from .adapters import extract_system_candidates, system_band
from .graph import MAX_EDGES_PER_SYSTEM, MAX_NODES_PER_SYSTEM

#: 每系统 missing_head 审核位上限（超出截断并计数；审核位不是召回列表，防单页爆炸）。
MAX_MISSING_PER_SYSTEM = 64
#: 每页最多建图系统数（超限整系统跳过并计数，保证单页成本有上限）。
MAX_SYSTEMS_PER_PAGE = 128
#: 图规模超过符号图既有 caps 的系统跳过建图（沿用 graph.py 的节点/边上限）。
NODE_CAP = MAX_NODES_PER_SYSTEM
EDGE_CAP = MAX_EDGES_PER_SYSTEM

#: 事件/判据 schema 版本（只加字段，不改既有字段）。
READ_EVIDENCE_VERSION = 1


@dataclass(frozen=True)
class MissingHead:
    """一个 missing_head 审核位：页面坐标 + TAB 锚 + 所属系统/小节。"""

    system: int
    page: int
    measure: int | None
    x: float
    y: float
    tab_x: float
    reason: str

    def as_dict(self) -> dict:
        return {
            "system": self.system, "page": self.page, "measure": self.measure,
            "x": round(float(self.x), 1), "y": round(float(self.y), 1),
            "tabX": round(float(self.tab_x), 1), "reason": self.reason,
        }


@dataclass(frozen=True)
class SystemEvidence:
    """一个系统的证据图统计 + missing_head 审核位（确定性顺序）。"""

    system: int
    page: int
    nodes: int
    edges: int
    penalties: int
    low_credibility: int
    rounds: int
    converged: bool
    x_offset: float
    missing: tuple[MissingHead, ...] = ()
    missing_total: int = 0
    missing_digits: int = 0
    penalty_reasons: dict = field(default_factory=dict)

    def as_dict(self) -> dict:
        return {
            "system": self.system, "page": self.page, "systemNodes": self.nodes,
            "edges": self.edges, "penalties": self.penalties,
            "lowCredibility": self.low_credibility, "rounds": self.rounds,
            "converged": self.converged, "xOffset": round(float(self.x_offset), 2),
            "missingHeads": len(self.missing),
            "missingDigits": self.missing_digits,
            "penaltyReasons": dict(sorted(self.penalty_reasons.items())),
        }


@dataclass(frozen=True)
class ReadEvidence:
    """一次 read 证据过程的产物：逐系统统计 + missing_head 审核位 + 截断计数。"""

    systems: tuple[SystemEvidence, ...] = ()
    truncated: dict = field(default_factory=dict)

    @property
    def missing_heads(self) -> tuple[MissingHead, ...]:
        return tuple(item for system in self.systems for item in system.missing)

    def stats(self) -> dict:
        """`read.evidence` 事件计数（确定性、无节点明细）。"""
        reasons: dict[str, int] = {}
        rounds: dict[str, int] = {}
        for system in self.systems:
            for missing in system.missing:
                reasons[missing.reason] = reasons.get(missing.reason, 0) + 1
            rounds[str(system.rounds)] = rounds.get(str(system.rounds), 0) + 1
        return {
            "version": READ_EVIDENCE_VERSION,
            "systems": len(self.systems),
            "missingHeads": len(self.missing_heads),
            "missingByReason": dict(sorted(reasons.items())),
            "missingDigits": sum(system.missing_digits for system in self.systems),
            "penalties": sum(system.penalties for system in self.systems),
            "lowCredibility": sum(system.low_credibility for system in self.systems),
            "convergedSystems": sum(1 for system in self.systems if system.converged),
            "rounds": dict(sorted(rounds.items())),
            "truncated": dict(sorted(self.truncated.items())),
        }

    def payload(self) -> dict:
        """`judgements.readEvidence`（只加字段；missingHeads 是审核位明细）。"""
        payload = self.stats()
        payload["missingHeads"] = [item.as_dict() for item in self.missing_heads]
        payload["systemsDetail"] = [system.as_dict() for system in self.systems]
        return payload


def _index_of(candidate_id: str) -> int | None:
    suffix = str(candidate_id).rsplit(":", 1)[-1]
    return int(suffix) if suffix.isdigit() else None


def _bbox_of(candidate) -> tuple[float, float, float, float]:
    return tuple(float(value) for value in candidate.bbox)


def _symbols_of(candidates) -> SimpleNamespace:
    """结构候选 → symbol_evidence 需要的符号命名空间（确定性顺序、只读）。"""
    heads = []
    for head in candidates.heads:
        x0, y0, x1, y1 = _bbox_of(head)
        heads.append(SimpleNamespace(x=(x0 + x1) / 2.0, y=(y0 + y1) / 2.0,
                                     width=x1 - x0, height=y1 - y0,
                                     filled=head.filled, score=head.score))
    stems = []
    for stem in candidates.stems:
        x0, y0, x1, y1 = _bbox_of(stem)
        indices = tuple(index for index in
                        (_index_of(cid) for cid in stem.head_ids) if index is not None)
        stems.append(SimpleNamespace(x=(x0 + x1) / 2.0, top=y0, bottom=y1,
                                     thickness=x1 - x0, head_indices=indices))
    beams = []
    for beam in candidates.beam_segments:
        x0, y0, x1, y1 = _bbox_of(beam)
        indices = tuple(index for index in
                        (_index_of(cid) for cid in beam.stem_ids) if index is not None)
        beams.append(SimpleNamespace(x0=x0, x1=x1, top=y0, bottom=y1, stems=indices))
    flags = []
    for flag in candidates.flags:
        box = flag.bbox
        flags.append(SimpleNamespace(
            hooks=flag.hooks,
            stem=_index_of(flag.stem_id) if flag.stem_id else None,
            bbox=_bbox_of(flag) if box else (0.0, 0.0, 0.0, 0.0),
            ink_bbox=None))
    rests = []
    for rest in candidates.rests:
        x0, y0, x1, y1 = _bbox_of(rest)
        rests.append(SimpleNamespace(x=x0, y=y0, width=x1 - x0, height=y1 - y0,
                                     kind=rest.rest_kind, hooks=rest.hooks))
    tied = set()
    for tie in candidates.ties:
        target = _index_of(tie.to_head_id) if tie.to_head_id else None
        if target is not None:
            tied.add(target)
    return SimpleNamespace(heads=heads, stems=stems, beams=beams, flags=flags,
                           rests=rests, tied_heads=frozenset(sorted(tied)))


def _dots_of(candidates) -> list:
    dots = []
    for dot in candidates.dots:
        box = dot.bbox
        dots.append(SimpleNamespace(
            anchor=dot.anchor_kind,
            anchor_index=_index_of(dot.anchor_id) if dot.anchor_id else -1,
            bbox=_bbox_of(dot) if box else (0.0, 0.0, 0.0, 0.0)))
    return dots


def _onsets_of_system(gray: np.ndarray, system) -> list:
    """整带 TAB 扫描 → 系统内攻击 onset（pilot 口径；页面 x 坐标）。"""
    deg = float(system.deg)
    top = max(0, int(float(system.y0) - 2.0 * deg))
    bottom = min(int(gray.shape[0]), int(float(system.tabY1) + 2.0 * deg))
    if bottom <= top:
        return []
    crop = gray[top:bottom]
    layout = crop_layout(system, (0.0, float(top), float(gray.shape[1]), float(bottom)),
                         image_width=int(gray.shape[1]))
    blocks = scan_blocks_in_crop(crop, layout, len(system.tabLines))
    by_measure: dict[int, list[dict]] = {}
    for block in blocks:
        x = float((block.left + block.right) / 2.0)
        for box in system.measures:
            if float(box.x0) <= x < float(box.x1):
                by_measure.setdefault(int(box.index), []).append(
                    {"x": x, "string": int(block.string), "tied": bool(block.tied)})
                break
    return onsets_of_blocks(by_measure, deg)


def _measure_of(x: float, system) -> int | None:
    for box in system.measures:
        if float(box.x0) <= float(x) < float(box.x1):
            return int(box.index)
    return None


def graph_of_candidates(candidates, onsets, deg: float):
    """候选 + TAB 攻击 onset → (graph, result, x_offset)；确定性、不改输入。"""
    symbols = _symbols_of(candidates)
    x_offset = calibrate_offset(onsets, [head.x for head in symbols.heads], float(deg))
    graph = build_graph(symbols, dots=_dots_of(candidates), tab_onsets=onsets,
                        deg=float(deg), x_offset=x_offset)
    return graph, evaluate(graph), float(x_offset)


def system_evidence_of(candidates, onsets, deg: float, *, system_id: int, page: int,
                     system) -> SystemEvidence:
    graph, result, x_offset = graph_of_candidates(candidates, onsets, deg)
    missing: list[MissingHead] = []
    missing_digits = 0
    for item in result.missing:
        if item.kind == "missing_digit":
            missing_digits += 1
            continue
        if item.kind != "missing_head":
            continue
        missing.append(MissingHead(
            system=int(system_id), page=int(page),
            measure=_measure_of(float(item.tab_x or item.x), system),
            x=float(item.x), y=float(getattr(system, "y0", 0.0)),
            tab_x=float(item.tab_x or item.x), reason=str(item.reason)))
    missing.sort(key=lambda entry: (entry.tab_x, entry.x))
    return SystemEvidence(
        system=int(system_id), page=int(page), nodes=len(graph.nodes),
        edges=len(graph.edges), penalties=len(result.penalties),
        low_credibility=len(result.low_credibility()), rounds=int(result.rounds),
        converged=bool(result.converged), x_offset=x_offset,
        missing=tuple(missing[:MAX_MISSING_PER_SYSTEM]),
        missing_total=len(missing), missing_digits=missing_digits,
        penalty_reasons=dict(result.stats()["penaltyReasons"]))


def _page_gray(image) -> np.ndarray:
    if hasattr(image, "convert"):
        return detection_gray(image)
    array = np.asarray(image)
    return array if array.ndim == 2 else array[..., 0]


def collect_read_evidence(pageset: PageSet, images: list) -> ReadEvidence:
    """页集 + 页图 → 逐系统证据图与 missing_head 审核位（class-5 read 后处理用）。

    只读：不调模型、不写 IR、不改任何输入；每页一次灰度/归一化/cut，逐系统建图；
    节点/边超 `NODE_CAP`/`EDGE_CAP`、系统数超 `MAX_SYSTEMS_PER_PAGE` 或单系统审核位
    超 `MAX_MISSING_PER_SYSTEM` 时截断并计数（写进 `truncated`）。
    """
    systems: list[SystemEvidence] = []
    truncated: dict = {"systems": 0, "missingHeads": 0}
    for page_number, (page, image) in enumerate(zip(pageset.pages, images), start=1):
        deg = float(page.deg)
        if deg <= 0 or not page.systems:
            continue
        gray = _page_gray(image)
        observation = observe(gray)
        normalized, cut = observation.normalized(), observation.cut
        for system in page.systems[:MAX_SYSTEMS_PER_PAGE]:
            view = system_band(normalized, system, deg)
            if view is None:
                continue
            candidates = extract_system_candidates(view, deg, cut=cut, tab=None)
            nodes = (len(candidates.heads) + len(candidates.stems)
                     + len(candidates.beam_segments) + len(candidates.flags)
                     + len(candidates.rests) + len(candidates.dots))
            if nodes > NODE_CAP:
                truncated["systems"] += 1
                continue
            onsets = _onsets_of_system(gray, system)
            evidence = system_evidence_of(candidates, onsets, deg,
                                        system_id=int(system.id), page=page_number,
                                        system=system)
            if evidence.edges > EDGE_CAP:
                truncated["systems"] += 1
                continue
            if evidence.missing_total > len(evidence.missing):
                truncated["missingHeads"] += evidence.missing_total - len(evidence.missing)
            systems.append(evidence)
        extra = len(page.systems) - MAX_SYSTEMS_PER_PAGE
        if extra > 0:
            truncated["systems"] += extra
    return ReadEvidence(systems=tuple(systems), truncated=truncated)


def evidence_payload(evidence: ReadEvidence | None) -> dict | None:
    """`judgements.readEvidence` 载荷；没有证据过程（class-3/未接线）返回 None。"""
    return None if evidence is None else evidence.payload()


def evidence_stats(evidence: ReadEvidence | None) -> dict | None:
    """`read.evidence` 事件的 data；没有证据过程返回 None。"""
    return None if evidence is None else evidence.stats()
