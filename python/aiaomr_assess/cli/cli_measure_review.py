"""measure review 写盘与评测结果口径段（从 cli.py 拆出）。"""
from __future__ import annotations

from pathlib import Path
from typing import Any

from .cli_units import Unit


def _measure_truth_info(expected: dict[str, Any]) -> dict[str, Any]:
    """measure truth 概要（从 expected/measure.json 的 truth/truth_scope 读；真值已对账）。"""
    scope = expected.get("truth_scope") or {}
    truth = expected.get("truth") or {}
    return {
        "path": truth.get("path"),
        "gp5_measures": truth.get("gp5_measures"),
        "string_count": truth.get("string_count"),
        "notes_total": truth.get("notes_total"),
        "rest_beats": truth.get("rest_beats"),
        "tie_in_total": truth.get("tie_in_total"),
        "scope_kind": scope.get("kind"),
        "scope_printed_from": scope.get("printed_from"),
        "scope_printed_to": scope.get("printed_to"),
        "scope_display_cells": scope.get("display_cells"),
        "scope_measure_sum": scope.get("sum_multi_rest"),
        "scope_notes": scope.get("note_count"),
        "record_only": bool(expected.get("record_only")),
        "pending": list(expected.get("pending") or []),
    }


def _write_measure_review(review_dir: Path, unit: Unit, expected: dict[str, Any],
                          truth_info: dict[str, Any], evaluation: dict[str, Any],
                          exit_code: int, conflicts_md: Path | None = None) -> Path:
    """review 目录平铺的 measure_review.md（TAB-only：列/音/tie/顺序/覆盖/truth 冲突）。"""
    metrics = evaluation["metrics"]
    conflicts = evaluation.get("truth_conflicts") or {}
    conflict_cells = list(conflicts.get("cells") or [])
    total_notes = evaluation.get("total_notes", 0)
    total_ties = evaluation.get("total_ties", 0)
    excluded_notes = evaluation.get("excluded_conflict_notes", 0)
    excluded_ties = evaluation.get("excluded_conflict_ties", 0)
    scored_new = evaluation.get("actual_notes", 0)
    scored_ties = evaluation.get("actual_ties", 0)
    lines = [
        f"# measure review — {unit.cls}/{unit.unit_id}（TAB-only）",
        "",
        f"- status：**{evaluation['status']}**（CLI exit={exit_code}，schema={evaluation['schema']}）",
        (f"- expected：cells={evaluation['expected_cells']} 参与评分新弹响="
         f"{evaluation['expected_notes']} tie_in={evaluation['expected_ties']} "
         f"record_only={evaluation['record_only']}"),
        (f"- truth：gp5 小节={truth_info.get('gp5_measures')} 音数={truth_info.get('notes_total')} "
         f"tie_in_total={truth_info.get('tie_in_total')}"),
        (f"- 最终产物：{unit.unit_id}.gp5（本目录）"
         if (review_dir / f"{unit.unit_id}.gp5").is_file() else "- 最终产物：缺失"),
        "",
        "### 计数口径（避免歧义）",
        "",
        (f"- total_notes（全部 expected 范围内实际新弹响）={total_notes}；"
        f"total_tied={total_ties}；total_columns={evaluation.get('total_columns', 0)}"),
        (f"- excluded_conflict_notes（truth_conflicts 格内实际音）={excluded_notes}；"
        f"excluded_conflict_tied={excluded_ties}；"
        f"excluded_conflict_columns={evaluation.get('excluded_conflict_columns', 0)}"),
        (f"- scored_new（排除冲突后被评分的实际新弹响）={scored_new}；"
        f"scored_tied={scored_ties}；scored_columns={evaluation.get('scored_columns', 0)}"),
        (f"- 关系：total_notes = excluded_conflict_notes + scored_new = "
         f"{excluded_notes} + {scored_new} = {total_notes}；"
         f"non_abstain cells={evaluation['readable_cells']}/{evaluation['expected_cells']}"),
        "",
        "| metric | status | observed | value | actual | expected | detail |",
        "|---|---|---|---|---|---|---|",
    ]
    for name, metric in metrics.items():
        lines.append(
            f"| {name} | {metric.get('status')} | {metric.get('observed', '—')} | "
            f"{metric.get('value')} | {metric.get('actual')} | {metric.get('expected')} | "
            f"{metric.get('detail', '')} |")
    lines.append("")
    rest_info = evaluation.get("rests") or {}
    if rest_info:
        tab_clear = rest_info.get("tab_clear") or {}
        lines += [
            "## 休止符（R5）",
            "",
            (f"- rests.json：{'present' if rest_info.get('dump_present') else 'missing'}；"
             f"variant={rest_info.get('variant')}；"
             f"rest_ablation={rest_info.get('rest_ablation')}"),
            (f"- expected rest cells/glyphs="
             f"{rest_info.get('expected_rest_cells')}/{rest_info.get('expected_rest_glyphs')}；"
             f"actual glyphs={rest_info.get('actual_rest_glyphs')}；"
             f"cell_exact={rest_info.get('cell_exact_ok')}/{rest_info.get('cell_exact_total')}；"
             f"fabrication={rest_info.get('fabrication')}；"
             f"whole_half_confusion={rest_info.get('whole_half_confusion')}"),
            (f"- rest_tab_clear：violations={rest_info.get('tab_clear_violations')}；"
             f"列检查={tab_clear.get('columns_checked')}、evidence 检查="
             f"{tab_clear.get('evidence_checked')}、列未验证="
             f"{tab_clear.get('unverified_columns')}、完全验证="
             f"{tab_clear.get('fully_verified')}"),
        ]
        for note in rest_info.get("limitations") or []:
            lines.append(f"- 限制：{note}")
        for note in rest_info.get("warnings") or []:
            lines.append(f"- warning：{note}")
        cell_variants = rest_info.get("cell_variants") or {}
        if cell_variants:
            lines.append(f"- 逐格 variant（annotations.rests.json）：{cell_variants}")
        if rest_info.get("unmapped_actual"):
            lines.append(f"- 未识别 kind：{rest_info.get('unmapped_actual')}")
        lines.append("")
    if conflicts.get("cells"):
        lines += [
            "## truth_conflicts（已在 expected 登记，排除出准确率）",
            "",
            (f"- cells={conflict_cells}；printed={conflicts.get('printed')}；"
            f"kind={conflicts.get('kind')}"),
            f"- reason：{conflicts.get('reason')}",
            f"- excluded_from：{conflicts.get('excluded_from')}",
            ("- 说明：这些格是 video/page 与 GP truth 的内容冲突（不是识别差异），已从 "
            "tab_note_f1 / fabrication / tab_column_order_ok 中排除；measure_coverage 仍算。"),
        ]
        if conflicts_md is not None:
            lines.append(f"- 逐格 expected vs actual 摘要：`{conflicts_md.name}`")
        lines.append("")
    else:
        lines += ["## truth_conflicts", "", "- 无（本单元没有登记 page/truth 冲突格）", ""]
    if evaluation["abstain_reasons"]:
        lines.append(f"- abstain 原因：{evaluation['abstain_reasons']}")
    lines.append(
        f"- 真实差异格（已排除 truth_conflicts，前 5）：{evaluation['diff_cells'] or '无'}")
    lines += [
        "",
        "## 人工检查清单（TAB-only）",
        "",
        "- [ ] measure.json 的 measure index 与 skeleton 显示格 index 对齐",
        "- [ ] columns 按 x_ratio 升序、和弦同列多音；x_ratio ∈ 0..1",
        "- [ ] (string,fret) 与裁片 TAB 数字一致；string 1=最低音弦",
        "- [ ] tied 括号块不重复计为新弹响；mute/不可读块有 evidence/label",
        "- [ ] 空列（休止/多小节格）不是 abstain；abstain 有原因码",
        "- [ ] 页级 review 图中 TAB 数字位置与 measure.json 的列/序号一致",
        "- [ ] 已被 truth_conflicts 排除的格已人工核对（见上表 + measure_conflicts.md）",
    ]
    path = review_dir / "measure_review.md"
    path.write_text("\n".join(lines) + "\n", encoding="utf-8")
    return path


