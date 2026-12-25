#!/usr/bin/env python3
"""CP5-C 真实页签名阈值研究（dev-only；不改产品/模板/truth/expected）。

用途：为 T21/T29 的 key vs 临时号/休止/算拍号判别提供真实页测量证据。仅使用
`build/tmp/seq_probe` 的 skeleton dump + purified 页（skeleton 坐标基准），以及
night_dancer / tenshi 的 purified+skeleton 对照；真实裁片不进入模板/验证集资产。

测量项：
- 接受的 key 候选（signature_glyphs kind=key, confidence>=0.5）：字形 tight bbox、宽高 deg、
  fill、相对 top staff line 的 bbox 中心偏移、BLSME key/rest 原型分数（1px 容差 binary F1，
  简化参考分数，非 C++ 内核）、右侧同-y head-like 的 gap/gap_width/dy/宽高/fill；
- true key cluster（night 27 / tenshi 33，2♭）：宽高/纵向范围、右侧 head-like gap、key→time gap；
- 选定 header 区域的列 run 扫描（parade 2♯/4/4、aitsura 4/4、go_go 4♭/2♯）：key cluster 宽与
  key→time gap；aitsura 的 time glyph 当前未被接受，仅记录图像 run。

运行：
  .venv\\Scripts\\python.exe tools\\real_signature_measure.py
输出：build/tmp/real_sig_study/real_signature_measure.json
"""
from __future__ import annotations

import argparse
import csv
import json
import statistics
from collections import Counter
from pathlib import Path
from typing import Any

import cv2
import numpy as np
from PIL import Image

ROOT = Path(__file__).resolve().parents[1]
SEQ_PROBE = ROOT / "build/tmp/seq_probe"
ASSESSMENT = ROOT / "assessment"
PROTO_DIR = ROOT / "build/tmp/font_study/clef_acc_templates/prototypes"
REST_DIR = ROOT / "build/tmp/font_study/templates"
OUT_DIR = ROOT / "build/tmp/real_sig_study"

INK_THRESHOLD = 160
LINE_PAD_PX = 2
HEAD_MIN_WIDTH_DEG = 0.75
HEAD_MAX_WIDTH_DEG = 1.4
HEAD_MIN_HEIGHT_DEG = 0.4
HEAD_MAX_HEIGHT_DEG = 1.15
HEAD_MAX_DY_DEG = 0.65
HEAD_MIN_FILL = 0.25
ATTACHED_GAP_DEG = 1.2

TRUE_SOURCES = [
    {
        "label": "night_dancer",
        "expected_unit": "P/bass/night_dancer",
        "skeleton": "build/tmp/staff_fixtures/P/night_dancer/dump/skeleton/skeleton.json",
        "purify": "build/tmp/staff_fixtures/P/night_dancer/dump/purify",
    },
    {
        "label": "tenshi_ni_fureta_yo",
        "expected_unit": "V/bass/tenshi_ni_fureta_yo",
        "skeleton": "build/tmp/t21_probe/tenshi_ni_fureta_yo/dump/skeleton/skeleton.json",
        "purify": "build/tmp/purify_perf_next/validate/base/tenshi_ni_fureta_yo/dump/purify",
    },
]

# header run 扫描：page/system 按 skeleton system 的 page(0 起) 与 index(1 起)；page 文件 = page+1。
HEADER_SCANS = [
    {
        "label": "parade_p1_s1",
        "skeleton": "build/tmp/seq_probe/parade_yorushika/dump/skeleton/skeleton.json",
        "purify": "build/tmp/seq_probe/parade_yorushika/dump/purify",
        "page": 0,
        "system": 1,
    },
    {
        "label": "aitsura_p1_s1",
        "skeleton": "build/tmp/seq_probe/aitsura_zenin_dousoukai/dump/skeleton/skeleton.json",
        "purify": "build/tmp/seq_probe/aitsura_zenin_dousoukai/dump/purify",
        "page": 0,
        "system": 1,
    },
    {
        "label": "go_go_p1_s1",
        "skeleton": "build/tmp/t21_probe/go_go_maniac/dump/skeleton/skeleton.json",
        "purify": "build/tmp/p_geometry_perf/final2_dumps/runs/P/go_go_maniac/dump/purify",
        "page": 0,
        "system": 1,
    },
    {
        "label": "go_go_p2_s10",
        "skeleton": "build/tmp/t21_probe/go_go_maniac/dump/skeleton/skeleton.json",
        "purify": "build/tmp/p_geometry_perf/final2_dumps/runs/P/go_go_maniac/dump/purify",
        "page": 1,
        "system": 10,
    },
    {
        "label": "night_p1_s1",
        "skeleton": "build/tmp/staff_fixtures/P/night_dancer/dump/skeleton/skeleton.json",
        "purify": "build/tmp/staff_fixtures/P/night_dancer/dump/purify",
        "page": 0,
        "system": 1,
    },
]

