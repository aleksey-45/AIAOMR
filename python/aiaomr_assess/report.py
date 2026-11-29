"""assessment 报告：report.json + report.md（skeleton 列、失败项、pending、逐系统 diff）。"""
from __future__ import annotations

import json
from pathlib import Path
from typing import Any

STATUS_ORDER = ("pass", "pending", "fail", "error")


def _fmt(value: Any) -> str:
    if value is None:
        return "—"
    if isinstance(value, list):
        return "[" + ",".join(str(item) for item in value) + "]"
    return str(value)


def _metric_cell(unit: dict[str, Any], name: str) -> str:
    metric = (unit.get("metrics") or {}).get(name)
    if not metric:
        return "—"
    status = metric.get("status", "—")
    if name == "measure_count":
        return (f"{_fmt(metric.get('actual'))}/{_fmt(metric.get('expected'))} {status}")
    if name == "structure_f1":
        value = metric.get("value")
        return f"{value} {status}" if value is not None else status
    if name == "crop_ok":
        return f"{metric.get('crop_count', '—')}/{metric.get('measure_count', '—')} {status}"
    if name == "deterministic":
        return status
    return status


def _systems_metric(unit: dict[str, Any]) -> str:
    metric = (unit.get("metrics") or {}).get("system_count") or {}
    return f"{_fmt(metric.get('actual'))}/{_fmt(metric.get('expected'))}"


def _cells_metric(unit: dict[str, Any]) -> str:
    metric = (unit.get("metrics") or {}).get("system_cells") or {}
    actual = metric.get("actual")
    expected = metric.get("expected")
    if isinstance(actual, list) and isinstance(expected, list):
        return f"{sum(actual)}/{sum(expected)}"
    if isinstance(actual, list):
        scope_cells = (unit.get("truth") or {}).get("scope_display_cells")
        return f"{sum(actual)}/{_fmt(scope_cells)}"
    return "—"


def _measure_sum_metric(unit: dict[str, Any]) -> str:
    metric = (unit.get("metrics") or {}).get("measure_count") or {}
    return f"{_fmt(metric.get('actual'))}/{_fmt(metric.get('expected'))}"


def _full_metric(unit: dict[str, Any], name: str) -> str:
    metric = (unit.get("metrics") or {}).get(name) or {}
    actual = metric.get("actual")
    expected = metric.get("expected")
    if actual is None and expected is None:
        return "—"
    return f"{_fmt(actual)}/{_fmt(expected)}"


def _truth_line(unit: dict[str, Any]) -> str:
    info = unit.get("truth") or {}
    return (f"gp5={info.get('gp5_measures')} empty_runs={len(info.get('empty_runs') or [])} "
            f"truth_scope_cells={info.get('scope_display_cells')} "
            f"truth_scope_sum={info.get('scope_measure_sum')}")


def _measure_metric(unit: dict[str, Any], name: str) -> str:
    measure = unit.get("measure") or {}
    metric = (measure.get("metrics") or {}).get(name) or {}
    if not metric:
        return "—"
    status = metric.get("status", "—")
    observed = metric.get("observed")
    value = metric.get("value")
    if name == "tab_slide_notes":
        # act/exp 计数 + 门状态；V 单元（truth 无滑音）与非 gated 单元只记录 → record
        suffix = "record" if status == "record" or not metric.get("gate") else status
        return f"{_fmt(metric.get('actual'))}/{_fmt(metric.get('expected'))} {suffix}"
    if status == "record":
        # 非门指标：不显示 pass/fail，只显示 record 与参考值（observed 见 review/JSON）
        suffix = "record"
        if name in ("tab_note_f1", "measure_coverage", "abstain_rate",
                    "tab_column_order_ok"):
            return f"{value} {suffix}" if value is not None else suffix
        if name in ("tab_tie_notes", "fabrication", "crop_ok"):
            return (f"{_fmt(metric.get('actual'))}/{_fmt(metric.get('expected'))} "
                    f"{suffix}")
        return suffix
    if name in ("tab_note_f1", "measure_coverage", "abstain_rate",
                "tab_column_order_ok"):
        return f"{value} {status}" if value is not None else status
    if name == "fabrication":
        return f"{_fmt(metric.get('actual'))}/{_fmt(metric.get('expected'))} {status}"
    if name == "tab_tie_notes":
        return f"{_fmt(metric.get('actual'))}/{_fmt(metric.get('expected'))} {status}"
    if name == "crop_ok":
        return f"{_fmt(metric.get('actual'))}/{_fmt(metric.get('expected'))} {status}"
    del observed
    return status


