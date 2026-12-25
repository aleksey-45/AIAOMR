"""harness 聚合与 markdown 渲染（从 eval_harness.py 拆出）。"""
from __future__ import annotations

import json
from pathlib import Path
from typing import Any

from ..truth import audit_truth as audit_truth_mod
from ..truth import stitch_truth as stitch_truth_mod
from .harness_audit import evaluate_audit
from .harness_common import (
    ASSESSMENT,
    DEV_UNITS,
    HARNESS_SCHEMA_VERSION,
    HOLDOUT_UNITS,
    _f1,
    _ratio,
    _sha256_file,
    domain_of,
    dump_hashes,
    split_of,
)
from .harness_stitch import evaluate_stitch


def load_unit_inputs(unit: str, dump_root: Path,
                     dump_override: Path | None = None) -> tuple[dict | None,
                                                                 dict | None, Path]:
    """按 unit 名称在 assessment 里找目录与 manifest；dump 可用 override 指定（跨 fixed dump）。"""
    for cls in ("P", "V", "S"):
        class_dir = ASSESSMENT / cls
        if not class_dir.is_dir():
            continue
        for instrument_dir in sorted(p for p in class_dir.iterdir() if p.is_dir()):
            path = instrument_dir / unit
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


def _source_kind(manifest: dict[str, Any] | None) -> str:
    """来源分组：manifest.source.kind（缺失记 unknown，不猜）。"""
    source = (manifest or {}).get("source")
    if isinstance(source, dict) and source.get("kind"):
        return str(source["kind"])
    return "unknown"