# bass clef key-signature 标准位置（相对 top staff line，单位 = 行距 deg）。
# sharp：bbox 中心≈音位；flat：bbox 中心≈音位−0.52deg（go_go 真 4♭/2♯ 标定）。
KEY_BBOX_OFFSETS = {
    ("bass", "sharp"): [1.0, 2.5, 0.5, 2.0, 3.5, 1.5, 3.0],
    ("bass", "flat"): [2.48, 0.98, 2.98, 1.48, -0.02, 1.98, 0.48],
    ("treble", "sharp"): [0.0, 1.5, -0.5, 1.0, 2.5, 0.5, 2.0],
    ("treble", "flat"): [1.48, -0.02, 1.98, 0.48, 2.48, 0.98, 2.98],
}


def _read_json(path: Path) -> dict[str, Any]:
    return json.loads(path.read_text(encoding="utf-8"))


def _staff_row(skeleton: dict[str, Any], system_index: int) -> dict[str, Any]:
    system = next(item for item in skeleton["systems"] if item["index"] == system_index)
    row = next(item for item in system["rows"] if item.get("kind") == "staff")
    return {"system": system, "row": row}


def _load_page(purify_dir: Path, page_1based: int) -> np.ndarray:
    path = purify_dir / f"page_{page_1based:03d}.purified.png"
    return np.asarray(Image.open(path).convert("L"))


def _clean_staff_lines(mask: np.ndarray, lines: list[float], y_origin: int) -> np.ndarray:
    out = mask.copy()
    for ly in lines:
        row = int(round(ly)) - y_origin
        if 0 <= row < out.shape[0]:
            out[max(0, row - LINE_PAD_PX):min(out.shape[0], row + LINE_PAD_PX + 1), :] = False
    return out


# ---------------------------------------------------------------------------
# BLSME 原型参考分数（简化 F1；非 C++ 内核）
# ---------------------------------------------------------------------------


def _canonical(mask: np.ndarray) -> np.ndarray:
    ys, xs = np.nonzero(mask)
    if len(ys) == 0:
        return np.zeros((128, 128), dtype=bool)
    crop = mask[ys.min():ys.max() + 1, xs.min():xs.max() + 1]
    scale = 112.0 / max(crop.shape)
    nw = max(1, int(round(crop.shape[1] * scale)))
    nh = max(1, int(round(crop.shape[0] * scale)))
    resized = cv2.resize(crop.astype(np.uint8), (nw, nh), interpolation=cv2.INTER_NEAREST) > 0
    out = np.zeros((128, 128), dtype=bool)
    top = (128 - nh) // 2
    left = (128 - nw) // 2
    out[top:top + nh, left:left + nw] = resized
    return out


def _f1(a: np.ndarray, b: np.ndarray) -> float:
    kernel = np.ones((3, 3), np.uint8)
    da = cv2.dilate(a.astype(np.uint8), kernel) > 0
    db = cv2.dilate(b.astype(np.uint8), kernel) > 0
    precision = float((a & db).sum()) / max(1, int(a.sum()))
    recall = float((b & da).sum()) / max(1, int(b.sum()))
    return 2 * precision * recall / (precision + recall) if precision + recall else 0.0