def _write_measure_conflicts(review_dir: Path, unit: Unit,
                             evaluation: dict[str, Any]) -> Path | None:
    """冲突格逐格复核清单 measure_conflicts.md（expected vs actual；图见页级 review）。"""
    conflicts = evaluation.get("truth_conflicts") or {}
    details = evaluation.get("conflicts_detail") or []
    if not conflicts.get("cells"):
        return None
    lines = [
        f"# measure truth_conflicts — {unit.cls}/{unit.unit_id}",
        "",
        (f"- cells={conflicts.get('cells')}；printed={conflicts.get('printed')}；"
        f"kind={conflicts.get('kind')}"),
        f"- reason：{conflicts.get('reason')}",
        f"- excluded_from：{conflicts.get('excluded_from')}",
        ("- 处理：这些格不是识别差异，是从 tab_note_f1 / fabrication / "
        "tab_column_order_ok 排除的 truth 冲突；measure_coverage 仍算。"),
        "",
        ("| cell | printed | expected_new | expected_ties | actual_new | actual_ties | "
        "actual_columns |"),
        "|---|---|---|---|---|---|---|",
    ]
    for item in details:
        lines.append(
            f"| {item['cell']} | {item['printed']} | {item['expected_new']} | "
            f"{item['expected_ties']} | {item['actual_new']} | {item['actual_ties']} | "
            f"{item['actual_columns']} |")
    lines += [
        "",
        ("人工核对方法：打开该页 `page_XXX.measure.review.png`（review 目录平铺）与 "
        "`measure.json` 同 index 条目，确认图面 TAB 数字与上表 actual 一致；"
        "若图面与 GP truth 冲突，保持登记并说明证据。"),
    ]
    path = review_dir / "measure_conflicts.md"
    path.write_text("\n".join(lines) + "\n", encoding="utf-8")
    return path