def aggregate(results: list[dict[str, Any]]) -> dict[str, Any]:
    """按 domain / split / source / unit 聚合（audit 归一化均值；stitch micro row P/R）。"""
    groups: dict[str, dict[str, Any]] = {}

    def bucket(key: str) -> dict[str, Any]:
        return groups.setdefault(key, {"audit": [], "stitch": []})

    for result in results:
        domain = str(result.get("domain"))
        split = str(result.get("split"))
        keys = [f"domain:{domain}", f"split:{split}", "all"]
        if result.get("source"):
            keys.append(f"source:{result['source']}")
        if result.get("unit"):
            keys.append(f"unit:{result['unit']}")
        for key in keys:
            target = bucket(key)
            if result.get("kind") == "audit":
                target["audit"].append(result)
            else:
                target["stitch"].append(result)
    summary: dict[str, Any] = {}
    for key, group in sorted(groups.items()):
        audit_rows = group["audit"]
        stitch_rows = [row for row in group["stitch"] if not row.get("skipped")]
        entry: dict[str, Any] = {}
        if audit_rows:
            entry["audit"] = {
                "units": len(audit_rows),
                "mean_normalized": {
                    name: _mean([row.get("normalized", {}).get(name)
                                 for row in audit_rows])
                    for name in ("unexplained_ink_rate", "explained_coverage")},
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
                                "source": _source_kind(manifest),
                                "truth_present": False, "error": str(exc)})
        if audit_truth is not None:
            row = evaluate_audit(dump_dir, audit_truth, manifest, purify_report)
            row["source"] = _source_kind(manifest)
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
                                "source": _source_kind(manifest),
                                "truth_present": False, "error": str(exc)})
        if stitch_truth is not None:
            row = evaluate_stitch(dump_dir, stitch_truth, manifest)
            row["source"] = _source_kind(manifest)
            _attach_identity(row, dump_dir, stitch_truth_path)
            results.append(row)
        if audit_truth is None and stitch_truth is None:
            results.append({"kind": "none", "unit": unit, "split": split_of(unit),
                            "domain": domain_of(manifest, purify_report),
                            "source": _source_kind(manifest),
                            "truth_present": False, "skipped": True,
                            "reason": "无 audit/stitch truth"})
    return {
        "schema_version": HARNESS_SCHEMA_VERSION,
        "dump_root": str(dump_root),
        "dump_overrides": {unit: str(path) for unit, path in sorted(overrides.items())},
        "split_filter": split,
        "dev_units": list(DEV_UNITS),
        "holdout_units": list(HOLDOUT_UNITS),
        "selected_units": list(dict.fromkeys(
            str(row.get("unit")) for row in results if row.get("unit"))),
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
             f"- dev units（可调参；`--split dev`）：{report.get('dev_units')}",
             f"- holdout units（只 test、不调参；`--split holdout`）：{report.get('holdout_units')}",
             f"- selected units（本次实际评估）：{report.get('selected_units')}", ""]
    lines.append("## audit（归一化覆盖率；candidate site P/R/F1 已删除）")
    lines.append("")
    lines.append("| unit | domain | split | truth sha | dump sha | audit present | skip reason | "
                 "truth ann skipped | unexplained_ink | explained_cov | source |")
    lines.append("|---|---|---|---|---|---|---|---|---|---|---|")
    for row in report.get("units") or []:
        if row.get("kind") != "audit":
            continue
        normalized = row.get("normalized") or {}
        lines.append(
            f"| {row.get('unit')} | {row.get('domain')} | {row.get('split')} | "
            f"{_short(row.get('truth_sha256'))} | {_short(row.get('dump_sha256'))} | "
            f"{'yes' if row.get('audit_present') else 'no'} | "
            f"{row.get('reason') or '—'} | "
            f"{row.get('truth_annotations_skipped', '—')} | "
            f"{_fmt(normalized.get('unexplained_ink_rate'))} | "
            f"{_fmt(normalized.get('explained_coverage'))} | "
            f"{row.get('source') or '—'} |")
    lines.append("")
    lines.append("> audit truth 标注在 candidate pipeline 删除后一律 skipped"
                 "（`reason=audit_candidates_removed`），不计算 site P/R/F1；"
                 "`truth_annotations_skipped` 记录被跳过的标注数，归一化列取 audit.summary。")
    lines.append("")
    lines.append("## stitch（V row-mode）")
    lines.append("")
    lines.append("| unit | split | truth sha | dump sha | assembly | row P | row R | "
                 "row F1 | merge P | unmerged ok | unique rows act/exp | dup leakage | source |")
    lines.append("|---|---|---|---|---|---|---|---|---|---|---|---|---|")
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
            f"{leakage.get('leakage', '—')} | {row.get('source') or '—'} |")
    lines.append("")
    lines.append("## 聚合（audit 归一化均值；stitch micro row P/R）")
    lines.append("")
    lines.append("| group | audit units | unexplained_ink | explained_cov | "
                 "stitch row P | stitch row R |")
    lines.append("|---|---|---|---|---|---|")
    for key, entry in (report.get("aggregate") or {}).items():
        audit = entry.get("audit") or {}
        mean = audit.get("mean_normalized") or {}
        stitch = entry.get("stitch") or {}
        lines.append(f"| {key} | {audit.get('units', '—')} | "
                     f"{_fmt(mean.get('unexplained_ink_rate'))} | "
                     f"{_fmt(mean.get('explained_coverage'))} | "
                     f"{_fmt(stitch.get('precision'))} | "
                     f"{_fmt(stitch.get('recall'))} |")
    lines.append("")
    lines.append("> audit 归一化列取 C++ audit.summary；holdout 单元（da_shi）不得用于调阈值；"
                 "truth sha/dump sha 用于确认比较的是同一份 detection dump 与 truth。")
    lines.append("> 分报维度：每行带 unit/domain/split/source；聚合含 domain/split/source/unit 与 "
                 "all。本 harness 只覆盖 audit/stitch 子指标，单项总表不代表 gate/lossy/strict "
                 "全过；整体 C6 指标与同框总览见 assessment report 的 `metric_contract`。")
    return "\n".join(lines) + "\n"


def _fmt(value: Any) -> str:
    if value is None:
        return "—"
    if isinstance(value, float):
        return f"{value:.3f}"
    return str(value)