def _load_prototypes() -> list[tuple[str, str, np.ndarray]]:
    assets = [
        ("sharp", "sharp_0.png", PROTO_DIR),
        ("flat", "flat_0.png", PROTO_DIR),
        ("flat", "flat_1.png", PROTO_DIR),
        ("natural", "natural_0.png", PROTO_DIR),
        ("natural", "natural_1.png", PROTO_DIR),
        ("quarter_rest", "quarter_rest_mean_0.png", REST_DIR),
        ("quarter_rest", "quarter_rest_mean_1.png", REST_DIR),
        ("eighth_rest", "eighth_rest_mean_0.png", REST_DIR),
        ("eighth_rest", "eighth_rest_mean_1.png", REST_DIR),
    ]
    protos: list[tuple[str, str, np.ndarray]] = []
    for kind, name, base in assets:
        path = base / name
        if not path.is_file():
            raise SystemExit(f"missing template prototype: {path}")
        mask = np.asarray(Image.open(path).convert("L")) < 160
        protos.append((kind, name, _canonical(mask)))
    return protos


def _template_scores(canvas: np.ndarray, protos: list[tuple[str, str, np.ndarray]]) -> dict[str, float]:
    scores: dict[str, list[float]] = {}
    for kind, _name, proto in protos:
        scores.setdefault(kind, []).append(_f1(canvas, proto))
    return {kind: round(max(values), 3) for kind, values in scores.items()}


# ---------------------------------------------------------------------------
# key 候选几何
# ---------------------------------------------------------------------------


def _right_components(image: np.ndarray, *, gx1: int, gy0: int, gy1: int,
                      lines: list[float], deg: float) -> list[dict[str, Any]]:
    cy = (gy0 + gy1) / 2.0
    top = lines[0]
    rx0 = gx1 + 1
    rx1 = min(image.shape[1], gx1 + int(round(11 * deg)))
    ry0 = max(0, int(top - 2 * deg))
    ry1 = min(image.shape[0], int(lines[4] + 2 * deg))
    mask = image[ry0:ry1, rx0:rx1] < INK_THRESHOLD
    mask = _clean_staff_lines(mask, lines, ry0)
    closed = cv2.morphologyEx(mask.astype(np.uint8), cv2.MORPH_CLOSE,
                              np.ones((5, 3), np.uint8))
    count, _labels, stats, _centroids = cv2.connectedComponentsWithStats(closed, 8)
    comps: list[dict[str, Any]] = []
    for i in range(1, count):
        x, y, w, h, area = (int(v) for v in stats[i])
        if area < 20:
            continue
        comps.append({
            "gap_deg": (rx0 + x - gx1) / deg,
            "width_deg": w / deg,
            "height_deg": h / deg,
            "dy_deg": (ry0 + y + h / 2.0 - cy) / deg,
            "fill": area / max(1, w * h),
            "x0_px": rx0 + x,
            "y0_px": ry0 + y,
            "area_px": area,
        })
    comps.sort(key=lambda item: item["gap_deg"])
    return comps


def _pick_head(comps: list[dict[str, Any]]) -> dict[str, Any] | None:
    candidates = [
        item for item in comps
        if HEAD_MIN_WIDTH_DEG <= item["width_deg"] <= HEAD_MAX_WIDTH_DEG
        and HEAD_MIN_HEIGHT_DEG <= item["height_deg"] <= HEAD_MAX_HEIGHT_DEG
        and abs(item["dy_deg"]) <= HEAD_MAX_DY_DEG
        and item["fill"] >= HEAD_MIN_FILL
    ]
    return min(candidates, key=lambda item: item["gap_deg"]) if candidates else None


