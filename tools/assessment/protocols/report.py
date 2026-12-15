"""把 C3 结果 JSON 渲染为 Markdown 摘要（pilot_summary.md）；只读输入 JSON。"""
from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path
from typing import Any

try:
    from common import RESULTS_DIR, ROOT, display_path, sha256_file, utc_now
except ImportError:  # pragma: no cover
    from .common import RESULTS_DIR, ROOT, display_path, sha256_file, utc_now


def _resolve(path_text: str | Path) -> Path:
    path = Path(path_text)
    return path if path.is_absolute() else (ROOT / path).resolve()


def _load(path: Path) -> Any:
    if not path.is_file():
        return None
    return json.loads(path.read_text(encoding="utf-8"))


def _fmt(value: Any, digits: int = 3) -> str:
    if value is None:
        return "—"
    if isinstance(value, bool):
        return "yes" if value else "no"
    if isinstance(value, float):
        return f"{value:.{digits}f}"
    return str(value)


def _pct(value: Any, digits: int = 1) -> str:
    if value is None:
        return "—"
    return f"{float(value) * 100:.{digits}f}%"


def _table(headers: list[str], rows: list[list[Any]]) -> list[str]:
    lines = ["| " + " | ".join(headers) + " |",
             "|" + "|".join("---" for _ in headers) + "|"]
    for row in rows:
        lines.append("| " + " | ".join(str(cell).replace("|", "\\|") for cell in row) + " |")
    return lines


def _short_stderr_tail(record: dict[str, Any]) -> str:
    tail = (record.get("run") or {}).get("stderr_tail") or []
    meaningful = [line for line in tail
                  if "class hint provided" not in line and line.strip()]
    return (meaningful[-1] if meaningful else (tail[-1] if tail else ""))[:220]


