"""统一 V/P audit + stitch evaluation harness（"正常方案" Phase 0，不改检测算法）。

输入：
- dump root（`<root>/<unit>/dump/{measure,staff,purify,skeleton}`，由 CLI `--until measure --dump` 产生）；
- truth：`assessment/<class>/<unit>/truth/audit_truth.json` 与 `stitch_truth.json`（小集标注）。

输出：
- per-unit audit 指标：candidate site precision/recall/F1（对 truth 标注）、归一化
  unexplained_ink_rate / site_rate_per_100_symbols / attachment_ratio / explained_coverage
  （优先用 C++ audit.summary，缺失时用 truth 现场计算）、按 kind/guess/benign 分类计数；
- per-unit stitch 指标（V row-mode）：row precision/recall/F1、merge precision、
  unmerged correctness、unique rows（actual vs expected）、按 relation 明细；
- 聚合：按 unit / domain（P_scan / V_video / V_row）/ split（dev / holdout）。

holdout 约定：`HOLDOUT_UNITS` 内的单元只做 test 评估，不参与调参；调参只看 dev split。
用法：
    python -m aiaomr_assess.eval_harness --dump-root build/tmp/eval_runs \
        --json-out build/tmp/eval_harness.json --md-out build/tmp/eval_harness.md
"""
from __future__ import annotations

import argparse
import json
import re
from collections import Counter
from pathlib import Path
from typing import Any

from . import audit_truth as audit_truth_mod
from . import measure as measure_mod
from . import stitch_truth as stitch_truth_mod

ROOT = Path(__file__).resolve().parents[2]
ASSESSMENT = ROOT / "assessment"

# holdout：只 test，不调参（unit-level；新 V 曲目默认先放 holdout，稳定后才进 dev）。
# 第二/第三首 holdout 由用户指定：stay_with_me、yuai（da_shi 保留第一 holdout）。
HOLDOUT_UNITS = ("da_shi_sui_xiong_kou", "stay_with_me", "yuai")
DEV_UNITS = ("kletka", "night_dancer", "old_man_and_sea", "staff_gallery",
             "hanabi", "parade", "yuai", "stay_with_me")

HARNESS_SCHEMA_VERSION = 1
_MERGE_RE = re.compile(
    r"merged partial row frame (\d+) band (\d+) .*?\+ frame (\d+) band (\d+)")
_COVERED_RE = re.compile(
    r"partial row frame (\d+) band (\d+) covered by complete row frame (\d+) band (\d+)")
_DUPLICATE_RE = re.compile(
    r"frame (\d+) band (\d+) duplicate of frame (\d+) band (\d+)")
_UNMERGED_RE = re.compile(r"unmerged partial row frame (\d+) band (\d+)")


def split_of(unit: str) -> str:
    return "holdout" if unit in HOLDOUT_UNITS else "dev"


def domain_of(unit_manifest: dict[str, Any] | None,
              purify_report: dict[str, Any] | None) -> str:
    """评估域：P scan / V video（按帧序拼接）/ V row（视频行模式）。"""
    cls = str((unit_manifest or {}).get("class") or "")
    if cls == "P":
        return "P_scan"
    codes = {str(warning.get("code")) for warning in
             (purify_report or {}).get("warnings") or []}
    if any(code.startswith("row_") for code in codes):
        return "V_row"
    return "V_video"


def _iou(left: list[int], right: list[int]) -> float:
    if len(left) != 4 or len(right) != 4:
        return 0.0
    x0 = max(left[0], right[0])
    y0 = max(left[1], right[1])
    x1 = min(left[2], right[2])
    y1 = min(left[3], right[3])
    if x1 <= x0 or y1 <= y0:
        return 0.0
    inter = (x1 - x0) * (y1 - y0)
    area_left = max(1, (left[2] - left[0]) * (left[3] - left[1]))
    area_right = max(1, (right[2] - right[0]) * (right[3] - right[1]))
    return inter / float(area_left + area_right - inter)


def _ratio(numerator: int, denominator: int) -> float | None:
    return (numerator / denominator) if denominator else None


def _f1(precision: float | None, recall: float | None) -> float | None:
    if precision is None or recall is None or (precision + recall) == 0:
        return None
    return 2 * precision * recall / (precision + recall)


def _audit_candidate_ink(candidate: dict[str, Any]) -> float:
    try:
        return float(candidate.get("area", 0) or 0) * float(
            candidate.get("ink_ratio", 0.0) or 0.0)
    except (TypeError, ValueError):
        return 0.0


def _sha256_file(path: Path) -> str | None:
    try:
        import hashlib
        return hashlib.sha256(Path(path).read_bytes()).hexdigest()
    except OSError:
        return None


def dump_hashes(dump_dir: Path, kind: str) -> dict[str, Any]:
    """固定 detection dump 身份：相关文件的 sha256 + 合并 hash（M3 只比较 dump 差异）。"""
    dump_dir = Path(dump_dir)
    files = ["measure/measure.json", "skeleton/skeleton.json", "staff/staff.json"]
    if kind == "audit":
        files.append("measure/audit.json")
    else:
        files.extend(["purify/report.json", "purify/stitch_assembly.json"])
    hashes: dict[str, str] = {}
    for relative in files:
        digest = _sha256_file(dump_dir / relative)
        if digest is not None:
            hashes[relative] = digest
    canonical = "\n".join(f"{name}:{digest}" for name, digest in sorted(hashes.items()))
    combined = None
    if canonical:
        import hashlib
        combined = hashlib.sha256(canonical.encode()).hexdigest()
    return {"sha256": combined, "files": hashes}