def _audit_by_guess_text(by_guess: dict[str, Any]) -> str:
    return "/".join(f"{name}:{by_guess.get(name, 0)}"
                    for name in ("head", "rest", "tab_digit", "other")
                    if by_guess.get(name))


def _audit_cell(unit: dict[str, Any]) -> str:
    """measure 残差审计列（record-only）：candidates/基线 + 按 guess 分类。"""
    metric = ((unit.get("measure") or {}).get("metrics") or {}).get("audit_candidates") or {}
    if not metric:
        return "—"
    if metric.get("observed") == "pending":
        return "pending"
    text = f"{_fmt(metric.get('actual'))}/{_fmt(metric.get('expected'))}"
    by_guess_text = _audit_by_guess_text(metric.get("by_guess") or {})
    if by_guess_text:
        text += f"（{by_guess_text}）"
    return f"{text} record"


def _smoke_audit_cell(unit: dict[str, Any]) -> str:
    """dev-only smoke 的 residual audit 列：candidates（按 guess）+ 有候选格数/最大残差占比。"""
    audit = (unit.get("smoke") or {}).get("audit") or {}
    if not audit:
        return "—"
    if not audit.get("present"):
        return "pending"
    text = _fmt(audit.get("candidates"))
    by_guess_text = _audit_by_guess_text(audit.get("by_guess") or {})
    if by_guess_text:
        text += f"（{by_guess_text}）"
    text += (f" cells={_fmt(audit.get('cells_with_candidates'))}"
             f" ratio_max={_fmt(audit.get('uncovered_ratio_max'))}")
    return text


def _measure_conflicts_cell(unit: dict[str, Any]) -> str:
    measure = unit.get("measure") or {}
    conflicts = (measure.get("truth_conflicts") or {}).get("cells") or []
    if not conflicts:
        return "—"
    printed = (measure.get("truth_conflicts") or {}).get("printed") or []
    return f"{len(conflicts)}格" + (f"（printed {printed}）" if printed else "")


def _measure_kind(unit: dict[str, Any]) -> str:
    if unit.get("dev_only"):
        return "dev-only"
    measure = unit.get("measure") or {}
    return "record" if measure.get("record_only") else "truth"


def _measure_cells_cell(unit: dict[str, Any]) -> str:
    measure = unit.get("measure") or {}
    if unit.get("dev_only"):
        return f"{_fmt(unit.get('cells'))}"
    return f"{_fmt(measure.get('readable_cells'))}/{_fmt(measure.get('expected_cells'))}"


def _measure_notes_cell(unit: dict[str, Any]) -> str:
    if unit.get("dev_only"):
        return "—"  # dev-only 的 columns/notes 计数见 dev-only smoke 表
    measure = unit.get("measure") or {}
    return (f"{_fmt(measure.get('actual_notes'))}/{_fmt(measure.get('expected_notes'))}")


def _rest_metric_value(metrics: dict[str, Any], name: str,
                       key: str = "observed") -> str:
    metric = metrics.get(name) or {}
    value = metric.get(key)
    if key == "value" and value is None:
        value = metric.get("actual", metric.get("expected"))
    return _fmt(value)


def write_report(report: dict[str, Any], report_path: Path) -> None:
    report_path = Path(report_path)
    report_path.parent.mkdir(parents=True, exist_ok=True)
    report_path.write_text(json.dumps(report, indent=2, ensure_ascii=False) + "\n",
                           encoding="utf-8")
    report_path.with_suffix(".md").write_text(render_markdown(report), encoding="utf-8")


