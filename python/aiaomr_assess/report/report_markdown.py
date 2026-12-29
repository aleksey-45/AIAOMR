"""report markdown 渲染：头部与单元结果/页面语义表（从 report.py 拆出）。"""
from __future__ import annotations

from typing import Any

from .report_c6 import render_c6_section
from .report_cells import (
    _audit_cell,
    _cells_metric,
    _fmt,
    _full_metric,
    _measure_cells_cell,
    _measure_conflicts_cell,
    _measure_kind,
    _measure_metric,
    _measure_notes_cell,
    _measure_sum_metric,
    _metric_cell,
    _page_gate_cell,
    _page_sources_text,
    _systems_metric,
)
from .report_sections import _render_sections


def _truth_dev_counts(report: dict[str, Any], summary: dict[str, Any], *,
                      gate: bool = False) -> tuple[int, int, int, int]:
    """report 顶部拆分：优先 summary 字段；旧报告缺字段时按 units 的 status 回算。"""
    units = [unit for unit in report.get("units", []) if isinstance(unit, dict)]
    truth_units = summary.get("truth_units")
    truth_pass = summary.get("truth_pass")
    dev_units = summary.get("dev_smoke_units")
    dev_pass = summary.get("dev_smoke_pass")
    if truth_units is None or truth_pass is None:
        truth_results = [unit for unit in units if not unit.get("dev_only")]
        truth_units = len(truth_results)
        truth_pass = sum(1 for unit in truth_results
                         if _unit_status(unit, gate=gate) == "pass")
    if dev_units is None or dev_pass is None:
        dev_results = [unit for unit in units if unit.get("dev_only")]
        dev_units = len(dev_results)
        dev_pass = sum(1 for unit in dev_results
                       if _unit_status(unit, gate=gate) == "pass")
    return int(truth_units), int(truth_pass), int(dev_units), int(dev_pass)


def _unit_status(unit: dict[str, Any], *, gate: bool = False) -> Any:
    return (unit.get("gate_status") or unit.get("status")) if gate else unit.get("status")