def _bbox_center(bbox: list[int]) -> tuple[float, float]:
    return ((bbox[0] + bbox[2]) / 2.0, (bbox[1] + bbox[3]) / 2.0)


def _content_match(annotation: dict[str, Any], candidates: list[dict[str, Any]],
                   used: set[int]) -> int | None:
    """bbox IoU 失配时的内容证据回退：同 guess + area 相近 + 中心距 ≤60px。"""
    content = annotation.get("content")
    if not isinstance(content, dict):
        return None
    guess = content.get("guess") or annotation.get("guess")
    area = content.get("area")
    bbox = annotation.get("bbox")
    if not guess or not isinstance(bbox, list):
        return None
    center = _bbox_center([int(value) for value in bbox])
    best: tuple[float, int] | None = None
    for ordinal, candidate in enumerate(candidates):
        if ordinal in used or candidate.get("guess") != guess:
            continue
        candidate_bbox = candidate.get("bbox")
        if not isinstance(candidate_bbox, list):
            continue
        if area is not None:
            try:
                if not (0.5 * float(area) <= float(candidate.get("area", 0))
                        <= 2.0 * float(area)):
                    continue
            except (TypeError, ValueError):
                continue
        candidate_center = _bbox_center([int(value) for value in candidate_bbox])
        distance = ((center[0] - candidate_center[0]) ** 2
                    + (center[1] - candidate_center[1]) ** 2) ** 0.5
        if distance <= 60.0 and (best is None or distance < best[0]):
            best = (distance, ordinal)
    return best[1] if best is not None else None