def render_report(results_dir: Path) -> str:
    results_dir = Path(results_dir)
    baseline = _load(results_dir / "baseline.json")
    perturbation = _load(results_dir / "perturbation.json")
    loo = _load(results_dir / "loo.json")
    sensitivity = _load(results_dir / "sensitivity.json")
    ablation = _load(results_dir / "ablation.json")
    ablation_b6 = _load(results_dir / "ablation_b6.json")
    lines: list[str] = []
    lines += ["# C3 pilot 输出摘要（自动生成）", ""]
    lines += ["本文件由 `tools/assessment/protocols/report.py` 从同目录结果 JSON 渲染；"
              "解读、范围与未执行项见 `README.md`。", ""]
    if baseline:
        exe = baseline.get("exe") or {}
        git = baseline.get("git") or {}
        lines += ["## 0. 环境与身份", "",
                  f"- exe：`{exe.get('path')}` sha256=`{str(exe.get('sha256'))[:16]}…` "
                  f"mtime={exe.get('mtime')} size={exe.get('size')}",
                  f"- git HEAD：`{str(git.get('head'))[:12]}`；工作树 dirty={git.get('dirty')}"
                  "（含本任务新增脚本/文档与其它 agent WIP；实测以 exe sha 为准）",
                  f"- 库：{baseline.get('libraries')}；seed={baseline.get('seed')}",
                  f"- 门槛 `assessment/thresholds.toml` sha256="
                  f"`{str((baseline.get('thresholds') or {}).get('sha256'))[:16]}…`"
                  "（只读，未修改）", ""]

    if baseline:
        lines += ["## 1. Baseline（当前 exe 实测，单跑；deterministic 未跑）", ""]
        rows: list[list[Any]] = []
        for record in baseline.get("dev") or []:
            scores = record.get("scores") or {}
            measure = scores.get("measure") or {}
            tab = measure.get("tab") if isinstance(measure, dict) else None
            measured = measure.get("measured") or {} if isinstance(measure, dict) else {}
            staff = scores.get("staff") or {}
            values = staff.get("values") or {}
            audit = ((scores.get("audit") or {}).get("summary") or {})
            skeleton = scores.get("skeleton") or {}
            rows.append([
                record["unit"], record["split"], len(record.get("inputs") or []),
                skeleton.get("measures"), (record.get("run") or {}).get("exit_code"),
                (measure.get("content_status")
                 if isinstance(measure, dict) and measure.get("available") else "n/a"),
                _fmt((tab or {}).get("tp")), _fmt((tab or {}).get("fp")),
                _fmt((tab or {}).get("fn")), _fmt((tab or {}).get("f1")),
                _fmt(measured.get("fabrication")), _fmt(measured.get("measure_coverage")),
                _fmt(measured.get("rest_glyph_f1")), _fmt(measured.get("rest_cell_exact")),
                staff.get("status") or "—",
                f"{_fmt(values.get('head_matched'))}/{_fmt(values.get('head_expected'))}",
                f"{_fmt(values.get('hollow_matched'))}/{_fmt(values.get('hollow_expected'))}",
                _fmt(audit.get("unexplained_ink_rate"), 4),
                _fmt(audit.get("explained_coverage"), 4),
            ])
        lines += _table(
            ["unit", "split", "pages", "measures", "exit", "measure gate", "TP", "FP", "FN",
             "tab F1", "fabrication", "coverage", "rest glyph F1", "rest cell exact",
             "staff", "head", "hollow", "audit unexplained", "audit explained"], rows)
        lines += ["", "> baseline 单跑未启 deterministic 门（报 pending）；`content_status` 忽略 "
                  "deterministic，其余 gate 与 assessment 同口径。", ""]

        holdout = baseline.get("holdout") or []
        if holdout:
            lines += ["### 1.1 Holdout（最小 truth，单独报告；无可用 accuracy 门）", ""]
            rows = []
            for record in holdout:
                scores = record.get("scores") or {}
                audit = ((scores.get("audit") or {}).get("summary") or {})
                assessment = record.get("truth_assessment") or {}
                audit_truth = assessment.get("audit") or {}
                stitch = assessment.get("stitch") or {}
                raw = stitch.get("raw") or {}
                rows.append([
                    record["unit"], len(record.get("inputs") or []),
                    (record.get("run") or {}).get("exit_code"),
                    _fmt(audit_truth.get("skipped")), audit_truth.get("reason") or "—",
                    _fmt(audit.get("unexplained_ink_rate"), 4),
                    _fmt(audit.get("explained_coverage"), 4),
                    _fmt(stitch.get("truth_present")), _fmt(stitch.get("comparable")),
                    _fmt(raw.get("row_precision")), _fmt(raw.get("row_recall")),
                    _fmt(raw.get("row_f1")),
                    f"{_fmt(raw.get('unique_rows_actual'))}/{_fmt(raw.get('unique_rows_expected'))}",
                ])
            lines += _table(
                ["unit", "pages", "exit", "audit truth skipped", "audit skip reason",
                 "audit unexplained", "audit explained", "stitch truth", "stitch comparable",
                 "raw row P", "raw row R", "raw row F1", "unique rows act/exp"], rows)
            lines += ["", "> `audit_truth` 在当前 harness 中一律 skipped（P2-8 起 candidate "
                      "pipeline 删除），normalized 指标只来自当前 C++ audit.summary。"
                      "`da_shi` 的 stitch truth 为旧 `V_row` 标注，当前 manifest 为 "
                      "`ordered_sequence`（A1 后页序拼接），因此 raw row 指标只作原始记录、"
                      "**不作准确率**；其余 holdout 无 stitch truth。", ""]

    if perturbation:
        summary = perturbation.get("summary") or {}
        lines += ["## 2. 扰动/OOD（固定种子；输入由 assessment 原图派生到 build/tmp/c3）", ""]
        consistency = summary.get("baseline_consistency") or {}
        lines += [f"- 记录数：{summary.get('records')}；单元：{summary.get('units')}；"
                  f"条件数：{len(summary.get('conditions_used') or [])}",
                  *([f"- **partial pilot**：{perturbation.get('partial_reason')}；"
                      "未执行单元/条件见 `manifest.json.coverage` 与 README；"
                      "未跑单元在矩阵中显示 `not_run`（≠ CRASH）。"]
                    if perturbation.get("partial") else []),
                  f"- 崩溃/非零退出：{len(summary.get('crashes') or [])}；"
                  f"门失败（非崩溃）：{len(summary.get('gate_failures') or [])}",
                  f"- 与 baseline.json 的 baseline 条件对拍：consistent="
                  f"{consistency.get('consistent')}；compared={consistency.get('compared_units')}"
                  f"；mismatches={consistency.get('mismatches')}",
                  f"- exe 运行前后一致：{perturbation.get('exe_stable')}；"
                  f"exe sha256=`{str((perturbation.get('exe') or {}).get('sha256'))[:16]}…`", ""]
        crashes = summary.get("crashes") or []
        if crashes:
            lines += ["### 2.1 崩溃/非零退出清单（单元×条件；CLI 失败、无完整 dump）", ""]
            rows = []
            for crash in crashes:
                record = next((item for item in perturbation.get("records") or []
                               if item["unit"] == crash["unit"]
                               and item["condition"] == crash["condition"]), {})
                rows.append([crash["unit"], crash["condition"],
                             ", ".join(crash.get("reasons") or []),
                             _short_stderr_tail(record)])
            lines += _table(["unit", "condition", "reasons", "stderr tail（最后一条非 hint）"], rows)
            lines += [""]
        gate_failures = summary.get("gate_failures") or []
        if gate_failures:
            lines += ["### 2.2 门失败（未崩溃但 measure/staff 门未过）", ""]
            rows = [[item["unit"], item["condition"], ", ".join(item.get("reasons") or [])]
                    for item in gate_failures]
            lines += _table(["unit", "condition", "reasons"], rows)
            lines += [""]

        records = perturbation.get("records") or []
        dev_records = [record for record in records if record.get("role") == "dev_measure"]
        units = sorted({record["unit"] for record in dev_records})
        conditions: list[str] = []
        for record in dev_records:
            if record["condition"] not in conditions:
                conditions.append(record["condition"])
        lines += ["### 2.3 dev measure 单元 × 条件（TAB note F1 / 门状态）", ""]
        index = {(record["unit"], record["condition"]): record for record in dev_records}
        rows = []
        for condition in conditions:
            cells = []
            f1_values: list[float] = []
            for unit in units:
                record = index.get((unit, condition))
                measure = (record or {}).get("scores", {}).get("measure") or {}
                if record is None:
                    cells.append("not_run")
                    continue
                if (record.get("run") or {}).get("exit_code") != 0 \
                        or not isinstance(measure, dict) or not measure.get("available"):
                    cells.append("CRASH")
                    continue
                f1 = (measure.get("tab") or {}).get("f1")
                if f1 is not None:
                    f1_values.append(float(f1))
                cells.append(f"{_fmt(f1)} {measure.get('content_status')}")
            rows.append([condition, *cells,
                         _fmt(sum(f1_values) / len(f1_values) if f1_values else None)])
        lines += _table(["condition", *units, "mean F1"], rows)
        lines += [""]

        staff_records = [record for record in records if record.get("role") == "dev_staff"]
        if staff_records:
            lines += ["### 2.4 staff_gallery（无 measure truth；仅几何保持条件的 staff truth）", ""]
            rows = []
            for record in staff_records:
                staff = (record.get("scores") or {}).get("staff") or {}
                values = staff.get("values") or {}
                rows.append([
                    record["condition"], (record.get("run") or {}).get("exit_code"),
                    staff.get("status") or "—",
                    f"{_fmt(values.get('head_matched'))}/{_fmt(values.get('head_expected'))}",
                    _fmt(values.get("head_extra")),
                    f"{_fmt(values.get('hollow_matched'))}/{_fmt(values.get('hollow_expected'))}",
                    _fmt(values.get("counts_mismatch_bars")),
                    _fmt(values.get("accidental_failed")),
                    _fmt(((record.get("scores") or {}).get("audit") or {}).get(
                        "summary", {}).get("unexplained_ink_rate"), 4),
                ])
            lines += _table(
                ["condition", "exit", "staff", "head", "head extra", "hollow",
                 "counts mismatch bars", "accidental failed", "audit unexplained"], rows)
            lines += [""]

        holdout_records = [record for record in records if record.get("role") == "holdout"]
        if holdout_records:
            lines += ["### 2.5 holdout 扰动观测（da_shi；audit 残差 + 陈旧 stitch raw）", ""]
            rows = []
            for record in sorted(holdout_records, key=lambda item: conditions.index(
                    item["condition"]) if item["condition"] in conditions else 999):
                harness = record.get("harness") or {}
                audit = harness.get("audit") or {}
                normalized = audit.get("normalized") or {}
                stitch_raw = harness.get("stitch_raw") or {}
                scores = record.get("scores") or {}
                rows.append([
                    record["condition"], (record.get("run") or {}).get("exit_code"),
                    _fmt(normalized.get("unexplained_ink_rate"), 4),
                    _fmt(normalized.get("explained_coverage"), 4),
                    _fmt(stitch_raw.get("row_precision")),
                    _fmt(stitch_raw.get("row_recall")), _fmt(stitch_raw.get("row_f1")),
                    _fmt((scores.get("skeleton") or {}).get("measures")),
                ])
            lines += _table(
                ["condition", "exit", "audit unexplained", "audit explained", "raw row P",
                 "raw row R", "raw row F1", "measures"], rows)
            lines += ["", "> 该表 metric 无可用 holdout accuracy truth（audit truth skipped；"
                      "stitch truth 陈旧），只用于观察扰动下残差/行数是否崩溃式变化。", ""]

    if loo and loo.get("baseline"):
        lines += ["## 3. LOO（逐曲贡献 + 逐曲最优 vs 全局最优）", ""]
        tab = loo["baseline"].get("tab_micro") or {}
        if tab.get("rows"):
            rows = []
            for row in tab["rows"]:
                loo_row = row.get("leave_one_out") or {}
                share = row.get("share") or {}
                rows.append([
                    row["unit"], row["tp"], row["fp"], row["fn"],
                    _fmt(row["precision"]), _fmt(row["recall"]), _fmt(row["f1"]),
                    _fmt(loo_row.get("f1")), _fmt(loo_row.get("f1_delta_vs_global")),
                    _pct(share.get("tp")), _pct(share.get("fp")), _pct(share.get("fn")),
                ])
            lines += ["### 3.1 TAB note 微平均 LOO（`tab_note_f1`；expected 范围 ∩ 非冲突格）", ""]
            lines += _table(
                ["unit", "TP", "FP", "FN", "P", "R", "F1", "LOO F1",
                 "contribution=global−LOO", "TP share", "FP share", "FN share"], rows)
            lines += [f"", f"- global micro：P={_fmt((tab.get('global') or {}).get('precision'))} "
                      f"R={_fmt((tab.get('global') or {}).get('recall'))} "
                      f"F1={_fmt((tab.get('global') or {}).get('f1'))}；"
                      f"macro mean F1={_fmt(tab.get('macro_mean_f1'))}", ""]
        staff = loo["baseline"].get("staff_micro") or {}
        if staff.get("rows"):
            lines += ["### 3.2 staff truth 微平均 LOO（head/hollow/counts/accidentals）", ""]
            rows = []
            for row in staff["rows"]:
                loo_row = row.get("leave_one_out") or {}
                contribution = row.get("contribution") or {}
                rows.append([
                    row["unit"], f"{row['head_matched']}/{row['head_expected']}",
                    _fmt(row.get("head_recall")), _fmt(loo_row.get("head_recall")),
                    _fmt(contribution.get("head_recall")), row["head_extra"],
                    f"{row['hollow_matched']}/{row['hollow_expected']}",
                    row["counts_mismatch_bars"], row["accidental_failed"],
                ])
            lines += _table(
                ["unit", "head matched/expected", "head recall", "LOO recall",
                 "contribution", "head extra", "hollow", "counts mismatch bars",
                 "accidental failed"], rows)
            lines += [""]
        selection = loo["baseline"].get("gate_threshold_selection") or {}
        if selection.get("global_optimum"):
            lines += ["### 3.3 baseline 门槛乘数选择（全部门槛同时 ×k）", ""]
            lines += _table(
                ["multiplier", "pass count / units"],
                [[key, f"{value}/{len(selection.get('units') or [])}"]
                 for key, value in (selection.get("pass_count_by_multiplier") or {}).items()])
            lines += [f"", f"- global optimum：k={selection['global_optimum'].get('multiplier')}，"
                      f"pass={selection['global_optimum'].get('pass_count')}，"
                      f"passing={selection['global_optimum'].get('passing_units')}",
                      f"- 逐曲最优≠全局最优的单元："
                      f"{selection.get('per_unit_optimum_differs_from_global') or '无'}", ""]
            rows = []
            for row in selection.get("loo") or []:
                rows.append([
                    row["held_out"], row["selected_multiplier"], _fmt(row["held_out_pass"]),
                    _fmt(row["oracle_multiplier"]), _fmt(row["oracle_pass"]),
                    row["global_optimum_multiplier"],
                    _fmt(row["global_optimum_pass_on_held_out"]),
                    _fmt(row["selection_regret"]),
                ])
            lines += _table(
                ["held-out", "LOO selected k", "LOO pass", "oracle k", "oracle pass",
                 "global k", "global pass on held-out", "selection regret"], rows)
            lines += [""]

    if loo and loo.get("perturbation"):
        robustness = loo["perturbation"].get("robustness") or {}
        if robustness.get("per_unit"):
            lines += ["### 3.4 扰动稳健性 LOO（不含 baseline 条件）", ""]
            rows = []
            for unit in robustness.get("units") or []:
                entry = robustness["per_unit"][unit]
                rows.append([
                    unit, entry["conditions_total"], entry["measured"],
                    entry["crashes_or_unmeasured"], entry["gate_failures"],
                    _fmt(entry.get("mean_tab_f1")), _fmt(entry.get("min_tab_f1")),
                    _fmt(entry.get("mean_fabrication")), _fmt(entry.get("max_fabrication")),
                    _fmt(entry.get("mean_measure_coverage")),
                    _fmt(entry.get("mean_unexplained_ink_rate"), 4),
                    _fmt(entry.get("max_unexplained_ink_rate"), 4),
                ])
            lines += _table(
                ["unit", "conditions", "measured", "crash/unmeasured", "gate failures",
                 "mean F1", "min F1", "mean fabrication", "max fabrication",
                 "mean coverage", "mean audit unexplained", "max audit unexplained"], rows)
            lines += ["", f"- micro mean F1={_fmt(robustness.get('micro_mean_f1'))}；"
                      f"macro mean F1={_fmt(robustness.get('macro_mean_f1'))}；"
                      "contribution=global−LOO（按记录/按单元）。", ""]
            rows = []
            for row in robustness.get("loo") or []:
                rows.append([
                    row["held_out"], _fmt(row.get("loo_micro_mean_f1")),
                    _fmt(row.get("micro_contribution")),
                    _fmt(row.get("loo_macro_mean_f1")),
                    _fmt(row.get("macro_contribution")),
                ])
            lines += _table(
                ["held-out", "LOO micro mean F1", "micro contribution",
                 "LOO macro mean F1", "macro contribution"], rows)
            lines += [""]
        psel = loo["perturbation"].get("gate_threshold_selection") or {}
        if psel.get("global_optimum"):
            lines += ["### 3.5 扰动条件下的门槛乘数选择（含 baseline 条件；崩溃/缺 dump=不通过）", ""]
            rows = []
            for key, rate in (psel.get("global_pass_rate_by_multiplier") or {}).items():
                rows.append([key, f"{rate.get('passed')}/{rate.get('records')}",
                             _pct(rate.get("pass_rate_all")),
                             _pct(rate.get("pass_rate_measured"))])
            lines += _table(
                ["multiplier", "passed/records", "pass rate (all)", "pass rate (measured)"],
                rows)
            lines += ["", f"- global optimum：k={psel['global_optimum'].get('multiplier')}，"
                      f"pass_rate_all={_pct(psel['global_optimum'].get('pass_rate_all'))}",
                      f"- 逐曲最优≠全局最优的单元："
                      f"{psel.get('per_unit_optimum_differs_from_global') or '无'}", ""]
            rows = []
            for unit, entry in (psel.get("per_unit") or {}).items():
                rates = entry.get("pass_rate_all_by_multiplier") or {}
                rows.append([
                    unit, entry.get("records"), entry.get("measured"),
                    entry.get("crash_or_unmeasured"),
                    *[_pct(rates.get(key)) for key in
                      ("0.90", "0.95", "1.00", "1.05", "1.10")],
                    entry.get("oracle_multiplier"), _pct(entry.get("oracle_pass_rate")),
                ])
            lines += _table(
                ["unit", "records", "measured", "crash/unmeasured",
                 "rate@0.90", "rate@0.95", "rate@1.00", "rate@1.05", "rate@1.10",
                 "oracle k", "oracle rate"], rows)
            rows = []
            for row in psel.get("loo") or []:
                rows.append([
                    row["held_out"], row["selected_multiplier"],
                    _pct(row.get("held_out_pass_rate")),
                    row["oracle_multiplier"], _pct(row.get("oracle_pass_rate")),
                    row["global_optimum_multiplier"],
                    _pct(row.get("global_optimum_pass_rate_on_held_out")),
                    _fmt(row.get("selection_regret")),
                ])
            lines += [""]
            lines += _table(
                ["held-out", "LOO selected k", "LOO pass rate", "oracle k",
                 "oracle rate", "global k", "global rate on held-out", "regret"], rows)
            lines += [""]

    if sensitivity:
        lines += ["## 4. 敏感性（门槛 ±5%/±10%；只读，不改 thresholds.toml）", ""]
        self_check = sensitivity.get("self_check") or {}
        lines += [f"- 乘数 1.00 自检（合成门 vs content_status）："
                  f"{self_check.get('composite_at_1.0_matches_content_status')}；"
                  f"mismatches={self_check.get('mismatches')}", ""]
        rows = []
        for gate, spec in (sensitivity.get("gates") or {}).items():
            base = spec.get("baseline") or {}
            pert = spec.get("perturbation") or {}
            pert_mult = pert.get("multipliers") or {}
            def pert_rate(multiplier: str) -> str:
                entry = pert_mult.get(multiplier) or {}
                return (f"{entry.get('passed')}/{entry.get('measured')}"
                        if entry.get("measured") is not None else "—")
            thresholds = spec.get("thresholds") or {}
            rows.append([
                gate, _fmt(spec.get("threshold"), 4), spec.get("direction"),
                "yes" if spec.get("zero_threshold") else "no",
                *[_fmt(thresholds.get(key), 4) for key in
                  ("0.90", "0.95", "1.00", "1.05", "1.10")],
                " / ".join(f"{key}:{base.get('pass_count', {}).get(key, '—')}"
                           for key in ("0.90", "0.95", "1.00", "1.05", "1.10")),
                " / ".join(f"{key}:{pert_rate(key)}"
                           for key in ("0.90", "0.95", "1.00", "1.05", "1.10")),
            ])
        lines += _table(
            ["gate", "threshold", "dir", "zero", "t@0.90", "t@0.95", "t@1.00",
             "t@1.05", "t@1.10", "baseline pass count", "perturb passed/measured"], rows)
        lines += ["", "> zero 门乘任何 k 仍为 0（零容差），曲面平直属于定义而非过拟合信号；"
                  "`—` 表示无该门测量值（如 staff_gallery 无 measure truth、崩溃记录）。", ""]
        algorithm = sensitivity.get("algorithm_thresholds") or {}
        lines += ["### 4.1 算法阈值静态清单（未测决策影响）", "",
                  f"- status={algorithm.get('status')}；{algorithm.get('reason')}", ""]
        rows = []
        for item in algorithm.get("items") or []:
            scaled = item.get("scaled_values") or {}
            rows.append([
                item.get("rule_id"), item.get("name"), item.get("path"),
                _fmt(item.get("value"), 4),
                _fmt(scaled.get("0.95"), 4), _fmt(scaled.get("0.90"), 4),
                _fmt(scaled.get("1.05"), 4), _fmt(scaled.get("1.10"), 4),
                "not_measured",
            ])
        lines += _table(
            ["rule_id", "const", "source", "value", "×0.95", "×0.90", "×1.05", "×1.10",
             "decision impact"], rows)
        lines += [""]

    if ablation:
        lines += ["## 5. 消融（rescue/规则；不编造）", "",
                  f"- status={ablation.get('status')}；executed={ablation.get('executed')}；"
                  f"trace present={((ablation.get('trace_presence') or {}).get('present'))}",
                  f"- trace files={((ablation.get('trace_presence') or {}).get('trace_files'))}；"
                  f"trace keys={((ablation.get('trace_presence') or {}).get('trace_keys'))}",
                  f"- 原因：{ablation.get('reason')}", ""]
        markers = ablation.get("rescue_markers_observed") or {}
        rows = []
        for unit, info in (markers.get("units") or {}).items():
            rows.append([
                unit, info.get("evidence_count"), info.get("cells"),
                ",".join(str(page) for page in info.get("pages") or []),
                "yes" if (ablation.get("units") or {}).get(unit, {}).get("has_staff_truth")
                else "no",
                info.get("note"),
            ])
        if rows:
            lines += ["### 5.1 现有 dump 中可观测的 rescue 标记（仅 da_shi）", ""]
            lines += _table(
                ["unit", "notehead_score evidence", "cells", "pages", "has staff truth",
                 "note"], rows)
        lines += ["", f"- rest_ablation：{ablation.get('rest_ablation')}",
                  f"- accept→reject TP/FP/FN："
                  f"{(ablation.get('accept_reject_tp_fp_fn') or {}).get('reason')}",
                  f"- future trace 合同：{ablation.get('future_contract')}", ""]

    if ablation_b6:
        exe = ablation_b6.get("exe") or {}
        units = ablation_b6.get("units") or {}
        rules = ablation_b6.get("rules") or {}
        rules_by_unit = ablation_b6.get("rules_by_unit") or {}
        trace_presence = ablation_b6.get("trace_presence") or {}
        budget = ablation_b6.get("budget") or {}
        accept_reject = ablation_b6.get("accept_reject_tp_fp_fn") or {}
        rest_ablation = ablation_b6.get("rest_ablation") or {}
        entry_total = sum(int(item.get("trace_entry_count") or 0)
                          for item in units.values())
        lines += ["### 5.2 B6 trace 消融复跑（新 exe；旧 pilot 的 `ablation.json` 保留）", "",
                  (f"- status={ablation_b6.get('status')}；"
                   f"executed={ablation_b6.get('executed')}；"
                   f"exe sha256=`{str(exe.get('sha256'))[:16]}…`；"
                   f"baseline=`{ablation_b6.get('baseline')}` "
                   f"sha256=`{str(ablation_b6.get('baseline_sha256'))[:16]}…`"),
                  (f"- 单元：{', '.join(units.keys())}；trace files="
                   f"{trace_presence.get('trace_file_count')}；rule_ids={len(rules)}；"
                   f"trace entries={entry_total}"),
                  ("- 口径：`hits = passed 且 accepted`（与 `measure_trace` 同口径）；"
                   "`passed` 但未保留的候选见 JSON `passed_not_accepted`。"), ""]
        rows = []
        for unit, probe in units.items():
            unit_rules = rules_by_unit.get(unit) or {}
            totals: dict[str, dict[str, int]] = {}
            for rule in unit_rules.values():
                bucket = totals.setdefault(rule.get("kind") or "rule",
                                           {"attempts": 0, "hits": 0})
                bucket["attempts"] += int(rule.get("attempts") or 0)
                bucket["hits"] += int(rule.get("hits") or 0)
            pair = {kind: f"{item['attempts']}/{item['hits']}"
                    for kind, item in totals.items()}
            rows.append([
                unit, probe.get("split"), _fmt(probe.get("has_staff_truth")),
                probe.get("trace_entry_count"), probe.get("trace_hits"), len(unit_rules),
                len(probe.get("trace_pages") or []),
                pair.get("rescue", "0/0"), pair.get("override", "0/0"),
                pair.get("gate", "0/0"),
            ])
        lines += _table(
            ["unit", "split", "staff truth", "trace entries", "hits", "rules", "pages",
             "rescue att/hit", "override att/hit", "gate att/hit"], rows)
        lines += [""]
        rows = []
        for rule_id, rule in rules.items():
            reasons = rule.get("reasons") or {}
            top_reason = (max(sorted(reasons.items()), key=lambda item: item[1])[0]
                          if reasons else "—")
            thresholds = rule.get("thresholds") or []
            if len(thresholds) == 1:
                threshold_text = _fmt(thresholds[0], 4)
            elif thresholds:
                threshold_text = (f"{_fmt(min(thresholds), 4)}–"
                                  f"{_fmt(max(thresholds), 4)} ({len(thresholds)} values)")
            else:
                threshold_text = "—"
            score_min, score_max = rule.get("score_min"), rule.get("score_max")
            rows.append([
                rule_id, rule.get("scope"), rule.get("target"), rule.get("kind"),
                rule.get("attempts"), _fmt(rule.get("passed")),
                _fmt(rule.get("accepted")), rule.get("hits"),
                _fmt(rule.get("hit_rate")), rule.get("page_count"),
                rule.get("hit_page_count"),
                "declared" if rule.get("budget_per_page") is not None else "not_declared",
                f"{_fmt(score_min)}–{_fmt(score_max)}", threshold_text, top_reason,
            ])
        lines += _table(
            ["rule_id", "scope", "target", "kind", "attempts", "passed", "accepted", "hits",
             "hit rate", "pages", "hit pages", "budget", "score range", "threshold",
             "top reason"], rows)
        lines += ["", ("逐页 attempts/hits（page 由 `skeleton.measures[].page` 回填；"
                       "B6 无显式每页预算）："), ""]
        rows = []
        for unit, page_rows in (ablation_b6.get("per_page") or {}).items():
            for page in page_rows:
                rows.append([
                    unit, page.get("page"), page.get("attempts"), page.get("hits"),
                    f"{page.get('rescue_attempts')}/{page.get('rescue_hits')}",
                    f"{page.get('override_attempts')}/{page.get('override_hits')}",
                    f"{page.get('gate_attempts')}/{page.get('gate_hits')}",
                ])
        lines += _table(
            ["unit", "page", "attempts", "hits", "rescue att/hit", "override att/hit",
             "gate att/hit"], rows)
        lines += ["",
                  (f"- accept→reject TP/FP/FN：executed={accept_reject.get('executed')}；"
                   f"{accept_reject.get('reason')}"),
                  (f"- 每页预算：budget_status={budget.get('budget_status')}；"
                   f"{budget.get('reason')}"),
                  (f"- rest_ablation（rests.json A0/A1 变体）：status="
                   f"{rest_ablation.get('status')}；{rest_ablation.get('reason')}"),
                  ("- 本次仅重跑 4 个 dev 单元的 baseline+ablation；未重跑扰动/holdout。"
                   "原 pilot 的 baseline/perturbation/loo/sensitivity/ablation 作为 before "
                   "证据保留，未覆盖。"), ""]

    lines += ["## 6. 复现与产物位置", "",
              "- 原始 dump、扰动输入、stdout/stderr：`build/tmp/c3/pilot/`（生成物，不入库）。",
              ("- B6 续跑 dump：`build/tmp/c3/b6/`；结果 `baseline_b6.json` / "
               "`ablation_b6.json`（旧 pilot 证据未覆盖）。"),
              "- 复跑单个阶段：见 `tools/assessment/protocols/README.md` 与 `README.md`。",
              "- 所有结果均为当前 exe 单次实测；未估算、未跑真实网络、未改生产阈值/代码。", ""]
    return "\n".join(lines) + "\n"


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(description="Render C3 pilot summary markdown")
    parser.add_argument("--results-dir", default=str(RESULTS_DIR))
    parser.add_argument("--out", default=None)
    return parser


def main(argv: list[str] | None = None) -> int:
    args = build_parser().parse_args(argv)
    results_dir = _resolve(args.results_dir)
    text = render_report(results_dir)
    out = _resolve(args.out) if args.out else results_dir / "pilot_summary.md"
    out.write_text(text, encoding="utf-8")
    print(f"[report] wrote {display_path(out)} ({len(text)} chars)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