def _page_gate_cell(unit: dict[str, Any]) -> str:
    """页语义门概要：ok/FAIL (mode)；老报告无 checks 时显示 —。"""
    checks = unit.get("checks") or {}
    if "page_gate_ok" not in checks:
        return "—"
    ok = bool(checks.get("page_gate_ok")) and bool(
        checks.get("frame_order_gate_ok", True))
    return f"{'ok' if ok else 'FAIL'} ({checks.get('page_semantics_mode', '?')})"


def _page_sources_text(unit: dict[str, Any]) -> str:
    sources = (unit.get("checks") or {}).get("page_sources") or []
    parts = []
    for entry in sources:
        frames = entry.get("frames")
        if isinstance(frames, list) and frames:
            text = f"{frames[0]}..{frames[-1]}" if len(frames) > 1 else str(frames[0])
        else:
            text = str(entry.get("source_id", ""))
        parts.append(f"p{entry.get('page')}:{text}")
    return "; ".join(parts) if parts else "—"


def render_markdown(report: dict[str, Any]) -> str:
    lines: list[str] = []
    summary = report.get("summary") or {}
    exe = report.get("exe") or {}
    lines.append("# assessment 报告")
    lines.append("")
    lines.append(f"- 生成时间：{report.get('generated_at')}")
    lines.append(f"- 模式：`--until {report.get('until', report.get('mode'))}`")
    lines.append(f"- 结论：pass={summary.get('pass', 0)} pending={summary.get('pending', 0)} "
                 f"fail={summary.get('fail', 0)} error={summary.get('error', 0)}；"
                 f"退出码={report.get('exit_code')}")
    if exe:
        lines.append(f"- CLI：`{exe.get('path', '')}` sha256={str(exe.get('sha256', ''))[:12]}… "
                     f"mtime={exe.get('mtime', '')}")
    lines.append(f"- dump 输出：`{report.get('out_root', '')}`")
    lines.append(f"- review 目录：`{report.get('review_root', '')}`")
    lines.append("")
    notes = report.get("notes")
    if notes:
        lines.append(f"> {notes}")
        lines.append("")

    lines.append("## 单元结果")
    lines.append("")
    if report.get("until") == "skeleton":
        lines.append("| class | id | status | systems act/exp | 显示格 act/exp | "
                     "整页格 act/exp | truth区 sum act/exp | 整页 sum act/exp | "
                     "structure_f1 | clef_key_time | multirest | crop | "
                     "deterministic | fatal_free | page 门 | review |")
        lines.append("|---|---|---|---|---|---|---|---|---|---|---|---"
                     "|---|---|---|---|---|")
        for unit in report.get("units", []):
            lines.append(
                f"| {unit.get('class')} | {unit.get('id')} | {unit.get('status')} | "
                f"{_systems_metric(unit)} | {_cells_metric(unit)} | "
                f"{_full_metric(unit, 'full_page_display_cells')} | "
                f"{_measure_sum_metric(unit)} | "
                f"{_full_metric(unit, 'full_page_measure_sum')} | "
                f"{_metric_cell(unit, 'structure_f1')} | "
                f"{_metric_cell(unit, 'clef_key_time_ok')} | "
                f"{_metric_cell(unit, 'multirest_exact')} | {_metric_cell(unit, 'crop_ok')} | "
                f"{_metric_cell(unit, 'deterministic')} | "
                f"{_metric_cell(unit, 'fatal_free')} | {_page_gate_cell(unit)} | "
                f"`{unit.get('review_dir', '')}` |")
    elif report.get("until") == "measure":
        lines.append("| class | id | status | kind | conflicts | cells covered/exp | "
                     "notes scored act/exp | tab_note_f1 | order_ok | tie_notes act/exp | "
                     "tab_slide act/exp | fabrication | coverage | abstain | crop | "
                     "deterministic | fatal_free | audit cand | page 门 | review |")
        lines.append("|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---"
                     "|---|---|---|---|")
        for unit in report.get("units", []):
            measure = unit.get("measure") or {}
            record_tie = (measure.get("metrics") or {}).get("tab_tie_notes") or {}
            lines.append(
                f"| {unit.get('class')} | {unit.get('id')} | {unit.get('status')} | "
                f"{_measure_kind(unit)} | {_measure_conflicts_cell(unit)} | "
                f"{_measure_cells_cell(unit)} | "
                f"{_measure_notes_cell(unit)} | "
                f"{_measure_metric(unit, 'tab_note_f1')} | "
                f"{_measure_metric(unit, 'tab_column_order_ok')} | "
                f"{_fmt(record_tie.get('actual')) if record_tie else '—'}/"
                f"{_fmt(record_tie.get('expected')) if record_tie else '—'} | "
                f"{_measure_metric(unit, 'tab_slide_notes')} | "
                f"{_measure_metric(unit, 'fabrication')} | "
                f"{_measure_metric(unit, 'measure_coverage')} | "
                f"{_measure_metric(unit, 'abstain_rate')} | "
                f"{_measure_metric(unit, 'crop_ok')} | "
                f"{_measure_metric(unit, 'deterministic')} | "
                f"{_measure_metric(unit, 'fatal_free')} | "
                f"{_audit_cell(unit)} | {_page_gate_cell(unit)} | "
                f"`{unit.get('review_dir', '')}` |")
        lines.append("")
        lines.append("## residual audit（record-only，疑似漏检提示）")
        lines.append("")
        lines.append("- 口径：`<dump>/measure/audit.json`（C++ coverage audit，schema 1）记录每格"
                     "未覆盖墨迹与候选；指标 audit_candidates、audit_cells_with_candidates、"
                     "audit_uncovered_ratio_max、audit_candidates_by_guess（head/rest/tab_digit/"
                     "other）、audit_warnings；先 record-only，不参与 verdict、不设硬门，"
                     "阈值标定后再开门。")
        lines.append("- 基线：P 单元与 V/hanabi 候选应为 0；V/da_shi_sui_xiong_kou（dev-only smoke）"
                     "有已知候选（历史 TAB clef 误报，dev-review 待标定，不 fail）。"
                     "缺 audit.json 时列显示 pending（不报错）。")
        lines.append("")
        lines.append("## tab_slide_notes（P 硬门；V 记录）")
        lines.append("")
        lines.append("- 口径：actual=dump note 的 slide_in/slide_out，expected=expected note 的 "
                     "slides 列表；键 (cell,string,fret,slide) 多重集，act/exp 为条数。")
        lines.append("- 门：P 单元（expected class=P）expected>0 要求完全匹配（P=R=1；"
                     "old_man_and_sea 2/2），expected=0 要求 0 误报；V 单元只记录（truth 无滑音"
                     "数据，等 truth 补齐再开硬门）；非 gated 单元只记录（record）。")
        lines.append("- 该门只新增滑音维度，其它指标的分子/分母与判定不变；P 单元除 slide 失配外，"
                     "旧 verdict 不变。")
    else:
        lines.append("| class | id | status | pages | warnings | page gate | review |")
        lines.append("|---|---|---|---|---|---|---|")
        for unit in report.get("units", []):
            purify = unit.get("purify") or {}
            lines.append(f"| {unit.get('class')} | {unit.get('id')} | {unit.get('status')} | "
                         f"{len(purify.get('pages', []))} | "
                         f"{len(purify.get('warnings', []))} | {_page_gate_cell(unit)} | "
                         f"`{unit.get('review_dir', '')}` |")
    lines.append("")

    page_units = [unit for unit in report.get("units", [])
                  if (unit.get("checks") or {}).get("page_semantics_mode")]
    if page_units:
        lines.append("## 页面语义（page gate：purify pages/sources）")
        lines.append("")
        lines.append("- 口径：从 `<dump>/purify/report.json` 的 `pages[].source_id` 解析帧来源。"
                     "`preserve_input_pages`（manifest 显式开启 + ordered_sequence）要求页数>=输入"
                     "帧数（单帧超高切页允许多页）、每页 sources 唯一、页序=输入帧序、page_001 只"
                     "含 frame 0；混合 sources 直接 fail。旧滚动 ordered 允许重叠/混合 sources"
                     "（拼接语义），但 page_001 必须从 frame 0 开始且页首帧非降序；`video_row` 页"
                     "由印刷小节号重排，只校验帧来源可解析且在输入范围。")
        lines.append("- frame_order：声明 top_to_bottom/bottom_to_top 时要求 images 文件名顺序"
                     "与声明方向一致，或 manifest 显式 `frame_order_source: manifest`（assessment "
                     "按 images 数组原序传 CLI）。`page_scope` 目前无消费者，标记 deprecated、"
                     "不参与判定。")
        lines.append("")
        lines.append("| unit | mode | page gate | pages/输入 | failures | page sources |")
        lines.append("|---|---|---|---|---|---|")
        for unit in page_units:
            checks = unit.get("checks") or {}
            failures = checks.get("page_gate_failures") or []
            lines.append(
                f"| {unit.get('class')}/{unit.get('id')} | "
                f"{checks.get('page_semantics_mode')} | {_page_gate_cell(unit)} | "
                f"{checks.get('page_count')}/{checks.get('page_count_expected')} | "
                f"{'; '.join(str(item) for item in failures) or '—'} | "
                f"{_page_sources_text(unit)} |")
        lines.append("")
    staff_units = [unit for unit in report.get("units", [])
                   if unit.get("mode") == "staff"]
    if staff_units:
        lines.append("## staff truth（符头/符干/横梁/符尾/临时记号）")
        lines.append("")
        lines.append("| unit | status | heads act/exp | extra | hollow act/exp | "
                     "stems act/exp | beams act/exp | flags act/exp | hooks act/exp | "
                     "tie_arcs act/exp record | counts | accidentals | bars |")
        lines.append("|---|---|---|---|---|---|---|---|---|---|---|---|---|")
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
            tie_suffix = "pending" if tie_arcs.get("observed") == "pending" else "record"
            lines.append(
                f"| {unit.get('class')}/{unit.get('id')} | {unit.get('status')} | "
                f"{_fmt(head.get('actual'))}/{_fmt(head.get('expected'))} | "
                f"{_fmt((metrics.get('head_precision_extra') or {}).get('actual'))} | "
                f"{_fmt(hollow.get('actual'))}/{_fmt(hollow.get('expected'))} | "
                f"{_fmt(totals_actual.get('stems'))}/{_fmt(totals_expected.get('stems'))} | "
                f"{_fmt(totals_actual.get('beams'))}/{_fmt(totals_expected.get('beams'))} | "
                f"{_fmt(totals_actual.get('flags'))}/{_fmt(totals_expected.get('flags'))} | "
                f"{_fmt(totals_actual.get('hooks'))}/{_fmt(totals_expected.get('hooks'))} | "
                f"{_fmt(tie_arcs.get('actual'))}/{_fmt(tie_arcs.get('expected'))} "
                f"{tie_suffix} | "
                f"{counts.get('status')}（{_fmt(counts.get('value'))} bars） | "
                f"{_fmt(accidentals.get('bars'))} bars / "
                f"{_fmt(accidentals.get('failed'))} fail（{accidentals.get('status')}） | "
                f"{_fmt(bars.get('present'))}/{_fmt(bars.get('expected'))} |")
        lines.append("")
        lines.append("说明：tie 弧检测先 record（记录项，不设硬门、不影响 verdict）；expected 仅 "
                     "intra-bar tie（同 string 相邻，前音 tieOrigin + 当前音 tieFromPrevious；"
                     "跨小节 tie 不计；gallery 8 条）；旧 staff schema 无 connectors → pending。")
        lines.append("")

    if report.get("until") == "skeleton":
        lines.append("## expected 计数（truth 换算）")
        lines.append("")
        lines.append("| unit | gp5 小节 | 空小节段 | truth_scope 显示格 | "
                     "truth_scope sum | 整页显示格（记录） | 整页 sum（记录） |")
        lines.append("|---|---|---|---|---|---|---|")
        for unit in report.get("units", []):
            truth_info = unit.get("truth") or {}
            lines.append(
                f"| {unit.get('id')} | {_fmt(truth_info.get('gp5_measures'))} | "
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

        failures = [(unit, line) for unit in report.get("units", [])
                    for line in unit.get("failures") or []]
        lines.append("## 失败项（unit + metric + actual/expected）")
        lines.append("")
        if failures:
            for unit, line in failures:
                lines.append(f"- `{unit.get('class')}/{unit.get('id')}` {line}")
        else:
            lines.append("- 无（当前全部硬门通过）")
        lines.append("")

        pending = [(unit, line) for unit in report.get("units", [])
                   for line in unit.get("pending") or []]
        lines.append("## pending（硬门待接线/待冻结，不算通过）")
        lines.append("")
        if pending:
            for unit, line in pending:
                lines.append(f"- `{unit.get('class')}/{unit.get('id')}` {line}")
        else:
            lines.append("- 无（硬门所需字段都已接线）")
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
        lines.append("| unit | kind | gp5 小节 | truth 显示格 | truth 新弹响 | truth tie_in | "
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
                f"{_fmt(truth_info.get('gp5_measures'))} | "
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
            lines.append("| unit | cells | columns | notes | abstained | audit cand | schema | "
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

        failures = [(unit, line) for unit in report.get("units", [])
                    for line in unit.get("failures") or []]
        errors = [(unit, unit.get("error")) for unit in report.get("units", [])
                  if unit.get("status") == "error" and unit.get("error")]
        lines.append("## 失败项（unit + metric + actual/expected）")
        lines.append("")
        if failures:
            for unit, line in failures:
                lines.append(f"- `{unit.get('class')}/{unit.get('id')}` {line}")
                diff_cells = (unit.get("measure") or {}).get("diff_cells") or []
                if diff_cells:
                    lines.append(f"  - 前 5 个差异显示格：{diff_cells}")
        elif not errors:
            lines.append("- 无（当前全部硬门通过）")
        else:
            lines.append("- 无硬门失败（error 单元见下）")
        lines.append("")
        if errors:
            lines.append("## 错误（工具/数据，退出码 2）")
            lines.append("")
            for unit, error in errors:
                lines.append(f"- `{unit.get('class')}/{unit.get('id')}` {error}")
            lines.append("")

        pending = [(unit, line) for unit in report.get("units", [])
                   for line in unit.get("pending") or []]
        lines.append("## pending（硬门待接线/待冻结，不算通过）")
        lines.append("")
        if pending:
            for unit, line in pending:
                lines.append(f"- `{unit.get('class')}/{unit.get('id')}` {line}")
        else:
            lines.append("- 无（硬门所需字段都已接线）")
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

                lines.append(
                    f"| {unit.get('class')}/{unit.get('id')} | "
                    f"{'present' if rest_info.get('dump_present') else 'missing'} | "
                    f"{_fmt(rest_info.get('variant'))} | "
                    f"{_fmt(rest_info.get('expected_rest_cells'))}/"
                    f"{_fmt(rest_info.get('expected_rest_glyphs'))} | "
                    f"{_fmt(rest_info.get('actual_rest_glyphs'))} | "
                    f"{_rest_metric_value(metrics, 'rest_glyph_f1', 'value')} "
                    f"{_rest_metric_value(metrics, 'rest_glyph_f1')} | "
                    f"{_fmt(rest_info.get('cell_exact_ok'))}/"
                    f"{_fmt(rest_info.get('cell_exact_total'))} | "
                    f"{_fmt(rest_info.get('fabrication'))} | "
                    f"{_fmt(rest_info.get('whole_half_confusion'))} | "
                    f"{_fmt(rest_info.get('tab_clear_violations'))} "
                    f"（列检查 {_fmt(tab_clear.get('columns_checked'))}/"
                    f"未验证 {_fmt(tab_clear.get('unverified_columns'))}） | "
                    f"{_rest_metric_value(metrics, 'rest_coverage', 'value')} | "
                    f"{_rest_metric_value(metrics, 'rest_abstain_rate', 'value')} |")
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

    if report.get("notes_detail"):
        lines.append("## 备注")
        lines.append("")
        for note in report["notes_detail"]:
            lines.append(f"- {note}")
        lines.append("")
    return "\n".join(lines) + "\n"


__all__ = ["render_markdown", "write_report"]