def evaluate_audit(dump_dir: Path, truth: dict[str, Any],
                   unit_manifest: dict[str, Any] | None = None,
                   purify_report: dict[str, Any] | None = None) -> dict[str, Any]:
    """audit 指标：truth 标注的候选 site 级 P/R/F1 + label-aware/legacy raw P + 归一化指标。

    匹配口径（task-45）：bbox IoU≥0.3 或 candidate 内容证据（guess+area±+中心距），
    不依赖 candidate_ref 序号；允许 truth 只标注部分候选（未标注候选只进 legacy raw FP）。
    label-aware precision：benign 标注的 site 不计 FP（它们是已解释噪声）；unknown 与未标注
    候选不进入 label-aware 分母。legacy raw precision：所有非 TP 候选（benign/unknown/未标注）都算 FP。
    """
    measure_dir = Path(dump_dir) / "measure"
    unit = str(truth.get("unit") or "")
    domain = str(truth.get("domain") or domain_of(unit_manifest, purify_report))
    result: dict[str, Any] = {
        "kind": "audit", "unit": unit, "domain": domain, "split": split_of(unit),
        "truth_present": True, "sampled_cells": len(truth.get("sampled_cells") or []),
    }
    try:
        audit = measure_mod.load_audit_dump(measure_dir)
    except measure_mod.AuditDumpError as exc:
        result.update({"audit_present": False, "skipped": True,
                       "reason": f"audit.json 不可解析: {exc}"})
        return result
    result["audit_present"] = audit is not None
    if audit is None:
        result.update({"skipped": True, "reason": "audit.json 缺失"})
        return result
    # task-80：C++ audit 已删除 uncovered candidate/site 检测（candidates 恒空）。
    # 此时真值 P/R 无法计算（会变成假 FN/假 FP），必须显式 skipped 并保留像素指标。
    summary = audit.summary or {}
    if bool(summary.get("candidates_removed", False)):
        result.update({
            "audit_present": True,
            "skipped": True,
            "reason": "audit_candidates_removed",
            "truth_annotations_skipped": len(truth.get("annotations") or []),
            "audit_total_candidates": 0,
            "sites_total": 0,
            "tp": None,
            "fp_benign": None,
            "fp_unknown": None,
            "fp_other": None,
            "fn": None,
            "unknown": 0,
            "precision": None,
            "precision_label_aware": None,
            "precision_legacy_raw": None,
            "recall": None,
            "f1": None,
            "normalized": {
                "unexplained_ink_rate": summary.get("unexplained_ink_rate"),
                "site_rate_per_100_symbols": summary.get("site_rate_per_100_symbols"),
                "attachment_ratio": summary.get("attachment_ratio"),
                "explained_coverage": summary.get("explained_coverage"),
            },
        })
        return result
    cells = {int(cell["index"]): cell for cell in audit.cells}
    # ---- truth anchor 校验（task-56）：truth 记录 measure_crop_sha256；跨 dump 后 sha 不匹配
    # 的 cell/annotation 标 truth_anchor_stale，跳过而不是用错误 cell 制造假 FN。----
    crop_hashes: dict[int, str] = {}
    skeleton_dir = Path(dump_dir) / "skeleton"
    for crop in skeleton_dir.glob("measure_*.crop.png"):
        try:
            cell_index = int(crop.name.split("_")[1].split(".")[0])
        except (IndexError, ValueError):
            continue
        digest = _sha256_file(crop)
        if digest:
            crop_hashes[cell_index] = digest
    annotations = truth.get("annotations") or []
    sampled_refs = truth.get("sampled_cell_refs")
    anchor_required = bool(sampled_refs) or any(
        annotation.get("measure_crop_sha256") for annotation in annotations)
    anchor_available = bool(crop_hashes)
    stale_old_cells: set[int] = set()
    active_cells: set[int] = set()
    if anchor_required and anchor_available:
        if isinstance(sampled_refs, list) and sampled_refs:
            for ref in sampled_refs:
                if not isinstance(ref, dict):
                    continue
                old_cell = int(ref.get("old_cell", ref.get("cell", 0)) or 0)
                cell_index = int(ref.get("cell", old_cell) or 0)
                if ref.get("anchor_lost"):
                    stale_old_cells.add(old_cell)
                    continue
                expected = ref.get("measure_crop_sha256")
                if expected and crop_hashes.get(cell_index) != expected:
                    stale_old_cells.add(old_cell)
                    continue
                active_cells.add(cell_index)
        else:
            for annotation in annotations:
                cell_index = int(annotation.get("cell", 0) or 0)
                expected = annotation.get("measure_crop_sha256")
                if expected and crop_hashes.get(cell_index) == expected:
                    active_cells.add(cell_index)
    anchor_validated = anchor_required and anchor_available
    stale_annotations = 0
    lost_annotations = 0

    def annotation_anchor_state(annotation: dict[str, Any]) -> str:
        if annotation.get("anchor_lost"):
            return "lost"
        if not anchor_validated:
            return "ok"
        cell_index = int(annotation.get("cell", 0) or 0)
        expected = annotation.get("measure_crop_sha256")
        if expected:
            return "ok" if crop_hashes.get(cell_index) == expected else "stale"
        if sampled_refs:
            return "ok" if cell_index in active_cells else "stale"
        return "ok"

    sampled = [int(cell) for cell in truth.get("sampled_cells") or []]
    if anchor_validated:
        sampled = [cell for cell in sampled if cell in active_cells]
    used: dict[int, set[int]] = {cell: set() for cell in sampled}
    candidates_by_cell = {cell: list((cells.get(cell) or {}).get("candidates") or [])
                          for cell in sampled}

    def pick(annotation: dict[str, Any]) -> tuple[int, int, str] | None:
        cell = int(annotation["cell"])
        candidates = candidates_by_cell.get(cell) or []
        bbox = annotation.get("bbox")
        best: tuple[float, int] | None = None
        if isinstance(bbox, list):
            target = [int(value) for value in bbox]
            for ordinal, candidate in enumerate(candidates):
                if ordinal in used[cell]:
                    continue
                candidate_bbox = candidate.get("bbox")
                if not isinstance(candidate_bbox, list):
                    continue
                score = _iou(target, candidate_bbox)
                if score >= 0.3 and (best is None or score > best[0]):
                    best = (score, ordinal)
            if best is not None:
                used[cell].add(best[1])
                return cell, best[1], "bbox"
        ordinal = _content_match(annotation, candidates, used[cell])
        if ordinal is not None:
            used[cell].add(ordinal)
            return cell, ordinal, "content"
        return None

    tp = 0
    fp_benign = 0
    fp_unknown = 0
    fp_other = 0
    fn = 0
    unknown_matched = 0
    true_ink = 0.0
    by_kind: Counter = Counter()
    by_benign_kind: Counter = Counter()
    by_guess: Counter = Counter()
    by_label: Counter = Counter()
    matched_cells: set[int] = set()
    for annotation in truth.get("annotations") or []:
        anchor_state = annotation_anchor_state(annotation)
        if anchor_state != "ok":
            if anchor_state == "lost":
                lost_annotations += 1
            else:
                stale_annotations += 1
            by_label["anchor_stale"] += 1
            continue
        label = str(annotation.get("label", annotation.get("verdict")) or "")
        chosen = pick(annotation)
        if label == "true_miss":
            by_kind[str(annotation.get("kind"))] += 1
            if chosen is not None:
                tp += 1
                by_label["true_miss"] += 1
                matched_cells.add(chosen[0])
                true_ink += _audit_candidate_ink(candidates_by_cell[chosen[0]][chosen[1]])
                by_guess[str(candidates_by_cell[chosen[0]][chosen[1]].get("guess"))] += 1
            else:
                fn += 1
                by_label["true_miss_missing"] += 1
        elif label == "benign":
            by_benign_kind[str(annotation.get("benign_kind"))] += 1
            if chosen is not None:
                fp_benign += 1
                by_label["benign"] += 1
            else:
                by_label["benign_unmatched"] += 1
        else:  # unknown/other：truth 未判定；matched 时仅记录
            if chosen is not None:
                fp_other += 1
                unknown_matched += 1
                by_label["unknown"] += 1
            else:
                by_label["unknown_unmatched"] += 1
    unlabeled = 0
    for cell in sampled:
        for ordinal, candidate in enumerate(candidates_by_cell.get(cell) or []):
            if ordinal not in used[cell]:
                unlabeled += 1
                by_guess[str(candidate.get("guess"))] += 1
    for missed in truth.get("audit_missed") or []:
        if not isinstance(missed, dict) or missed.get("anchor_lost"):
            continue
        if anchor_validated:
            cell_index = int(missed.get("cell", 0) or 0)
            expected = missed.get("measure_crop_sha256")
            if expected and crop_hashes.get(cell_index) != expected:
                stale_annotations += 1
                by_label["anchor_stale"] += 1
                continue
        fn += 1
        by_label["audit_missed"] += 1

    fp_legacy_raw = fp_benign + fp_unknown + fp_other + unlabeled
    precision_label_aware = _ratio(tp, tp + fp_other)
    precision_legacy_raw = _ratio(tp, tp + fp_legacy_raw)
    recall = _ratio(tp, tp + fn)
    ink_total = sum(_audit_candidate_ink(candidate)
                    for cell in sampled for candidate in candidates_by_cell.get(cell) or [])
    summary = audit.summary or {}
    normalized = {
        "unexplained_ink_rate": summary.get("unexplained_ink_rate"),
        "site_rate_per_100_symbols": summary.get("site_rate_per_100_symbols"),
        "attachment_ratio": summary.get("attachment_ratio"),
        "explained_coverage": summary.get("explained_coverage"),
    }
    result.update({
        "audit_total_candidates": int(summary.get("candidate_total",
                                                  sum(len(values) for values in
                                                      candidates_by_cell.values()))),
        "sites_total": int(summary.get("sites_total", 0) or 0),
        "labeled_candidates": tp + fp_benign + fp_unknown + fp_other,
        "unlabeled_candidates": unlabeled,
        "tp": tp, "fp_benign": fp_benign, "fp_unknown": fp_unknown,
        "fp_other": fp_other, "fp_legacy_raw": fp_legacy_raw,
        "fn": fn, "unknown": unknown_matched,
        "precision": precision_label_aware,
        "precision_label_aware": precision_label_aware,
        "precision_legacy_raw": precision_legacy_raw,
        "recall": recall,
        "f1": _f1(precision_label_aware, recall),
        "f1_legacy_raw": _f1(precision_legacy_raw, recall),
        "unexplained_ink_rate_truth": (true_ink / ink_total) if ink_total else None,
        "normalized": normalized,
        "by_kind": dict(sorted(by_kind.items())),
        "by_benign_kind": dict(sorted(by_benign_kind.items())),
        "by_label": dict(sorted(by_label.items())),
        "unmatched_candidates_by_guess": dict(sorted(by_guess.items())),
        "matched_cells": sorted(matched_cells),
        "anchor": {
            "required": anchor_required,
            "available": anchor_available,
            "validated": anchor_validated,
            "stale_cells": sorted(stale_old_cells),
            "stale_annotations": stale_annotations,
            "lost_annotations": lost_annotations,
            "scored_cells": len(sampled),
            "active_cells": len(active_cells) if anchor_validated else None,
            "reason": ("" if anchor_validated else
                       "dump 缺 measure crop 或 truth 未锚定：按旧 cell 计（未校验）"),
        },
        "truth_anchor_stale": bool(stale_old_cells or stale_annotations),
    })
    return result