def _measure_candidate(unit: str, glyph: dict[str, Any], skeleton: dict[str, Any],
                       purify_dir: Path, protos: list[tuple[str, str, np.ndarray]],
                       expected_meta: dict[str, Any]) -> dict[str, Any]:
    staff_info = _staff_row(skeleton, glyph["system"])
    system = staff_info["system"]
    lines = staff_info["row"]["lines"]
    deg = float(system["deg"])
    image = _load_page(purify_dir, glyph["page"])
    x0, y0, x1, y1 = (int(v) for v in glyph["box"])
    crop = image[y0:y1, x0:x1] < INK_THRESHOLD
    ys, xs = np.nonzero(crop)
    if len(ys) == 0:
        raise SystemExit(f"no ink in key box {unit} m{glyph['measure']}")
    gx0 = x0 + int(xs.min())
    gx1 = x0 + int(xs.max()) + 1
    gy0 = y0 + int(ys.min())
    gy1 = y0 + int(ys.max()) + 1
    top = lines[0]
    spacing = (lines[4] - top) / 4.0
    cy = (gy0 + gy1) / 2.0
    width_deg = (gx1 - gx0) / deg
    height_deg = (gy1 - gy0) / deg
    offset = (cy - top) / spacing

    cleaned = _clean_staff_lines(crop, lines, y0)
    scores = _template_scores(_canonical(cleaned), protos)
    key_kind = max(("sharp", "flat", "natural"), key=lambda name: scores[name])
    key_score = max(scores["sharp"], scores["flat"], scores["natural"])
    rest_score = max(scores["quarter_rest"], scores["eighth_rest"])
    comps = _right_components(image, gx1=gx1, gy0=gy0, gy1=gy1, lines=lines, deg=deg)
    head = _pick_head(comps)

    expected_staff = expected_meta["tracks"][0]["staves"][0]
    expected_clef = expected_staff["clef"]
    expected_fifths = expected_staff["key"]["fifths"]
    expected_changes = [c["measure"] for c in expected_staff["key_changes"]]
    positions = KEY_BBOX_OFFSETS.get((expected_clef, key_kind))
    nearest: dict[str, Any] | None = None
    if positions:
        residuals = [(abs(offset - pos), index, pos) for index, pos in enumerate(positions)]
        residual, index, pos = min(residuals)
        nearest = {
            "index": index,
            "standard_offset_deg": pos,
            "residual_deg": round(residual, 3),
            "valid_first_in_c": index == 0 and residual <= 0.20,
            "position_ok": residual <= 0.20,
        }
    return {
        "unit": unit,
        "measure": glyph["measure"],
        "page": glyph["page"],
        "system": glyph["system"],
        "box": glyph["box"],
        "confidence": glyph["confidence"],
        "actual_fifths": glyph.get("fifths"),
        "expected_key_fifths": expected_fifths,
        "expected_key_change_measures": expected_changes,
        "is_expected_key_change": glyph["measure"] in expected_changes,
        "deg": deg,
        "width_deg": round(width_deg, 3),
        "height_deg": round(height_deg, 3),
        "glyph_fill": round(float(crop.sum()) / crop.size, 3),
        "bbox_center_offset": round(offset, 3),
        "top_line": top,
        "staff_lines": lines,
        "template_scores": scores,
        "template_top_kind": key_kind,
        "key_score": key_score,
        "rest_score": rest_score,
        "head": {k: (round(v, 3) if isinstance(v, float) else v) for k, v in head.items()}
        if head else None,
        "right_components": [
            {k: (round(v, 3) if isinstance(v, float) else v) for k, v in item.items()}
            for item in comps[:6]
        ],
        "position": nearest,
    }


# ---------------------------------------------------------------------------
# true key clusters（night / tenshi）
# ---------------------------------------------------------------------------