def render_markdown(report: dict[str, Any]) -> str:
    """把 report dict 渲染成 markdown 文本。"""
    lines: list[str] = []
    summary = report.get("summary") or {}
    exe = report.get("exe") or {}
    lines.append("# assessment 报告")
    lines.append("")
    lines.append(f"- 生成时间：{report.get('generated_at')}")
    lines.append(f"- 模式：`--until {report.get('until', report.get('mode'))}`")
    lines.append(f"- 结论：pass={summary.get('pass', 0)} pending={summary.get('pending', 0)} "
                 f"fail={summary.get('fail', 0)} error={summary.get('error', 0)}；"
                 f"退出码={report.get('exit_code')}；"
                 f"informational_pending={summary.get('informational_pending_units', 0)}")
    truth_units, truth_pass, dev_smoke_units, dev_smoke_pass = _truth_dev_counts(
        report, summary)
    lines.append(f"- 口径拆分：truth_units={truth_units} truth_pass={truth_pass}；"
                 f"dev_smoke_units={dev_smoke_units} dev_smoke_pass={dev_smoke_pass}"
                 "（pass 总数为两者之和；truth 单元含缺 expected 退回 purify smoke 的单元，"
                 "dev-only smoke 无 truth、只验证 exit/schema/计数）")
    pending_units = [unit for unit in report.get("units", [])
                     if (unit.get("gate_status") or unit.get("status")) == "pending"
                     and isinstance(unit, dict)]
    if pending_units:
        lines.append("- pending 原因（gate pending，会阻止通过）：")
        for unit in pending_units:
            lines_for_unit = [str(item) for item in (unit.get("pending") or [])] \
                or ["（无 pending 明细）"]
            for item in lines_for_unit:
                lines.append(f"  - `{unit.get('class')}/{unit.get('id')}` {item}")
    formal_failures = [(unit, str(unit.get("formal_failure")))
                        for unit in report.get("units", [])
                        if isinstance(unit, dict) and unit.get("formal_failure")]
    if formal_failures:
        lines.append("- formal 失败原因（正式交付条件未满足）：")
        for unit, reason in formal_failures:
            lines.append(f"  - `{unit.get('class')}/{unit.get('id')}` {reason}")
    informational_pending_count = summary.get("informational_pending_units")
    if informational_pending_count is None:
        informational_pending_count = len(report.get("informational_pending") or [])
    if informational_pending_count:
        lines.append(f"- informational pending：{informational_pending_count} 个单元"
                     "（记录项/备注，不影响退出码；明细见 informational pending 节）")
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
    if report.get("formal") and isinstance(report.get("gate_summary"), dict):
        gate = report.get("gate_summary") or {}
        formal = summary or {}
        gate_truth_units, gate_truth_pass, gate_dev_units, gate_dev_pass = _truth_dev_counts(
            report, gate, gate=True)
        lines.append(
            f"- 口径分列：formal（交付）pass={formal.get('pass', 0)} "
            f"pending={formal.get('pending', 0)} fail={formal.get('fail', 0)} "
            f"error={formal.get('error', 0)}；gate（降级前）pass={gate.get('pass', 0)} "
            f"pending={gate.get('pending', 0)} fail={gate.get('fail', 0)} "
            f"error={gate.get('error', 0)}；gate truth_pass={gate_truth_pass}/"
            f"{gate_truth_units} dev_smoke_pass={gate_dev_pass}/{gate_dev_units}；"
            f"degraded={len(report.get('degraded') or [])}")
        lines.append("")

    lines.extend(render_c6_section(report))

    lines.append("## 单元结果")
    lines.append("")
    if report.get("until") == "skeleton":
        lines.append("| class | id | status | systems act/exp | 显示格 act/exp | "
                     "整页格 act/exp | truth区 sum act/exp | 整页 sum act/exp | "
                     "structure_f1 | clef_key_time_ok | clef_ok | key_ok | time_ok | "
                     "clef_changes | key_changes | multirest | crop | "
                     "deterministic | fatal_free | page 门 | review |")
        lines.append("|" + "---|" * 21)
        for unit in report.get("units", []):
            lines.append(
                f"| {unit.get('class')} | {unit.get('id')} | {unit.get('status')} | "
                f"{_systems_metric(unit)} | {_cells_metric(unit)} | "
                f"{_full_metric(unit, 'full_page_display_cells')} | "
                f"{_measure_sum_metric(unit)} | "
                f"{_full_metric(unit, 'full_page_measure_sum')} | "
                f"{_metric_cell(unit, 'structure_f1')} | "
                f"{_metric_cell(unit, 'clef_key_time_ok')} | "
                f"{_metric_cell(unit, 'clef_ok')} | "
                f"{_metric_cell(unit, 'key_ok')} | "
                f"{_metric_cell(unit, 'time_ok')} | "
                f"{_metric_cell(unit, 'clef_changes')} | "
                f"{_metric_cell(unit, 'key_changes')} | "
                f"{_metric_cell(unit, 'multirest_exact')} | {_metric_cell(unit, 'crop_ok')} | "
                f"{_metric_cell(unit, 'deterministic')} | "
                f"{_metric_cell(unit, 'fatal_free')} | {_page_gate_cell(unit)} | "
                f"`{unit.get('review_dir', '')}` |")
    elif report.get("until") == "measure":
        lines.append("| class | id | status | kind | conflicts | cells covered/exp | "
                     "notes scored act/exp | tab_note_f1 | order_ok | tie_notes act/exp | "
                     "tab_slide act/exp | fabrication | coverage | abstain | crop | "
                     "deterministic | fatal_free | audit ratio | page 门 | review |")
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
        lines.append("## residual audit（record-only，覆盖率观测）")
        lines.append("")
        lines.append("- 口径：`<dump>/measure/audit.json`（C++ coverage audit，schema 1）只记录"
                     "每格残差墨迹覆盖率与 warnings；指标 audit_uncovered_ratio_max、"
                     "audit_warnings；candidate/site 链路已删除，不再输出 audit_candidates/"
                     "audit_cells_with_candidates/audit_candidates_by_guess；record-only，"
                     "不参与 verdict、不设硬门。")
        lines.append("- 缺 audit.json 时列显示 pending（不报错）；audit truth 在 harness 中按 "
                     "skipped（candidate pipeline removed）处理，不计算 site P/R/F1。")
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
                     "按 images 数组原序传 CLI）。")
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
    _render_sections(lines, report)
    return "\n".join(lines) + "\n"