def _ref(frame: int, band: int) -> dict[str, int]:
    return {"frame": int(frame), "band": int(band)}


def _pair_key(left: dict[str, int], right: dict[str, int]) -> tuple:
    return tuple(sorted(((int(left["frame"]), int(left["band"])),
                         (int(right["frame"]), int(right["band"])))))


ASSEMBLY_SCHEMA_VERSION = 1
ASSEMBLY_FILE = "stitch_assembly.json"


def load_stitch_assembly(dump_dir: Path) -> dict[str, Any] | None:
    """读取 <dump>/purify/stitch_assembly.json（schema v1）；缺失/坏文件返回 None。"""
    path = Path(dump_dir) / "purify" / ASSEMBLY_FILE
    if not path.is_file():
        return None
    try:
        data = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError):
        return None
    if not isinstance(data, dict) or data.get("schema_version") != ASSEMBLY_SCHEMA_VERSION:
        return None
    return data


def _observation_ref(value: Any) -> tuple[int, int] | None:
    if not isinstance(value, dict):
        return None
    frame, band = value.get("frame"), value.get("band")
    if not isinstance(frame, int) or not isinstance(band, int):
        return None
    return (frame, band)


def parse_stitch_actual_from_assembly(assembly: dict[str, Any]) -> dict[str, Any]:
    """从 assembly decisions 解析实际 duplicate/merged/covered/unmerged。

    与 parse_stitch_actual(report warnings) 返回同构结构；truth 以 observation 集合匹配，
    observation 的 frame/band 是稳定身份（content_hash 只用于跨跑稳定性）。
    """
    pairs: dict[str, dict[tuple, dict[str, Any]]] = {
        "duplicate": {}, "merged": {}, "covered": {}}
    unmerged: set[tuple[int, int]] = set()
    for decision in assembly.get("decisions") or []:
        if not isinstance(decision, dict):
            continue
        kind = str(decision.get("decision") or "")
        if kind == "unmerged":
            ref = _observation_ref(decision.get("fragment"))
            if ref is not None:
                unmerged.add(ref)
            continue
        if kind == "merged":
            left = _observation_ref(decision.get("fragment_a"))
            right = _observation_ref(decision.get("fragment_b"))
        elif kind in ("covered", "duplicate"):
            left = _observation_ref(decision.get("fragment"))
            right = _observation_ref(decision.get("partner"))
        else:
            continue
        if left is None or right is None:
            continue
        pairs[kind][_pair_key(_ref(*left), _ref(*right))] = {
            "a": _ref(*left), "b": _ref(*right)}
    return {"pairs": pairs, "unmerged": unmerged}


def _assembly_observation_ids(assembly: dict[str, Any], limit: int = 8) -> list[str]:
    ids: list[str] = []
    for fragment in assembly.get("fragments") or []:
        value = fragment.get("observation_id") if isinstance(fragment, dict) else None
        if isinstance(value, str) and value:
            ids.append(value)
        if len(ids) >= limit:
            break
    return ids