def _measure_true_source(spec: dict[str, Any]) -> dict[str, Any]:
    skeleton_path = ROOT / spec["skeleton"]
    purify_dir = ROOT / spec["purify"]
    if not skeleton_path.is_file() or not purify_dir.is_dir():
        return {"label": spec["label"], "available": False,
                "missing": [str(skeleton_path), str(purify_dir)]}
    skeleton = _read_json(skeleton_path)
    meta = skeleton["meta"]
    keys = [g for g in meta["signature_glyphs"] if g["kind"] == "key"]
    times = [g for g in meta["signature_glyphs"] if g["kind"] == "time"]
    records: list[dict[str, Any]] = []
    for glyph in keys:
        staff_info = _staff_row(skeleton, glyph["system"])
        system = staff_info["system"]
        lines = staff_info["row"]["lines"]
        deg = float(system["deg"])
        image = _load_page(purify_dir, glyph["page"])
        x0, y0, x1, y1 = (int(v) for v in glyph["box"])
        crop = image[y0:y1, x0:x1] < INK_THRESHOLD
        ys, xs = np.nonzero(crop)
        gx0 = x0 + int(xs.min())
        gx1 = x0 + int(xs.max()) + 1
        gy0 = y0 + int(ys.min())
        gy1 = y0 + int(ys.max()) + 1
        top = lines[0]
        spacing = (lines[4] - top) / 4.0
        cy = (gy0 + gy1) / 2.0
        comps = _right_components(image, gx1=gx1, gy0=gy0, gy1=gy1, lines=lines, deg=deg)
        head = _pick_head(comps)
        same_page_times = [t for t in times
                           if t["system"] == glyph["system"] and t["page"] == glyph["page"]]
        time_fact: dict[str, Any] | None = None
        if same_page_times:
            time_glyph = same_page_times[0]
            tx0, ty0, tx1, ty1 = (int(v) for v in time_glyph["box"])
            time_fact = {
                "time_box": time_glyph["box"],
                "key_to_time_gap_deg": round((tx0 - gx1) / deg, 3),
                "key_to_time_dy_deg": round(((ty0 + ty1) / 2.0 - cy) / deg, 3),
            }
        records.append({
            "label": spec["label"],
            "measure": glyph["measure"],
            "page": glyph["page"],
            "system": glyph["system"],
            "box": glyph["box"],
            "fifths": glyph.get("fifths"),
            "confidence": glyph["confidence"],
            "deg": deg,
            "width_deg": round((gx1 - gx0) / deg, 3),
            "height_deg": round((gy1 - gy0) / deg, 3),
            "above_top_line_deg": round((top - gy0) / deg, 3),
            "below_top_line_deg": round((gy1 - top) / deg, 3),
            "top_line": top,
            "staff_lines": lines,
            "head": {k: (round(v, 3) if isinstance(v, float) else v) for k, v in head.items()}
            if head else None,
            "time": time_fact,
            "right_components": [
                {k: (round(v, 3) if isinstance(v, float) else v) for k, v in item.items()}
                for item in comps[:5]
            ],
        })
    return {"label": spec["label"], "available": True, "key_clusters": records}


# ---------------------------------------------------------------------------
# header column-run 扫描
# ---------------------------------------------------------------------------


def _scan_header_runs(spec: dict[str, Any]) -> dict[str, Any]:
    skeleton_path = ROOT / spec["skeleton"]
    purify_dir = ROOT / spec["purify"]
    if not skeleton_path.is_file() or not purify_dir.is_dir():
        return {"label": spec["label"], "available": False}
    skeleton = _read_json(skeleton_path)
    system = next(item for item in skeleton["systems"] if item["index"] == spec["system"])
    staff_row = next(item for item in system["rows"] if item.get("kind") == "staff")
    lines = staff_row["lines"]
    deg = float(system["deg"])
    top = lines[0]
    spacing = (lines[4] - top) / 4.0
    image = _load_page(purify_dir, spec["page"] + 1)
    clefs = [g for g in skeleton["meta"]["signature_glyphs"]
             if g["kind"] == "clef" and g["system"] == spec["system"]
             and g["page"] == spec["page"] + 1]
    if not clefs:
        return {"label": spec["label"], "available": False, "reason": "no clef glyph"}
    clef_x1 = int(clefs[0]["box"][2])
    x0 = max(0, int(clef_x1 - 1.5 * deg))
    x1 = min(image.shape[1], int(clef_x1 + 18 * deg))
    y0 = max(0, int(top - 2 * deg))
    y1 = min(image.shape[0], int(lines[4] + 2 * deg))
    reg = image[y0:y1, x0:x1] < INK_THRESHOLD
    reg = _clean_staff_lines(reg, lines, y0)
    columns = reg.sum(axis=0)
    runs: list[dict[str, Any]] = []
    start: int | None = None
    for index, count in enumerate(columns):
        if count >= 2 and start is None:
            start = index
        if (count < 2 or index == len(columns) - 1) and start is not None:
            end = index if count < 2 else index + 1
            if end - start >= 2:
                sub = reg[:, start:end]
                ys = np.nonzero(sub.any(axis=1))[0]
                runs.append({
                    "x0_px": x0 + start,
                    "x1_px": x0 + end,
                    "width_deg": round((end - start) / deg, 2),
                    "height_deg": round((ys.max() - ys.min() + 1) / deg, 2),
                    "bbox_center_offset": round((y0 + (ys.min() + ys.max() + 1) / 2 - top) / spacing, 2),
                    "ink_px": int(sub.sum()),
                })
            start = None
    return {"label": spec["label"], "available": True, "page": spec["page"] + 1,
            "system": spec["system"], "deg": deg, "staff_lines": lines,
            "clef_box": clefs[0]["box"], "runs": runs}