def _write_measure_smoke_review(review_dir: Path, unit: Unit, smoke: dict[str, Any],
                                exit_code: int) -> Path:
    lines = [
        f"# measure review — {unit.cls}/{unit.unit_id}（dev-only smoke，无 truth）",
        "",
        (f"- status：smoke ok={smoke.get('ok')}"
         f"（CLI exit={exit_code}，schema={smoke.get('schema')}）"),
        (f"- cells={smoke.get('cells')} columns={smoke.get('columns')} "
         f"notes={smoke.get('notes')} abstained={smoke.get('abstained')}"),
        (f"- rest dump：present={smoke.get('rest_dump_present')} "
         f"rests={smoke.get('rests')} rest_abstained={smoke.get('rest_abstained')} "
         f"schema_version={smoke.get('rest_schema_version')}"),
        (f"- residual audit：present={(smoke.get('audit') or {}).get('present')} "
         f"cells_with_candidates={(smoke.get('audit') or {}).get('cells_with_candidates')} "
         f"candidates={(smoke.get('audit') or {}).get('candidates')} "
         f"by_guess={(smoke.get('audit') or {}).get('by_guess')} "
         f"uncovered_ratio_max={(smoke.get('audit') or {}).get('uncovered_ratio_max')} "
         "（record-only，不影响 verdict）"),
        f"- problems={smoke.get('problems')}",
        "",
        "本单元无 truth：不比较准确率，只验证 TAB-only schema/计数（dev-only）。",
    ]
    path = review_dir / "measure_review.md"
    path.write_text("\n".join(lines) + "\n", encoding="utf-8")
    return path


def _measure_result_dict(evaluation: dict[str, Any],
                         thresholds: dict[str, Any]) -> dict[str, Any]:
    """measure 评估 -> 单元结果的口径段（run_measure_unit / run_staff_unit 共用）。"""
    return {
        "status": evaluation["status"],
        "schema": evaluation["schema"],
        "metrics": evaluation["metrics"],
        "failures": evaluation["failures"],
        "pending": evaluation["pending"],
        "record_only": evaluation["record_only"],
        "expected_cells": evaluation["expected_cells"],
        "expected_notes": evaluation["expected_notes"],
        "expected_ties": evaluation["expected_ties"],
        "actual_notes": evaluation["actual_notes"],
        "actual_notes_total": evaluation.get("actual_notes_total"),
        "actual_ties": evaluation["actual_ties"],
        "actual_columns": evaluation["actual_columns"],
        "out_of_scope": evaluation.get("out_of_scope") or {},
        "abstained": evaluation["abstained"],
        "abstain_reasons": evaluation["abstain_reasons"],
        "diff_cells": evaluation["diff_cells"],
        "summary": evaluation["summary"],
        "readable_cells": evaluation["readable_cells"],
        "truth_conflicts": evaluation["truth_conflicts"],
        "conflicts_detail": evaluation["conflicts_detail"],
        "total_notes": evaluation["total_notes"],
        "total_ties": evaluation["total_ties"],
        "total_columns": evaluation["total_columns"],
        "excluded_conflict_notes": evaluation["excluded_conflict_notes"],
        "excluded_conflict_ties": evaluation["excluded_conflict_ties"],
        "excluded_conflict_columns": evaluation["excluded_conflict_columns"],
        "scored_columns": evaluation["scored_columns"],
        "rests": evaluation["rests"],
        "rest_ablation": evaluation["rest_ablation"],
        "audit": evaluation.get("audit") or {},
        "thresholds": thresholds,
    }