def assembly_duplicate_leakage(assembly: dict[str, Any],
                               expected_unique: int | None) -> dict[str, Any]:
    """输出里同一 observation 被两条 output_rows 复用 = 重复泄漏。"""
    counts: dict[tuple[int, int], int] = {}
    for row in assembly.get("output_rows") or []:
        if not isinstance(row, dict):
            continue
        for source in row.get("sources") or []:
            ref = _observation_ref(source)
            if ref is not None:
                counts[ref] = counts.get(ref, 0) + 1
    reused = sorted(ref for ref, count in counts.items() if count > 1)
    metrics = assembly.get("metrics") or {}
    unique_rows = metrics.get("unique_rows")
    extra = 0
    if isinstance(unique_rows, int) and isinstance(expected_unique, int):
        extra = max(0, unique_rows - expected_unique)
    return {"reused_observations": reused, "reused_count": len(reused),
            "extra_unique_rows": extra, "leakage": len(reused) + extra}


def parse_stitch_actual(purify_report: dict[str, Any]) -> dict[str, Any]:
    """从 purify report warnings 解析实际 duplicate/merged/covered/unmerged。"""
    pairs: dict[str, dict[tuple, dict[str, Any]]] = {
        "duplicate": {}, "merged": {}, "covered": {}}
    unmerged: set[tuple[int, int]] = set()
    for warning in purify_report.get("warnings") or []:
        message = str(warning.get("message") or "")
        match = _DUPLICATE_RE.search(message)
        if match:
            left = _ref(int(match.group(1)), int(match.group(2)))
            right = _ref(int(match.group(3)), int(match.group(4)))
            pairs["duplicate"][_pair_key(left, right)] = {"a": left, "b": right}
            continue
        match = _MERGE_RE.search(message)
        if match:
            left = _ref(int(match.group(1)), int(match.group(2)))
            right = _ref(int(match.group(3)), int(match.group(4)))
            pairs["merged"][_pair_key(left, right)] = {"a": left, "b": right}
            continue
        match = _COVERED_RE.search(message)
        if match:
            left = _ref(int(match.group(1)), int(match.group(2)))
            right = _ref(int(match.group(3)), int(match.group(4)))
            pairs["covered"][_pair_key(left, right)] = {"a": left, "b": right}
            continue
        match = _UNMERGED_RE.search(message)
        if match:
            unmerged.add((int(match.group(1)), int(match.group(2))))
    return {"pairs": pairs, "unmerged": unmerged}


def evaluate_stitch(dump_dir: Path, truth: dict[str, Any],
                    unit_manifest: dict[str, Any] | None = None) -> dict[str, Any]:
    """stitch 指标（V row-mode）：row P/R/F1、merge precision、unmerged correctness、unique rows。"""
    dump_dir = Path(dump_dir)
    report_path = dump_dir / "purify" / "report.json"
    skeleton_path = dump_dir / "skeleton" / "skeleton.json"
    unit = str(truth.get("unit") or "")
    result: dict[str, Any] = {
        "kind": "stitch", "unit": unit,
        "domain": str(truth.get("domain") or "V_row"), "split": split_of(unit),
        "truth_present": True,
    }
    if not report_path.is_file() or not skeleton_path.is_file():
        result.update({"skipped": True, "reason": "purify report / skeleton.json 缺失"})
        return result
    purify_report = json.loads(report_path.read_text(encoding="utf-8"))
    skeleton = json.loads(skeleton_path.read_text(encoding="utf-8"))
    assembly = load_stitch_assembly(dump_dir)
    assembly_present = assembly is not None
    if assembly_present:
        actual = parse_stitch_actual_from_assembly(assembly)
    else:
        actual = parse_stitch_actual(purify_report)
    truth_pairs: dict[str, set[tuple]] = {"duplicate": set(), "merged": set(),
                                          "covered": set()}
    for item in truth.get("relation_pairs") or []:
        relation = str(item.get("relation"))
        if relation in truth_pairs:
            truth_pairs[relation].add(_pair_key(item["a"], item["b"]))
    truth_unmerged = {(int(item["frame"]), int(item["band"]))
                      for item in truth.get("unmerged") or []}
    per_relation: dict[str, Any] = {}
    row_tp = row_fp = row_fn = 0
    for relation in ("duplicate", "merged", "covered"):
        expected = truth_pairs[relation]
        detected = set(actual["pairs"][relation])
        matched = expected & detected
        precision = _ratio(len(matched), len(detected))
        recall = _ratio(len(matched), len(expected))
        row_tp += len(matched)
        row_fp += len(detected) - len(matched)
        row_fn += len(expected) - len(matched)
        per_relation[relation] = {
            "expected": len(expected), "detected": len(detected),
            "matched": len(matched),
            "missing": sorted(expected - detected),
            "extra": sorted(detected - expected),
            "precision": precision, "recall": recall,
        }
    row_precision = _ratio(row_tp, row_tp + row_fp)
    row_recall = _ratio(row_tp, row_tp + row_fn)
    merge = per_relation["merged"]
    unique_actual = len(skeleton.get("systems") or [])
    unique_expected = truth.get("expected_unique_rows")
    unmerged_correct = truth_unmerged == set(actual["unmerged"])
    duplicate_leakage = (assembly_duplicate_leakage(assembly, unique_expected)
                         if assembly_present else None)
    result.update({
        "assembly_present": assembly_present,
        "assembly_schema_version": (assembly.get("schema_version")
                                    if assembly_present else None),
        "observation_ids_sample": (_assembly_observation_ids(assembly)
                                   if assembly_present else []),
        "assembly_metrics": (assembly.get("metrics") if assembly_present else None),
        "duplicate_leakage": duplicate_leakage,
        "source_frames": purify_report.get("input_frames"),
        "output_pages": purify_report.get("output_pages"),
        "row_tp": row_tp, "row_fp": row_fp, "row_fn": row_fn,
        "row_precision": row_precision,
        "row_recall": row_recall,
        "row_f1": _f1(row_precision, row_recall),
        "merge_precision": merge["precision"],
        "merge_expected": merge["expected"], "merge_detected": merge["detected"],
        "unmerged_correct": unmerged_correct,
        "unmerged_actual": sorted(actual["unmerged"]),
        "unmerged_expected": sorted(truth_unmerged),
        "unique_rows_actual": unique_actual,
        "unique_rows_expected": unique_expected,
        "unique_rows_match": (unique_expected == unique_actual
                              if unique_expected is not None else None),
        "relations": per_relation,
    })
    return result