# ---------------------------------------------------------------------------
# 汇总
# ---------------------------------------------------------------------------


def _range(values: list[float]) -> dict[str, float] | None:
    if not values:
        return None
    return {"min": round(min(values), 3), "median": round(statistics.median(values), 3),
            "max": round(max(values), 3), "n": len(values)}


def _summarize(candidates: list[dict[str, Any]],
               true_sources: list[dict[str, Any]]) -> dict[str, Any]:
    attached = [item for item in candidates
                if item["head"] is not None
                and item["head"]["gap_deg"] <= ATTACHED_GAP_DEG]
    wide = [item for item in candidates if item["width_deg"] > 2.5]
    rest_like = [item for item in candidates if item["rest_score"] > item["key_score"]]
    hollow = [item for item in attached if item["head"]["fill"] <= 0.55]
    solid = [item for item in attached if item["head"]["fill"] >= 0.65]
    attached_by_key_kind = Counter(item["template_top_kind"] for item in attached)
    offset_bins: Counter = Counter()
    for item in attached:
        if item["template_top_kind"] in ("sharp", "flat"):
            offset_bins[(item["template_top_kind"], round(item["bbox_center_offset"] * 2) / 2)] += 1
    first_valid = [
        item for item in attached
        if item["position"] is not None and item["position"]["valid_first_in_c"]
    ]
    non_first = [
        item for item in attached
        if item["template_top_kind"] in ("sharp", "flat")
        and item["position"] is not None
        and not item["position"]["valid_first_in_c"]
    ]
    true_summary: dict[str, Any] = {}
    for source in true_sources:
        if not source.get("available"):
            true_summary[source["label"]] = {"available": False}
            continue
        clusters = source["key_clusters"]
        head_gaps = [c["head"]["gap_deg"] for c in clusters if c["head"] is not None]
        time_gaps = [c["time"]["key_to_time_gap_deg"] for c in clusters if c["time"]]
        time_dys = [c["time"]["key_to_time_dy_deg"] for c in clusters if c["time"]]
        true_summary[source["label"]] = {
            "key_clusters": len(clusters),
            "width_deg": _range([c["width_deg"] for c in clusters]),
            "height_deg": _range([c["height_deg"] for c in clusters]),
            "above_top_line_deg": _range([c["above_top_line_deg"] for c in clusters]),
            "below_top_line_deg": _range([c["below_top_line_deg"] for c in clusters]),
            "head_gap_deg": _range(head_gaps),
            "head_gap_missing": len(clusters) - len(head_gaps),
            "key_to_time_gap_deg": _range(time_gaps),
            "key_to_time_dy_deg": _range(time_dys),
        }
    return {
        "total_accepted_key_candidates": len(candidates),
        "units_with_candidates": dict(Counter(item["unit"] for item in candidates)),
        "confidence_counts": dict(Counter(str(item["confidence"]) for item in candidates)),
        "template_top_kind": dict(Counter(item["template_top_kind"] for item in candidates)),
        "attached_head_like": len(attached),
        "attached_gap_deg": _range([item["head"]["gap_deg"] for item in attached]),
        "attached_gap_over_glyph_width": _range(
            [item["head"]["gap_deg"] / item["width_deg"] for item in attached]),
        "attached_dy_deg": _range([item["head"]["dy_deg"] for item in attached]),
        "attached_head_width_deg": _range([item["head"]["width_deg"] for item in attached]),
        "attached_head_height_deg": _range([item["head"]["height_deg"] for item in attached]),
        "attached_hollow_fill": _range([item["head"]["fill"] for item in hollow]),
        "attached_hollow_count": len(hollow),
        "attached_solid_fill": _range([item["head"]["fill"] for item in solid]),
        "attached_solid_count": len(solid),
        "wide_clusters": [
            {"unit": item["unit"], "measure": item["measure"], "width_deg": item["width_deg"],
             "height_deg": item["height_deg"], "glyph_fill": item["glyph_fill"],
             "template_scores": item["template_scores"], "head_gap_deg":
             item["head"]["gap_deg"] if item["head"] else None}
            for item in wide
        ],
        "rest_like": [
            {"unit": item["unit"], "measure": item["measure"], "width_deg": item["width_deg"],
             "height_deg": item["height_deg"], "glyph_fill": item["glyph_fill"],
             "bbox_center_offset": item["bbox_center_offset"],
             "rest_score": item["rest_score"], "key_score": item["key_score"],
             "template_scores": item["template_scores"],
             "head_gap_deg": item["head"]["gap_deg"] if item["head"] else None}
            for item in rest_like
        ],
        "attached_by_key_kind": dict(attached_by_key_kind),
        "attached_bbox_offset_bins": {
            f"{kind}@{offset:+.1f}": count for (kind, offset), count in sorted(offset_bins.items())
        },
        "attached_first_position_valid_in_c": [
            {"unit": item["unit"], "measure": item["measure"], "kind": item["template_top_kind"],
             "offset": item["bbox_center_offset"], "head_gap_deg": item["head"]["gap_deg"],
             "head_dy_deg": item["head"]["dy_deg"], "head_fill": item["head"]["fill"]}
            for item in first_valid
        ],
        "attached_first_position_count": len(first_valid),
        "attached_non_first_position_count": len(non_first),
        "true_key_clusters": true_summary,
    }


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out", type=Path, default=OUT_DIR)
    args = parser.parse_args(argv)
    protos = _load_prototypes()

    unit_reports: dict[str, Any] = {}
    candidates: list[dict[str, Any]] = []
    for unit_dir in sorted(path for path in SEQ_PROBE.iterdir() if path.is_dir()):
        unit = unit_dir.name
        skeleton_path = unit_dir / "dump/skeleton/skeleton.json"
        purify_dir = unit_dir / "dump/purify"
        if not skeleton_path.is_file() or not purify_dir.is_dir():
            continue
        skeleton = _read_json(skeleton_path)
        expected_path = ASSESSMENT / "P" / "bass" / unit / "expected/skeleton.json"
        expected = _read_json(expected_path)
        expected_meta = expected["meta"]
        meta = skeleton["meta"]
        unit_reports[unit] = {
            "expected_key": expected_meta["tracks"][0]["staves"][0]["key"],
            "expected_key_changes": expected_meta["tracks"][0]["staves"][0]["key_changes"],
            "expected_time_signatures": expected_meta["time_signatures"],
            "actual_key": meta.get("key"),
            "actual_key_changes": meta.get("key_changes", []),
            "actual_time_signatures": meta.get("time_signatures", []),
            "accepted_key_glyphs": sum(
                1 for g in meta.get("signature_glyphs", [])
                if g.get("kind") == "key" and g.get("confidence", 0) >= 0.5),
        }
        for glyph in meta.get("signature_glyphs", []):
            if glyph.get("kind") != "key" or glyph.get("confidence", 0) < 0.5:
                continue
            record = _measure_candidate(unit, glyph, skeleton, purify_dir, protos, expected_meta)
            candidates.append(record)
            unit_reports[unit].setdefault("candidates", []).append(
                {"measure": record["measure"], "box": record["box"],
                 "top_kind": record["template_top_kind"], "key_score": record["key_score"],
                 "rest_score": record["rest_score"],
                 "gap_deg": record["head"]["gap_deg"] if record["head"] else None,
                 "dy_deg": record["head"]["dy_deg"] if record["head"] else None,
                 "head_fill": record["head"]["fill"] if record["head"] else None})

    true_sources = [_measure_true_source(spec) for spec in TRUE_SOURCES]
    header_scans = [_scan_header_runs(spec) for spec in HEADER_SCANS]
    payload = {
        "schema_version": 1,
        "name": "aiaomr-real-signature-measure",
        "method": {
            "ink_threshold_gray_lt": INK_THRESHOLD,
            "staff_line_mask_pad_px": LINE_PAD_PX,
            "right_window_deg": 11,
            "head_like_filter": {
                "width_deg": [HEAD_MIN_WIDTH_DEG, HEAD_MAX_WIDTH_DEG],
                "height_deg": [HEAD_MIN_HEIGHT_DEG, HEAD_MAX_HEIGHT_DEG],
                "abs_dy_deg_max": HEAD_MAX_DY_DEG,
                "fill_min": HEAD_MIN_FILL,
            },
            "attached_gap_deg_max": ATTACHED_GAP_DEG,
            "template_score": "1px-tolerant binary F1 vs BLSME T01 key + B1 rest prototypes (simplified reference, not C++ kernel)",
            "key_bbox_offsets_relative_top_line_deg": {
                f"{clef}_{kind}": offsets for (clef, kind), offsets in KEY_BBOX_OFFSETS.items()
            },
            "note": "real crops only measured/visualized; no real crop enters templates/validation assets",
        },
        "seq_probe_units": unit_reports,
        "key_candidates": candidates,
        "true_key_sources": true_sources,
        "header_scans": header_scans,
        "summary": _summarize(candidates, true_sources),
    }
    args.out.mkdir(parents=True, exist_ok=True)
    out_path = args.out / "real_signature_measure.json"
    out_path.write_text(json.dumps(payload, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
    csv_path = args.out / "key_candidates.csv"
    fields = [
        "unit", "measure", "page", "system", "box", "confidence", "width_deg", "height_deg",
        "glyph_fill", "bbox_center_offset", "template_top_kind", "key_score", "rest_score",
        "head_gap_deg", "head_gap_over_glyph_width", "head_dy_deg", "head_width_deg",
        "head_height_deg", "head_fill", "position_index", "position_residual_deg",
        "valid_first_in_c", "nearest_right_gap_deg",
    ]
    with csv_path.open("w", newline="", encoding="utf-8") as handle:
        writer = csv.DictWriter(handle, fieldnames=fields)
        writer.writeheader()
        for item in candidates:
            head = item["head"] or {}
            position = item["position"] or {}
            row = {
                "unit": item["unit"],
                "measure": item["measure"],
                "page": item["page"],
                "system": item["system"],
                "box": str(item["box"]),
                "confidence": item["confidence"],
                "width_deg": item["width_deg"],
                "height_deg": item["height_deg"],
                "glyph_fill": item["glyph_fill"],
                "bbox_center_offset": item["bbox_center_offset"],
                "template_top_kind": item["template_top_kind"],
                "key_score": item["key_score"],
                "rest_score": item["rest_score"],
                "head_gap_deg": head.get("gap_deg", ""),
                "head_gap_over_glyph_width": (
                    round(head["gap_deg"] / item["width_deg"], 3) if head else ""),
                "head_dy_deg": head.get("dy_deg", ""),
                "head_width_deg": head.get("width_deg", ""),
                "head_height_deg": head.get("height_deg", ""),
                "head_fill": head.get("fill", ""),
                "position_index": position.get("index", ""),
                "position_residual_deg": position.get("residual_deg", ""),
                "valid_first_in_c": position.get("valid_first_in_c", ""),
                "nearest_right_gap_deg": (
                    item["right_components"][0]["gap_deg"] if item["right_components"] else ""),
            }
            writer.writerow(row)
    print(f"units={len(unit_reports)} candidates={len(candidates)} "
          f"true_sources={sum(1 for s in true_sources if s.get('available'))} "
          f"header_scans={sum(1 for s in header_scans if s.get('available'))}")
    print(f"wrote {out_path}")
    print(f"wrote {csv_path}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
