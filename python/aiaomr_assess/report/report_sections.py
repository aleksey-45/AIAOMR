"""report markdown 各分节（从 report.py 拆出；由 render_markdown 调用）。"""
from __future__ import annotations

from typing import Any

from .report_cells import (
    _fmt,
    _measure_kind,
    _rest_metric_value,
    _smoke_audit_cell,
)


def _rest_cell(metrics: dict[str, Any], name: str, *, with_observed: bool = False) -> str:
    """休止比率单元格：状态 N/A（0/0 无样本）直接显示 N/A，不显示 0/0 与 pass。"""
    metric = metrics.get(name) or {}
    if metric.get("status") == "N/A":
        return "N/A"
    value = _rest_metric_value(metrics, name, "value")
    if with_observed:
        return f"{value} {_rest_metric_value(metrics, name)}"
    return value


def _unit_lines(report: dict[str, Any], field: str) -> list[tuple[dict[str, Any], str]]:
    return [(unit, line) for unit in report.get("units", [])
            for line in unit.get(field) or []]


def _render_sections(lines: list[str], report: dict[str, Any]) -> None:
    """md 报告余下各节（原地 append，纯搬移）。"""
    staff_units = [unit for unit in report.get("units", [])
                   if unit.get("mode") == "staff"]
    if staff_units:
        lines.append("## staff truth（符头/符干/横梁/符尾/临时记号）")
        lines.append("")
        lines.append("| unit | status | heads act/exp | extra | hollow act/exp | "
                     "stems act/exp | beams act/exp | flags act/exp | hooks act/exp | "
                     "tie_arcs act/exp record | slur_arcs act/exp record | "
                     "legato_slide act/exp gate | shift_slide act/exp gate | "
                     "single_slides act/exp record | "
                     "crop_heads act/exp record | counts | accidentals | bars |")
        lines.append("|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|")
        for unit in staff_units:
            metrics = unit.get("metrics") or {}
            totals_actual = metrics.get("actual_totals") or {}
            totals_expected = metrics.get("expected_totals") or {}
            head = metrics.get("head_recall") or {}
            hollow = metrics.get("hollow") or {}
            accidentals = metrics.get("accidentals") or {}
            bars = metrics.get("bars") or {}
            counts = metrics.get("counts_mismatch_bars") or {}
            tie_arcs = metrics.get("tie_arcs") or {}
            slur_arcs = metrics.get("slur_arcs") or {}
            legato = metrics.get("legato_slide_to") or {}
            shift = metrics.get("shift_slide_to") or {}
            single = metrics.get("single_slides") or {}
            crop_heads = metrics.get("crop_head_coverage") or {}
            head_cell = ("N/A" if head.get("status") == "N/A" else
                         f"{_fmt(head.get('actual'))}/{_fmt(head.get('expected'))}")
            crop_cell = ("N/A" if crop_heads.get("status") == "N/A" else
                         f"{_fmt(crop_heads.get('actual'))}/{_fmt(crop_heads.get('expected'))} "
                         f"{crop_heads.get('status')}")
            tie_suffix = "pending" if tie_arcs.get("observed") == "pending" else "record"
            slur_suffix = "pending" if slur_arcs.get("observed") == "pending" else "record"
            legato_suffix = ("pending" if legato.get("observed") == "pending"
                             else legato.get("status") if legato.get("gate") else "record")
            shift_suffix = ("pending" if shift.get("observed") == "pending"
                            else shift.get("status") if shift.get("gate") else "record")
            single_suffix = ("pending" if single.get("observed") == "pending" else "record")
            lines.append(
                f"| {unit.get('class')}/{unit.get('id')} | {unit.get('status')} | "
                f"{head_cell} | "
                f"{_fmt((metrics.get('head_precision_extra') or {}).get('actual'))} | "
                f"{_fmt(hollow.get('actual'))}/{_fmt(hollow.get('expected'))} | "
                f"{_fmt(totals_actual.get('stems'))}/{_fmt(totals_expected.get('stems'))} | "
                f"{_fmt(totals_actual.get('beams'))}/{_fmt(totals_expected.get('beams'))} | "
                f"{_fmt(totals_actual.get('flags'))}/{_fmt(totals_expected.get('flags'))} | "
                f"{_fmt(totals_actual.get('hooks'))}/{_fmt(totals_expected.get('hooks'))} | "
                f"{_fmt(tie_arcs.get('actual'))}/{_fmt(tie_arcs.get('expected'))} "
                f"{tie_suffix} | "
                f"{_fmt(slur_arcs.get('actual'))}/{_fmt(slur_arcs.get('expected'))} "
                f"{slur_suffix} | "
                f"{_fmt(legato.get('actual'))}/{_fmt(legato.get('expected'))} "
                f"{legato_suffix} | "
                f"{_fmt(shift.get('actual'))}/{_fmt(shift.get('expected'))} "
                f"{shift_suffix} | "
                f"{_fmt(single.get('actual'))}/{_fmt(single.get('expected'))} "
                f"{single_suffix} | "
                f"{crop_cell} | "
                f"{counts.get('status')}（{_fmt(counts.get('value'))} bars） | "
                f"{_fmt(accidentals.get('bars'))} bars / "
                f"{_fmt(accidentals.get('failed'))} fail（{accidentals.get('status')}） | "
                f"{_fmt(bars.get('present'))}/{_fmt(bars.get('expected'))} |")
        lines.append("")
        lines.append("说明：tie 弧检测先 record（记录项，不设硬门、不影响 verdict）；expected 仅 "
                     "intra-bar tie（同 string 相邻，前音 tieOrigin + 当前音 tieFromPrevious；"
                     "跨小节 tie 不计；gallery 8 条）；旧 staff schema 无 connectors → pending。")
        lines.append("slur 弧同样 record：expected 来自 truth.slur_ranges 的独立 slur（kind 缺省/"
                     "slur）；legato_slide/hammer 不冒充独立 slur；没有 slur_ranges 的 truth pending；"
                     "只比较 truth 覆盖的 bars。")
        lines.append("legato/shift SlideTo 是硬门：truth 有 slide_pairs（或 legacy slur_ranges "
                     "legato_slide 别名归一化）时，expected 按 bar 计 truth.slide_pairs 的 "
                     "legato_slide/shift_slide（intra-bar；跨小节 pair 不计），actual 取 staff.json "
                     "cell.slide_pairs 中 kind 匹配且 from_head/to_head>=0 的条目；act/exp、matched、"
                     "diff bars 不符计入 failures → unit fail。truth 无 slide_pairs 标注（kletka/"
                     "gallery/hanabi/old_man）→ pending，不按 expected=0 计；旧 exe schema 无 "
                     "slide_pairs 字段 → pending（不静默通过）。legato 弧融合后不再进 connectors，"
                     "所以不会重复算独立 slur/tie。")
        lines.append("single_slides 仅 record：truth 有 single_slides（v4 truth）时按 bar 计 "
                     "raw slides 中单侧/同 head 斜线（from_head==to_head 或一侧<0）；已融合 pair "
                     "的斜线不重复计，不进 failures/verdict。")
        lines.append("")

    if report.get("until") == "skeleton":
        lines.append("## expected 计数（truth 换算）")
        lines.append("")
        lines.append("| unit | truth 小节 | 空小节段 | truth_scope 显示格 | "
                     "truth_scope sum | 整页显示格（记录） | 整页 sum（记录） |")
        lines.append("|---|---|---|---|---|---|---|")
        for unit in report.get("units", []):
            truth_info = unit.get("truth") or {}
            lines.append(
                f"| {unit.get('id')} | {_fmt(truth_info.get('truth_measures'))} | "
                f"{len(truth_info.get('empty_runs') or [])} | "
                f"{_fmt(truth_info.get('scope_display_cells'))} | "
                f"{_fmt(truth_info.get('scope_measure_sum'))} | "
                f"{_fmt(truth_info.get('full_page_cells'))} | "
                f"{_fmt(truth_info.get('full_page_measure_sum'))} |")
        lines.append("")

        lines.append("## truth 口径 / 图面冲突记录")
        lines.append("")
        for unit in report.get("units", []):
            truth_info = unit.get("truth") or {}
            scope_note = truth_info.get("scope_note")
            marks_note = truth_info.get("marks_note")
            layout_note = truth_info.get("layout_note")
            if not (scope_note or marks_note or layout_note):
                continue
            lines.append(f"### {unit.get('class')}/{unit.get('id')}")
            lines.append("")
            if scope_note:
                lines.append(f"- truth_scope：{scope_note}")
            if truth_info.get("layout_pending"):
                lines.append(f"- 图面布局（systems/每系统格数）**未冻结**："
                             f"{layout_note or '等人工逐系统表'}")
            if marks_note:
                lines.append(f"- {marks_note}")
            lines.append("")

        failures = _unit_lines(report, "failures")
        errors = [(unit, unit.get("error")) for unit in report.get("units", [])
                  if unit.get("status") == "error" and unit.get("error")]
        pending = _unit_lines(report, "pending")
        informational = _unit_lines(report, "informational_pending")
        fail_without_lines = [unit for unit in report.get("units", [])
                              if unit.get("status") == "fail"
                              and not (unit.get("failures") or [])]
        lines.append("## 失败项（unit + metric + actual/expected）")
        lines.append("")
        if failures:
            for unit, line in failures:
                lines.append(f"- `{unit.get('class')}/{unit.get('id')}` {line}")
        elif pending:
            lines.append("- 无硬门失败；但存在 gate pending（见下），pending 不算通过")
        elif errors:
            lines.append("- 无硬门失败（error 单元见下）")
        elif fail_without_lines:
            lines.append("- 无逐条硬门失败记录，但有 status=fail 单元（页语义门/formal 交付"
                         "条件等；原因见顶部与备注）")
        else:
            lines.append("- 无（当前全部硬门通过）")
        lines.append("")
        if errors:
            lines.append("## 错误（工具/数据，退出码 2）")
            lines.append("")
            for unit, error in errors:
                lines.append(f"- `{unit.get('class')}/{unit.get('id')}` {error}")
            lines.append("")
        lines.append("## gate pending（硬门待接线/待冻结，不算通过）")
        lines.append("")
        if pending:
            for unit, line in pending:
                lines.append(f"- `{unit.get('class')}/{unit.get('id')}` {line}")
        else:
            lines.append("- 无（硬门所需字段都已接线）")
        lines.append("")
        lines.append("## informational pending（记录项/备注，不影响退出码）")
        lines.append("")
        if informational:
            for unit, line in informational:
                lines.append(f"- `{unit.get('class')}/{unit.get('id')}` {line}")
        else:
            lines.append("- 无")
        lines.append("")

        expected_notes = [(unit, line) for unit in report.get("units", [])
                          for line in unit.get("expected_pending") or []]
        lines.append("## expected 备注（图面/truth 口径，不参与硬门）")
        lines.append("")
        if expected_notes:
            for unit, line in expected_notes:
                lines.append(f"- `{unit.get('class')}/{unit.get('id')}` {line}")
        else:
            lines.append("- 无")
        lines.append("")

        record_diffs = []
        for unit in report.get("units", []):
            for name, metric in (unit.get("metrics") or {}).items():
                if metric.get("gate") or metric.get("status") == "pass":
                    continue
                if name in ("system_count", "system_cells"):
                    continue
                record_diffs.append((unit, name, metric))
        lines.append("## 记录项差异（不进硬门，供 Lead 判断）")
        lines.append("")
        if record_diffs:
            lines.append("| unit | metric | actual | expected | detail |")
            lines.append("|---|---|---|---|---|")
            for unit, name, metric in record_diffs:
                lines.append(
                    f"| {unit.get('class')}/{unit.get('id')} | {name} | "
                    f"{_fmt(metric.get('actual', metric.get('value')))} | "
                    f"{_fmt(metric.get('expected'))} | {metric.get('detail', '')} |")
        else:
            lines.append("- 无")
        lines.append("")

        mismatch_units = [unit for unit in report.get("units", [])
                          if unit.get("system_cell_mismatches")]
        lines.append("## 逐系统格数 diff（仅列不符的系统）")
        lines.append("")
        if mismatch_units:
            lines.append("| unit | system | page | actual | expected | delta | "
                         "假格候选（measure:width） |")
            lines.append("|---|---|---|---|---|---|---|")
            for unit in mismatch_units:
                for mismatch in unit.get("system_cell_mismatches") or []:
                    suspects = ", ".join(
                        f"{cell['measure_index']}:{cell['width']}"
                        for cell in mismatch.get("suspect_cells") or []) or "—"
                    lines.append(
                        f"| {unit.get('id')} | {mismatch['system']} | {mismatch['page']} | "
                        f"{mismatch['actual']} | {mismatch['expected']} | "
                        f"{mismatch['delta']:+d} | {suspects} |")
        else:
            lines.append("- 无（每系统格数与 expected 一致）")
        lines.append("")

        lines.append("## 假格候选汇总（宽度 < 3×deg）")
        lines.append("")
        false_units = [unit for unit in report.get("units", []) if unit.get("false_cells")]
        if false_units:
            for unit in false_units:
                cells = unit.get("false_cells") or []
                lines.append(f"- `{unit.get('class')}/{unit.get('id')}` {len(cells)} 个: " +
                             ", ".join(f"sys{cell['system']}/m{cell['measure_index']}"
                                       f"(w={cell['width']})" for cell in cells[:20]) +
                             (" …" if len(cells) > 20 else ""))
        else:
            lines.append("- 无")
        lines.append("")
    elif report.get("until") == "measure":
        lines.append("## expected 计数（measure truth；TAB-only）")
        lines.append("")
        lines.append("| unit | kind | truth 小节 | truth 显示格 | truth 新弹响 | truth tie_in | "
                     "scope |")
        lines.append("|---|---|---|---|---|---|---|")
        for unit in report.get("units", []):
            measure = unit.get("measure") or {}
            # staff truth 单元同时跑 measure 门时，measure truth 在 measure 段里；优先用它。
            truth_info = measure.get("truth") or unit.get("truth") or {}
            if unit.get("dev_only"):
                lines.append(f"| {unit.get('id')} | dev-only | — | — | — | — | 无 truth |")
                continue
            lines.append(
                f"| {unit.get('id')} | {_measure_kind(unit)} | "
                f"{_fmt(truth_info.get('truth_measures'))} | "
                f"{_fmt(truth_info.get('scope_display_cells'))} | "
                f"{_fmt(truth_info.get('scope_notes'))} | "
                f"{_fmt(truth_info.get('tie_in_total'))} | "
                f"{_fmt(truth_info.get('scope_kind'))} "
                f"{_fmt(truth_info.get('scope_printed_from'))}–"
                f"{_fmt(truth_info.get('scope_printed_to'))} |")
        lines.append("")

        conflict_units = [
            unit for unit in report.get("units", [])
            if ((unit.get("measure") or {}).get("truth_conflicts") or {}).get("cells")]
        lines.append("## truth_conflicts（expected 登记；已排除出准确率，coverage 仍算）")
        lines.append("")
        if conflict_units:
            lines.append("| unit | cells | printed | kind | excluded_from | reason |")
            lines.append("|---|---|---|---|---|---|")
            for unit in conflict_units:
                meta = (unit.get("measure") or {}).get("truth_conflicts") or {}
                lines.append(
                    f"| {unit.get('class')}/{unit.get('id')} | {meta.get('cells')} | "
                    f"{meta.get('printed')} | {_fmt(meta.get('kind'))} | "
                    f"{meta.get('excluded_from')} | {_fmt(meta.get('reason'))} |")
            lines.append("")
            lines.append("- 说明：这些格是 video/page 与 GP truth 的内容冲突（不是识别差异），"
                         "已从 tab_note_f1 / fabrication / tab_column_order_ok 排除；"
                         "逐格复核见各单元 review 目录 `measure_conflicts.md`。")
        else:
            lines.append("- 无（没有登记 truth_conflicts 的单元）")
        lines.append("")

        dev_units = [unit for unit in report.get("units", []) if unit.get("dev_only")]
        if dev_units:
            lines.append("## dev-only smoke（无 truth：只验证 schema/计数，不算准确率）")
            lines.append("")
            lines.append("| unit | cells | columns | notes | abstained | audit ratio | schema | "
                         "problems |")
            lines.append("|---|---|---|---|---|---|---|---|")
            for unit in dev_units:
                smoke = unit.get("smoke") or {}
                lines.append(
                    f"| {unit.get('class')}/{unit.get('id')} | {_fmt(smoke.get('cells'))} | "
                    f"{_fmt(smoke.get('columns'))} | {_fmt(smoke.get('notes'))} | "
                    f"{_fmt(smoke.get('abstained'))} | {_smoke_audit_cell(unit)} | "
                    f"{_fmt(smoke.get('schema'))} | {smoke.get('problems') or '—'} |")
            lines.append("")

        failures = _unit_lines(report, "failures")
        errors = [(unit, unit.get("error")) for unit in report.get("units", [])
                  if unit.get("status") == "error" and unit.get("error")]
        pending = _unit_lines(report, "pending")
        informational = _unit_lines(report, "informational_pending")
        fail_without_lines = [unit for unit in report.get("units", [])
                              if unit.get("status") == "fail"
                              and not (unit.get("failures") or [])]
        lines.append("## 失败项（unit + metric + actual/expected）")
        lines.append("")
        if failures:
            for unit, line in failures:
                lines.append(f"- `{unit.get('class')}/{unit.get('id')}` {line}")
                diff_cells = (unit.get("measure") or {}).get("diff_cells") or []
                if diff_cells:
                    lines.append(f"  - 前 5 个差异显示格：{diff_cells}")
        elif pending:
            lines.append("- 无硬门失败；但存在 gate pending（见下），pending 不算通过")
        elif errors:
            lines.append("- 无硬门失败（error 单元见下）")
        elif fail_without_lines:
            lines.append("- 无逐条硬门失败记录，但有 status=fail 单元（页语义门/formal 交付"
                         "条件等；原因见顶部与备注）")
        else:
            lines.append("- 无（当前全部硬门通过）")
        lines.append("")
        if errors:
            lines.append("## 错误（工具/数据，退出码 2）")
            lines.append("")
            for unit, error in errors:
                lines.append(f"- `{unit.get('class')}/{unit.get('id')}` {error}")
            lines.append("")

        lines.append("## gate pending（硬门待接线/待冻结，不算通过）")
        lines.append("")
        if pending:
            for unit, line in pending:
                lines.append(f"- `{unit.get('class')}/{unit.get('id')}` {line}")
        else:
            lines.append("- 无（硬门所需字段都已接线）")
        lines.append("")
        lines.append("## informational pending（记录项/备注，不影响退出码）")
        lines.append("")
        if informational:
            for unit, line in informational:
                lines.append(f"- `{unit.get('class')}/{unit.get('id')}` {line}")
        else:
            lines.append("- 无")
        lines.append("")

        expected_notes = [(unit, line) for unit in report.get("units", [])
                          for line in unit.get("expected_pending") or []]
        lines.append("## expected 备注（口径/未冻结项，不参与硬门）")
        lines.append("")
        if expected_notes:
            for unit, line in expected_notes:
                lines.append(f"- `{unit.get('class')}/{unit.get('id')}` {line}")
        else:
            lines.append("- 无")
        lines.append("")

        record_metrics = []
        for unit in report.get("units", []):
            for name, metric in ((unit.get("measure") or {}).get("metrics") or {}).items():
                if metric.get("gate"):
                    continue
                record_metrics.append((unit, name, metric))
        lines.append("## 记录项（record，不参与硬门；observed 仅供判断）")
        lines.append("")
        if record_metrics:
            lines.append("| unit | metric | status | observed | actual | expected | detail |")
            lines.append("|---|---|---|---|---|---|---|")
            for unit, name, metric in record_metrics:
                lines.append(
                    f"| {unit.get('class')}/{unit.get('id')} | {name} | "
                    f"{metric.get('status')} | {_fmt(metric.get('observed'))} | "
                    f"{_fmt(metric.get('actual', metric.get('value')))} | "
                    f"{_fmt(metric.get('expected'))} | {metric.get('detail', '')} |")
        else:
            lines.append("- 无")
        lines.append("")

        rest_units = [unit for unit in report.get("units", [])
                      if (unit.get("measure") or {}).get("rests")]
        lines.append("## 休止符（R5）")
        lines.append("")
        lines.append("门：expected.gated=true 的单元（P 与 V/hanabi）按阈值硬门；无 truth 单元不评。"
                     "rest_ablation=unavailable（模板匹配 no-op）。")
        lines.append("")
        if rest_units:
            lines.append("| unit | rests.json | variant | expected cells/glyphs | "
                         "actual glyphs | rest_glyph_f1 | cell_exact | fabrication | "
                         "whole/half | tab_clear | coverage | abstain |")
            lines.append("|---|---|---|---|---|---|---|---|---|---|---|---|")
            for unit in rest_units:
                rest_info = (unit.get("measure") or {}).get("rests") or {}
                metrics = (unit.get("measure") or {}).get("metrics") or {}
                tab_clear = rest_info.get("tab_clear") or {}
                cell_exact_metric = metrics.get("rest_cell_exact") or {}
                tab_clear_cell = ("N/A" if (metrics.get("rest_tab_clear") or {}).get(
                    "status") == "N/A" else (
                    f"{_fmt(rest_info.get('tab_clear_violations'))} "
                    f"（列检查 {_fmt(tab_clear.get('columns_checked'))}/"
                    f"未验证 {_fmt(tab_clear.get('unverified_columns'))}）"))

                lines.append(
                    f"| {unit.get('class')}/{unit.get('id')} | "
                    f"{'present' if rest_info.get('dump_present') else 'missing'} | "
                    f"{_fmt(rest_info.get('variant'))} | "
                    f"{_fmt(rest_info.get('expected_rest_cells'))}/"
                    f"{_fmt(rest_info.get('expected_rest_glyphs'))} | "
                    f"{_fmt(rest_info.get('actual_rest_glyphs'))} | "
                    f"{_rest_cell(metrics, 'rest_glyph_f1', with_observed=True)} | "
                    + ("N/A" if cell_exact_metric.get("status") == "N/A" else
                       f"{_fmt(rest_info.get('cell_exact_ok'))}/"
                       f"{_fmt(rest_info.get('cell_exact_total'))}") + " | "
                    f"{_fmt(rest_info.get('fabrication'))} | "
                    f"{_fmt(rest_info.get('whole_half_confusion'))} | "
                    f"{tab_clear_cell} | "
                    f"{_rest_cell(metrics, 'rest_coverage')} | "
                    f"{_rest_cell(metrics, 'rest_abstain_rate')} |")
            lines.append("")
            for unit in rest_units:
                rest_info = (unit.get("measure") or {}).get("rests") or {}
                for note in rest_info.get("warnings") or []:
                    lines.append(f"- `{unit.get('class')}/{unit.get('id')}` warning：{note}")
            lines.append("")
            lines.append("口径与限制：")
            lines.append("")
            for note in ((rest_units[0].get("measure") or {}).get("rests") or {}).get(
                    "limitations") or []:
                lines.append(f"- {note}")
        else:
            lines.append("- 无 rest 评估数据（C++ 未写 rests.json 或 rest 指标未接线）")
        lines.append("")

        lines.append("## 逐格 abstain/差异（TAB 维度）")
        lines.append("")
        abstain_units = [unit for unit in report.get("units", [])
                         if (unit.get("measure") or {}).get("abstain_reasons")]
        if abstain_units:
            for unit in abstain_units:
                measure = unit.get("measure") or {}
                lines.append(f"- `{unit.get('class')}/{unit.get('id')}` "
                             f"abstain={measure.get('abstained')}/{measure.get('expected_cells')}，"
                             f"原因={measure.get('abstain_reasons')}；"
                             f"diff cells={measure.get('diff_cells')}")
        else:
            lines.append("- 无 abstain")
        lines.append("")
    else:
        lines.append("## 说明")
        lines.append("")
        lines.append("- 当前为 purify smoke 模式（默认 `--until purify`）；"
                     "skeleton 硬门需要 `--until skeleton`。")
        lines.append("")
        failures = _unit_lines(report, "failures")
        errors = [(unit, unit.get("error")) for unit in report.get("units", [])
                  if unit.get("status") == "error" and unit.get("error")]
        pending = _unit_lines(report, "pending")
        informational = _unit_lines(report, "informational_pending")
        fail_without_lines = [unit for unit in report.get("units", [])
                              if unit.get("status") == "fail"
                              and not (unit.get("failures") or [])]
        lines.append("## 失败项（unit + check/失败原因）")
        lines.append("")
        if failures:
            for unit, line in failures:
                lines.append(f"- `{unit.get('class')}/{unit.get('id')}` {line}")
        elif pending:
            lines.append("- 无硬门失败；但存在 gate pending（见下），pending 不算通过")
        elif errors:
            lines.append("- 无硬门失败（error 单元见下）")
        elif fail_without_lines:
            lines.append("- 无逐条硬门失败记录，但有 status=fail 单元（页语义门/formal 交付"
                         "条件等；原因见顶部）")
        else:
            lines.append("- 无（当前 purify 模式硬门通过）")
        lines.append("")
        if errors:
            lines.append("## 错误（工具/数据，退出码 2）")
            lines.append("")
            for unit, error in errors:
                lines.append(f"- `{unit.get('class')}/{unit.get('id')}` {error}")
            lines.append("")
        lines.append("## gate pending（硬门待接线/待冻结，不算通过）")
        lines.append("")
        if pending:
            for unit, line in pending:
                lines.append(f"- `{unit.get('class')}/{unit.get('id')}` {line}")
        else:
            lines.append("- 无")
        lines.append("")
        lines.append("## informational pending（记录项/备注，不影响退出码）")
        lines.append("")
        if informational:
            for unit, line in informational:
                lines.append(f"- `{unit.get('class')}/{unit.get('id')}` {line}")
        else:
            lines.append("- 无")
        lines.append("")

    if report.get("notes_detail"):
        lines.append("## 备注")
        lines.append("")
        for note in report["notes_detail"]:
            lines.append(f"- {note}")
        lines.append("")