def load_unit_inputs(unit: str, dump_root: Path,
                     dump_override: Path | None = None) -> tuple[dict | None,
                                                                 dict | None, Path]:
    """按 unit 名称在 assessment 里找目录与 manifest；dump 可用 override 指定（跨 fixed dump）。"""
    for cls in ("P", "V", "S"):
        path = ASSESSMENT / cls / unit
        manifest_path = path / "manifest.json"
        if manifest_path.is_file():
            manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
            return manifest, path, dump_override or (dump_root / unit / "dump")
    return None, None, dump_override or (dump_root / unit / "dump")


def _mean(values: list[float | None]) -> float | None:
    present = [value for value in values if value is not None]
    return sum(present) / len(present) if present else None


def _micro(rows: list[dict[str, Any]], tp_key: str, fp_key: str,
           fn_key: str) -> dict[str, float | None]:
    tp = sum(int(row.get(tp_key, 0) or 0) for row in rows)
    fp = sum(int(row.get(fp_key, 0) or 0) for row in rows)
    fn = sum(int(row.get(fn_key, 0) or 0) for row in rows)
    precision = _ratio(tp, tp + fp)
    recall = _ratio(tp, tp + fn)
    return {"tp": tp, "fp": fp, "fn": fn,
            "precision": precision, "recall": recall, "f1": _f1(precision, recall)}


def aggregate(results: list[dict[str, Any]]) -> dict[str, Any]:
    """按 domain / split 聚合（audit label-aware/legacy-raw micro；stitch micro row P/R）。"""
    groups: dict[str, dict[str, Any]] = {}

    def bucket(key: str) -> dict[str, Any]:
        return groups.setdefault(key, {"audit": [], "stitch": []})

    for result in results:
        domain = str(result.get("domain"))
        split = str(result.get("split"))
        for key in (f"domain:{domain}", f"split:{split}", "all"):
            target = bucket(key)
            if result.get("kind") == "audit":
                target["audit"].append(result)
            else:
                target["stitch"].append(result)
    summary: dict[str, Any] = {}
    for key, group in sorted(groups.items()):
        audit_rows = [row for row in group["audit"] if not row.get("skipped")]
        stitch_rows = [row for row in group["stitch"] if not row.get("skipped")]
        entry: dict[str, Any] = {}
        if audit_rows:
            label_aware = {
                **_micro(audit_rows, "tp", "fp_other", "fn"),
                "units": len(audit_rows),
                "mean_normalized": {
                    name: _mean([row.get("normalized", {}).get(name)
                                 for row in audit_rows])
                    for name in ("unexplained_ink_rate", "site_rate_per_100_symbols",
                                 "attachment_ratio", "explained_coverage")},
            }
            entry["audit"] = label_aware
            entry["audit_label_aware"] = label_aware
            entry["audit_legacy_raw"] = {
                **_micro(audit_rows, "tp", "fp_legacy_raw", "fn"),
                "units": len(audit_rows),
            }
        if stitch_rows:
            entry["stitch"] = {
                **_micro(stitch_rows, "row_tp", "row_fp", "row_fn"),
                "units": len(stitch_rows),
                "mean_merge_precision": _mean(
                    [row.get("merge_precision") for row in stitch_rows]),
                "unmerged_correct_units": sum(
                    1 for row in stitch_rows if row.get("unmerged_correct")),
                "unique_rows_match_units": sum(
                    1 for row in stitch_rows if row.get("unique_rows_match")),
            }
        summary[key] = entry
    return summary


def _attach_identity(row: dict[str, Any], dump_dir: Path,
                     truth_path: Path | None) -> None:
    """给结果行附 truth/dump hash（M3 可重复性：holdout 报告显示 split/domain/hash）。"""
    if truth_path is not None:
        row["truth_sha256"] = _sha256_file(truth_path)
    row["dump_sha256"] = dump_hashes(dump_dir, str(row.get("kind"))).get("sha256")
    row["dump_files"] = dump_hashes(dump_dir, str(row.get("kind"))).get("files") or {}


def run_harness(dump_root: Path, unit_names: list[str],
                split: str = "all",
                dump_overrides: dict[str, Path] | None = None) -> dict[str, Any]:
    results: list[dict[str, Any]] = []
    overrides = dump_overrides or {}
    for unit in unit_names:
        if split != "all" and split_of(unit) != split:
            continue
        manifest, unit_path, dump_dir = load_unit_inputs(
            unit, Path(dump_root), overrides.get(unit))
        purify_report = None
        purify_path = dump_dir / "purify" / "report.json"
        if purify_path.is_file():
            purify_report = json.loads(purify_path.read_text(encoding="utf-8"))
        audit_truth = None
        audit_truth_path = None
        if unit_path is not None:
            audit_truth_path = audit_truth_mod.audit_truth_path(unit_path)
            try:
                audit_truth = audit_truth_mod.load_audit_truth(unit_path)
            except audit_truth_mod.AuditTruthError as exc:
                results.append({"kind": "audit", "unit": unit,
                                "split": split_of(unit),
                                "domain": domain_of(manifest, purify_report),
                                "truth_present": False, "error": str(exc)})
        if audit_truth is not None:
            row = evaluate_audit(dump_dir, audit_truth, manifest, purify_report)
            _attach_identity(row, dump_dir, audit_truth_path)
            results.append(row)
        stitch_truth = None
        stitch_truth_path = None
        if unit_path is not None:
            stitch_truth_path = stitch_truth_mod.stitch_truth_path(unit_path)
            try:
                stitch_truth = stitch_truth_mod.load_stitch_truth(unit_path)
            except stitch_truth_mod.StitchTruthError as exc:
                results.append({"kind": "stitch", "unit": unit,
                                "split": split_of(unit), "domain": "V_row",
                                "truth_present": False, "error": str(exc)})
        if stitch_truth is not None:
            row = evaluate_stitch(dump_dir, stitch_truth, manifest)
            _attach_identity(row, dump_dir, stitch_truth_path)
            results.append(row)
        if audit_truth is None and stitch_truth is None:
            results.append({"kind": "none", "unit": unit, "split": split_of(unit),
                            "domain": domain_of(manifest, purify_report),
                            "truth_present": False, "skipped": True,
                            "reason": "无 audit/stitch truth"})
    return {
        "schema_version": HARNESS_SCHEMA_VERSION,
        "dump_root": str(dump_root),
        "dump_overrides": {unit: str(path) for unit, path in sorted(overrides.items())},
        "split_filter": split,
        "holdout_units": list(HOLDOUT_UNITS),
        "units": results,
        "aggregate": aggregate([row for row in results if row.get("kind") in
                                ("audit", "stitch")]),
    }


def _short(value: Any, length: int = 10) -> str:
    return str(value)[:length] if value else "—"


def render_markdown(report: dict[str, Any]) -> str:
    lines = ["# V/P audit+stitch eval harness 报告", "",
             f"- dump_root：`{report.get('dump_root')}`",
             f"- split filter：`{report.get('split_filter')}`",
             f"- holdout units（只 test、不调参）：{report.get('holdout_units')}", ""]
    lines.append("## audit（candidate site P/R/F1 + label-aware/legacy raw + 归一化）")
    lines.append("")
    lines.append("| unit | domain | split | truth sha | dump sha | anchor | tp | fp(benign) | "
                 "fp(unlabeled) | fn | label-aware P | legacy raw P | recall | f1 | "
                 "unexplained_ink | site/100sym | attachment | explained_cov | by_label |")
    lines.append("|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---"
                 "|---|---|---|")
    anchor_notes: list[str] = []
    for row in report.get("units") or []:
        if row.get("kind") != "audit" or row.get("skipped"):
            continue
        normalized = row.get("normalized") or {}
        anchor = row.get("anchor") or {}
        if row.get("truth_anchor_stale"):
            anchor_text = (f"stale:{len(anchor.get('stale_cells') or [])}"
                           f"+{anchor.get('stale_annotations', 0)}ann")
        elif anchor.get("validated"):
            anchor_text = f"ok:{anchor.get('scored_cells')}cells"
        elif anchor.get("required"):
            anchor_text = "unvalidated"
            anchor_notes.append(
                f"- `{row.get('unit')}` truth 有 anchor 字段但 dump 缺 measure crop："
                "按旧 cell 计、未校验")
        else:
            anchor_text = "legacy"
        if row.get("truth_anchor_stale"):
            anchor_notes.append(
                f"- `{row.get('unit')}` truth_anchor_stale：stale cells="
                f"{anchor.get('stale_cells')}、stale annotations="
                f"{anchor.get('stale_annotations')}、lost="
                f"{anchor.get('lost_annotations')}（跳过，不计 FN/FP）")
        lines.append(
            f"| {row.get('unit')} | {row.get('domain')} | {row.get('split')} | "
            f"{_short(row.get('truth_sha256'))} | {_short(row.get('dump_sha256'))} | "
            f"{anchor_text} | "
            f"{row.get('tp')} | {row.get('fp_benign')} | "
            f"{row.get('unlabeled_candidates')} | {row.get('fn')} | "
            f"{_fmt(row.get('precision_label_aware'))} | "
            f"{_fmt(row.get('precision_legacy_raw'))} | "
            f"{_fmt(row.get('recall'))} | {_fmt(row.get('f1'))} | "
            f"{_fmt(normalized.get('unexplained_ink_rate'))} | "
            f"{_fmt(normalized.get('site_rate_per_100_symbols'))} | "
            f"{_fmt(normalized.get('attachment_ratio'))} | "
            f"{_fmt(normalized.get('explained_coverage'))} | "
            f"{row.get('by_label') or {}} |")
    lines.append("")
    if anchor_notes:
        lines.append("anchor 说明（truth 的 measure_crop_sha256 对当前 dump 校验）：")
        lines.append("")
        lines.extend(anchor_notes)
        lines.append("")
    lines.append("## stitch（V row-mode）")
    lines.append("")
    lines.append("| unit | split | truth sha | dump sha | assembly | row P | row R | "
                 "row F1 | merge P | unmerged ok | unique rows act/exp | dup leakage |")
    lines.append("|---|---|---|---|---|---|---|---|---|---|---|---|")
    for row in report.get("units") or []:
        if row.get("kind") != "stitch" or row.get("skipped"):
            continue
        leakage = row.get("duplicate_leakage") or {}
        lines.append(
            f"| {row.get('unit')} | {row.get('split')} | "
            f"{_short(row.get('truth_sha256'))} | {_short(row.get('dump_sha256'))} | "
            f"{'v1' if row.get('assembly_present') else '—'} | "
            f"{_fmt(row.get('row_precision'))} | {_fmt(row.get('row_recall'))} | "
            f"{_fmt(row.get('row_f1'))} | {_fmt(row.get('merge_precision'))} | "
            f"{'yes' if row.get('unmerged_correct') else 'no'} | "
            f"{row.get('unique_rows_actual')}/{row.get('unique_rows_expected')} | "
            f"{leakage.get('leakage', '—')} |")
    lines.append("")
    lines.append("## 聚合（micro；label-aware + legacy raw）")
    lines.append("")
    lines.append("| group | audit label-aware P | audit legacy raw P | audit R | audit F1 | "
                 "stitch row P | stitch row R |")
    lines.append("|---|---|---|---|---|---|---|")
    for key, entry in (report.get("aggregate") or {}).items():
        audit = entry.get("audit_label_aware") or entry.get("audit") or {}
        raw = entry.get("audit_legacy_raw") or {}
        stitch = entry.get("stitch") or {}
        lines.append(f"| {key} | {_fmt(audit.get('precision'))} | "
                     f"{_fmt(raw.get('precision'))} | "
                     f"{_fmt(audit.get('recall'))} | {_fmt(audit.get('f1'))} | "
                     f"{_fmt(stitch.get('precision'))} | "
                     f"{_fmt(stitch.get('recall'))} |")
    lines.append("")
    lines.append("> 匹配口径：audit truth 按 bbox IoU≥0.3 或 content（guess+area+中心距≤60px）；"
                 "不依赖候选序号，允许部分标注。label-aware P 的 FP 只算 matched 的非 true_miss/"
                 "benign 标注；benign/unknown/未标注候选只进 legacy raw P 的 FP。"
                 "归一化列取 C++ audit.summary（缺失时 truth 现场算 unexplained_ink_rate_truth）。"
                 "holdout 单元（da_shi）不得用于调阈值；truth sha/dump sha 用于确认比较的是同一份"
                 "detection dump 与 truth。")
    return "\n".join(lines) + "\n"


def _fmt(value: Any) -> str:
    if value is None:
        return "—"
    if isinstance(value, float):
        return f"{value:.3f}"
    return str(value)


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="V/P audit+stitch eval harness")
    parser.add_argument("--dump-root", default=str(ROOT / "build" / "tmp" / "eval_runs"),
                        help="runs root：<root>/<unit>/dump/...")
    parser.add_argument("--units", nargs="*", default=None,
                        help="默认：holdout + dev 中有 truth 的单元")
    parser.add_argument("--split", default="all", choices=("all", "dev", "holdout"))
    parser.add_argument("--dump-override", action="append", default=None,
                        metavar="UNIT=PATH",
                        help="按 unit 覆盖 dump 目录（如 da_shi=build/tmp/eval_m4/da_shi/dump）")
    parser.add_argument("--json-out", default=None)
    parser.add_argument("--md-out", default=None)
    parser.add_argument("--json", action="store_true", help="stdout 输出 JSON")
    args = parser.parse_args(argv)
    units = args.units or list(dict.fromkeys(list(HOLDOUT_UNITS) + list(DEV_UNITS)))
    overrides: dict[str, Path] = {}
    for item in args.dump_override or []:
        unit, _, path = item.partition("=")
        if not unit or not path:
            parser.error(f"--dump-override 需要 UNIT=PATH: {item!r}")
        overrides[unit] = Path(path)
    report = run_harness(Path(args.dump_root), list(units), args.split, overrides)
    if args.json_out:
        path = Path(args.json_out)
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(json.dumps(report, indent=2, ensure_ascii=False) + "\n",
                        encoding="utf-8")
    if args.md_out:
        path = Path(args.md_out)
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(render_markdown(report), encoding="utf-8")
    if args.json:
        print(json.dumps(report, ensure_ascii=False))
    else:
        print(render_markdown(report))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())


__all__ = ["ASSEMBLY_FILE", "ASSEMBLY_SCHEMA_VERSION", "DEV_UNITS", "HOLDOUT_UNITS",
           "aggregate", "assembly_duplicate_leakage", "domain_of", "dump_hashes",
           "evaluate_audit", "evaluate_stitch", "load_stitch_assembly", "main",
           "parse_stitch_actual", "parse_stitch_actual_from_assembly",
           "render_markdown", "run_harness", "split_of"]
