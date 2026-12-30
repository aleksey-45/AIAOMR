"""参数解析、汇总与 expected/truth 预加载（从 cli.py 拆出）。"""
from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path
from typing import Any

from ..core import expected as expected_loader
from ..measure import measure_expected as measure_expected_loader
from ..measure import measure_truth as measure_truth_loader
from ..truth import truth as truth_loader
from .cli_pages import INFORMATIONAL_CHECKS
from .cli_units import (
    DEFAULT_EXE,
    EXIT_BAD_ARGS,
    EXIT_FAILED,
    EXIT_OK,
    EXIT_TOOL_ERROR,
    UNTIL_CHOICES,
    Unit,
)


class ArgumentParser(argparse.ArgumentParser):
    """把 argparse 的参数错误映射为退出码 3（0 pass / 1 fail / 2 tool / 3 args）。"""

    def error(self, message: str):
        self.print_usage(sys.stderr)
        print(f"{self.prog}: error: {message}", file=sys.stderr)
        raise SystemExit(EXIT_BAD_ARGS)


def default_run_name(case: str | None, set_dir: str | None) -> str:
    """未给 --run-name 时用 case 名、set 目录名或 all 作为自定义名称。"""
    if case:
        return case
    if set_dir:
        return Path(set_dir).name
    return "all"


def build_parser() -> ArgumentParser:
    parser = ArgumentParser(description="run truth-bearing assessment units")
    parser.add_argument("--set", default=None,
                        help="assessment/P、assessment/P/piano 或 assessment/V/bass（默认全部）")
    parser.add_argument("--instrument", default=None,
                        help="按 instrument 过滤（逗号分隔，如 bass 或 bass,guitar）")
    parser.add_argument("--case", default=None, help="single unit id")
    parser.add_argument("--exe", default=str(DEFAULT_EXE))
    parser.add_argument("--until", default="purify", choices=UNTIL_CHOICES,
                        help="purify (default, M1 smoke) | skeleton | measure (M3)")
    parser.add_argument("--out", default=None,
                        help="dump root; default: temporary dir under build/tmp, removed at exit")
    parser.add_argument("--keep-out", action="store_true",
                        help="keep the default temporary dump root and run2 dir")
    parser.add_argument("--no-deterministic", action="store_true",
                        help="skip second skeleton run (deterministic metric -> pending)")
    parser.add_argument("--review-root", default=None)
    parser.add_argument("--run-name", default=None,
                        help="review 目录自定义名称；默认取 --case/--set 名或 all；"
                             "review 根目录固定 assessment/review（平铺，每次覆盖）")
    parser.add_argument("--report", default=None,
                        help="report path; default: <review-root>/report.json or <out>/report.json")
    parser.add_argument("--timeout", type=int, default=300)
    parser.add_argument("--jobs", type=int, default=1,
                        help="并行跑几个 unit（默认 1；>1 时子进程 AIAOMR_THREADS 自动下调）")
    parser.add_argument("--formal", action="store_true",
                        help="正式模式：只要产出最终 .gp 就不判 fail/pending，内部门问题降级为 warnings")
    parser.add_argument("--json", action="store_true")
    return parser


def _unit_metrics_summary(unit: dict[str, Any]) -> dict[str, Any]:
    """index.json 每单元摘要：status + measure 关键指标（含 record 项 observed）。"""
    measure = unit.get("measure") or {}
    metrics = measure.get("metrics") or {}

    def metric_summary(name: str) -> dict[str, Any] | None:
        metric = metrics.get(name)
        if not metric:
            return None
        return {
            "status": metric.get("status"),
            "observed": metric.get("observed"),
            "gate": bool(metric.get("gate")),
            "value": metric.get("value"),
            "actual": metric.get("actual"),
            "expected": metric.get("expected"),
        }

    summary: dict[str, Any] = {
        "status": unit.get("status"),
        "instrument": unit.get("instrument"),
        "dev_only": bool(unit.get("dev_only")),
        "mode": unit.get("mode"),
        "review_dir": unit.get("review_dir"),
        "pending": list(unit.get("pending") or []),
        "informational_pending": list(unit.get("informational_pending") or []),
    }
    unit_checks = unit.get("checks") or {}
    if "page_gate_ok" in unit_checks:
        summary["page_gate"] = {
            "ok": bool(unit_checks.get("page_gate_ok")) and bool(
                unit_checks.get("frame_order_gate_ok", True)),
            "mode": unit_checks.get("page_semantics_mode"),
            "failures": unit_checks.get("page_gate_failures") or [],
        }
    if measure:
        summary["measure"] = {
            "schema": measure.get("schema"),
            "tab_note_f1": metric_summary("tab_note_f1"),
            "tab_slide_notes": metric_summary("tab_slide_notes"),
            "fabrication": metric_summary("fabrication"),
            "measure_coverage": metric_summary("measure_coverage"),
            "out_of_scope_notes": metric_summary("out_of_scope_notes"),
            "tab_tie_notes": metric_summary("tab_tie_notes"),
            "tab_column_order_ok": metric_summary("tab_column_order_ok"),
            "abstain_rate": metric_summary("abstain_rate"),
            "truth_conflicts": (measure.get("truth_conflicts") or {}).get("cells") or [],
            "excluded_conflict_notes": measure.get("excluded_conflict_notes"),
            "scored_new": measure.get("actual_notes"),
            "scored_tied": measure.get("actual_ties"),
            "out_of_scope": measure.get("out_of_scope") or {},
        }
        rest_info = measure.get("rests") or {}
        if rest_info:
            summary["measure"]["rests"] = {
                "dump_present": bool(rest_info.get("dump_present")),
                "variant": rest_info.get("variant"),
                "rest_ablation": rest_info.get("rest_ablation"),
                "expected_rest_cells": rest_info.get("expected_rest_cells"),
                "expected_rest_glyphs": rest_info.get("expected_rest_glyphs"),
                "actual_rest_glyphs": rest_info.get("actual_rest_glyphs"),
                "rest_glyph_f1": metric_summary("rest_glyph_f1"),
                "rest_cell_exact": metric_summary("rest_cell_exact"),
                "rest_fabrication": metric_summary("rest_fabrication"),
                "whole_half_confusion": metric_summary("whole_half_confusion"),
                "rest_tab_clear": metric_summary("rest_tab_clear"),
                "rest_coverage": metric_summary("rest_coverage"),
                "rest_abstain_rate": metric_summary("rest_abstain_rate"),
            }
    smoke = unit.get("smoke")
    if smoke:
        summary["smoke"] = {key: smoke.get(key) for key in
                            ("ok", "cells", "columns", "notes", "abstained", "schema")}
    return summary


def _update_review_index_summary(review_root: Path, report: dict[str, Any]) -> Path:
    """增量合并 review_root/index.json：保留历史单元，更新/追加本次 report 单元。

    - 本次 report 的 unit 按 (class, id) 替换旧条目并保留 C++ 写的 stages 等字段；
      本次未出现的旧单元保留（review 根只增量替换目标单元，不整体清空）；
    - summary/gate_summary/exit_code 按合并后的全部单元重算；report.json/md 仍是本次 run；
    - 所有非 units 顶层字段与索引字段保留。
    """
    path = Path(review_root) / "index.json"
    index: dict[str, Any] = {}
    if path.is_file():
        try:
            loaded = json.loads(path.read_text(encoding="utf-8"))
            if isinstance(loaded, dict):
                index = loaded
        except (OSError, json.JSONDecodeError):
            index = {}
    index.setdefault("schema_version", 1)
    index["mode"] = "assessment"
    # 目录不再带 run 名（平铺固定 assessment/review），标签只放这里。
    index["run"] = report.get("run_name") or Path(review_root).name
    index["generated_at"] = report.get("generated_at")
    index["report"] = {"json": "report.json", "md": "report.md"}
    if "formal" in report:
        index["formal"] = bool(report.get("formal"))
    existing = index.get("units") if isinstance(index.get("units"), list) else []
    by_key: dict[tuple[str, str, str], dict[str, Any]] = {}
    units: list[dict[str, Any]] = []
    positions: dict[tuple[str, str], int] = {}

    def _remember(item: Any) -> None:
        if not (isinstance(item, dict) and item.get("id")):
            return
        triple = (str(item.get("class")), str(item.get("instrument")), str(item.get("id")))
        by_key[triple] = item
        base = (triple[0], triple[2])
        if base not in positions:
            positions[base] = len(units)
            units.append(item)

    for item in existing:
        _remember(item)
    # C++ 写的 group index（<review-root>/<class>/index.json）也并入：per-unit stages 由 C++ 增量
    # 写（直到 write），只看根 index 会在重建时退回默认阶段，丢掉 staff/measure/write。
    for group in ("P", "V", "S", "single"):
        group_path = Path(review_root) / group / "index.json"
        if not group_path.is_file():
            continue
        try:
            group_index = json.loads(group_path.read_text(encoding="utf-8"))
        except (OSError, json.JSONDecodeError):
            continue
        group_units = group_index.get("units") if isinstance(group_index, dict) else None
        for item in group_units or []:
            _remember(item)
    stages = (["recognition", "purify", "skeleton", "measure"]
              if report.get("until") == "measure"
              else ["recognition", "purify", "skeleton"])
    current_keys: set[str] = set()
    for unit in report.get("units") or []:
        cls = unit.get("class")
        uid = unit.get("id")
        base = (str(cls), str(uid))
        current_keys.add(f"{cls}/{uid}")
        key = (str(cls), str(unit.get("instrument")), str(uid))
        if base in positions:
            pos = positions[base]
            item = dict(by_key.get(key) or units[pos])
            units[pos] = item
        else:
            item = dict(by_key.get(key) or {})
            positions[base] = len(units)
            units.append(item)
        item["class"] = cls
        item["instrument"] = unit.get("instrument")
        item["id"] = uid
        item.setdefault("stages", stages)
        item.update(_unit_metrics_summary(unit))
        if unit.get("gate_status") is not None:
            item["gate_status"] = unit.get("gate_status")
    index["units"] = units
    merged_results = [
        {
            "class": item.get("class"),
            "id": item.get("id"),
            "instrument": item.get("instrument"),
            "status": item.get("status"),
            "dev_only": bool(item.get("dev_only")),
            "pending": list(item.get("pending") or []),
            "informational_pending": list(item.get("informational_pending") or []),
            **(({"gate_status": item.get("gate_status")})
               if item.get("gate_status") is not None else {}),
        }
        for item in units
    ]
    summary = _summarize(merged_results)
    gate_summary = _gate_summary(merged_results)
    summary["dev_only"] = sum(1 for item in merged_results if item["dev_only"])
    summary["informational_pending_units"] = sum(
        1 for item in merged_results if item["informational_pending"])
    gate_summary["dev_only"] = summary["dev_only"]
    gate_summary["informational_pending_units"] = summary["informational_pending_units"]
    index["summary"] = summary
    index["gate_summary"] = gate_summary
    index["exit_code"] = _exit_code(merged_results)
    existing_degraded = [entry for entry in (index.get("degraded") or [])
                        if isinstance(entry, dict) and entry.get("unit") not in current_keys]
    index["degraded"] = existing_degraded + list(report.get("degraded") or [])
    path.write_text(json.dumps(index, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
    return path

def _formal_degraded_items(result: dict[str, Any]) -> list[str]:
    """收集 formal 降级前的 gate 失败/pending 条目（degraded[] 的原始失败清单）。"""
    failed: list[str] = []
    checks = result.get("checks") or {}
    for name, value in checks.items():
        if value is False and name not in INFORMATIONAL_CHECKS:
            failed.append(f"check:{name}")
    for component in ("staff", "measure"):
        obj = result.get(component)
        if not isinstance(obj, dict):
            continue
        if obj.get("status") not in (None, "pass"):
            failed.append(f"{component}:status={obj.get('status')}")
        for name, metric in (obj.get("metrics") or {}).items():
            if not isinstance(metric, dict):
                continue
            status = metric.get("status")
            if status == "fail" or (status == "pending" and metric.get("gate")):
                failed.append(f"{component}:{name}")
    if not failed:
        gate_status = result.get("status")
        if gate_status not in (None, "pass"):
            failed.append(f"status:{gate_status}")
    return failed


def _formalize_result(result: dict[str, Any]) -> dict[str, Any]:
    """正式模式：最终 .gp 已产出即视为交付通过，但 gate 结果不消失。

    每个 unit 始终带 `formal` / `gate_status` / `degraded[]`：`gate_status` 是降级前
    的内部 gate 状态，`degraded[]` 是原失败/ pending 的 checks/metrics 清单；
    formal 只把最终 `status` 记 pass，summary 与 gate_summary 在报告中分列。
    正式交付通过必须同时满足 final_gp 存在且 CLI exit=0：gate 本已 pass 但缺 .gp/
    非 0 退出（如 purify-only）不得计 formal pass，status 记为 fail 并保留 gate_status。
    """
    result["formal"] = True
    gate_status = result.get("status")
    result["gate_status"] = gate_status
    if gate_status == "error":
        result["degraded"] = []
        return result
    missing: list[str] = []
    if not result.get("final_gp"):
        missing.append("missing_final_gp")
    if result.get("exit_code") != 0:
        missing.append("exit_code!=0")
    if gate_status == "pass":
        result["degraded"] = []
        if missing:
            result["status"] = "fail"
            reason = ("formal: gate_status=pass 但未满足正式交付条件（"
                      + ", ".join(missing) + "）；不计 formal pass")
            result["formal_failure"] = reason
            warnings = list(result.get("warnings") or [])
            warnings.append(reason)
            result["warnings"] = warnings
        return result
    if missing:
        # 未产出最终 .gp 或 CLI 非 0：不能降级，gate 失败仍以原 status 暴露。
        result["degraded"] = []
        result["formal_failure"] = (
            "formal: 未满足正式交付条件（" + ", ".join(missing) +
            "）；gate_status=" + str(gate_status) + " 不降级")
        return result
    failed = _formal_degraded_items(result)
    warnings = list(result.get("warnings") or [])
    warnings.append(
        "formal: 已产出最终 .gp；内部 gate status=" + str(gate_status) +
        " 降级为 warning" + ("（" + ", ".join(failed[:12]) + "）" if failed else ""))
    result["status"] = "pass"
    result["degraded"] = failed
    result["warnings"] = warnings
    return result


def _count_statuses(results: list[dict[str, Any]], *, gate: bool = False) -> dict[str, int]:
    summary = {"units": len(results), "pass": 0, "fail": 0, "pending": 0, "error": 0}
    for result in results:
        status = result.get("gate_status", result.get("status")) if gate else result.get("status")
        if status in summary:
            summary[status] += 1
        else:
            summary["fail"] += 1
    return summary


def _by_instrument(
    results: list[dict[str, Any]], *, gate: bool = False,
) -> dict[str, dict[str, int]]:
    grouped: dict[str, list[dict[str, Any]]] = {}
    for result in results:
        grouped.setdefault(str(result.get("instrument") or "unknown"), []).append(result)
    return {name: _count_statuses(grouped[name], gate=gate) for name in sorted(grouped)}


def _summarize(results: list[dict[str, Any]]) -> dict[str, Any]:
    return {**_count_statuses(results), **_truth_dev_split(results),
            "by_instrument": _by_instrument(results)}


def _truth_dev_split(results: list[dict[str, Any]], *,
                     gate: bool = False) -> dict[str, int]:
    """把 pass 总数拆回 truth 单元与 dev-only smoke（pass 总数本身保持不变）。

    truth 单元 = 有 truth 的单元（含缺 expected 退回 purify smoke 的单元）；
    dev-only smoke 无 truth，只验证 exit/schema/计数，不计准确率。
    """
    truth_results = [result for result in results if not result.get("dev_only")]
    dev_results = [result for result in results if result.get("dev_only")]

    def passes(items: list[dict[str, Any]]) -> int:
        return sum(1 for result in items
                   if _result_status(result, gate=gate) == "pass")

    return {
        "truth_units": len(truth_results),
        "truth_pass": passes(truth_results),
        "dev_smoke_units": len(dev_results),
        "dev_smoke_pass": passes(dev_results),
    }


def _result_status(result: dict[str, Any], *, gate: bool = False) -> Any:
    return result.get("gate_status", result.get("status")) if gate else result.get("status")


def _exit_code(results: list[dict[str, Any]]) -> int:
    if any(result.get("status") == "error" for result in results):
        return EXIT_TOOL_ERROR
    if any(result.get("status") == "fail" for result in results):
        return EXIT_FAILED
    if any(result.get("status") == "pending" for result in results):
        return EXIT_FAILED  # 未接线不算通过
    return EXIT_OK


def _gate_summary(results: list[dict[str, Any]]) -> dict[str, Any]:
    """按降级前 gate_status 汇总（与 formal 的 summary 分列；非 formal 与 summary 相同）。"""
    return {**_count_statuses(results, gate=True), **_truth_dev_split(results, gate=True),
            "by_instrument": _by_instrument(results, gate=True)}


def _degraded_entries(results: list[dict[str, Any]]) -> list[dict[str, Any]]:
    """formal 降级单元清单（报告顶层 degraded[]：unit + gate_status + 原失败条目）。"""
    entries: list[dict[str, Any]] = []
    for result in results:
        degraded = list(result.get("degraded") or [])
        if not degraded:
            continue
        entries.append({
            "unit": f"{result.get('class')}/{result.get('id')}",
            "gate_status": result.get("gate_status"),
            "formal_status": result.get("status"),
            "degraded": degraded,
        })
    return entries


class _DataError(RuntimeError):
    """expected/truth 数据错误（assessment 退出码 2）。"""


def _truth_path_or_raise(unit: Unit) -> Path:
    truth_path = unit.truth_path
    if truth_path is None or not truth_path.is_file():
        raise _DataError(f"truth 缺失: {unit.cls}/{unit.unit_id} ({truth_path})")
    return truth_path


def _prepare_skeleton(units: list[Unit]) -> list[tuple[Unit, dict[str, Any],
                                                       truth_loader.TruthSource]]:
    prepared: list[tuple[Unit, dict[str, Any], truth_loader.TruthSource]] = []
    for unit in units:
        try:
            expected = expected_loader.load_expected(unit.path)
        except (expected_loader.ExpectedError, OSError, ValueError) as exc:
            # 坏 JSON / 坏编码 / schema 不符都是数据错误（退出码 2），不能漏成未捕获异常。
            raise _DataError(f"{unit.cls}/{unit.unit_id}: expected 读取失败: {exc}") from exc
        if expected is None:
            continue  # 无 expected：该模式退回 purify smoke
        truth_rel = (expected.get("truth") or {}).get("path")
        if not truth_rel:
            raise _DataError(f"expected 缺 truth.path: {unit.cls}/{unit.unit_id}")
        truth_path = unit.path / truth_rel
        if not truth_path.is_file():
            raise _DataError(f"结构 truth 缺失: {unit.cls}/{unit.unit_id} ({truth_path})")
        if expected.get("unit") != unit.unit_id:
            raise _DataError(
                f"expected.unit={expected.get('unit')!r} 与目录 {unit.unit_id!r} 不一致")
        try:
            truth_source = truth_loader.load_truth(truth_path)
            errors = expected_loader.validate_expected(expected, truth_source)
        except (expected_loader.ExpectedError, truth_loader.TruthError, OSError,
                ValueError) as exc:
            raise _DataError(f"{unit.cls}/{unit.unit_id}: {exc}") from exc
        if errors:
            raise _DataError(f"{unit.cls}/{unit.unit_id} expected 与 truth 对账失败: "
                             + "; ".join(errors[:6]))
        prepared.append((unit, expected, truth_source))
    return prepared


def _prepare_measure(units: list[Unit]) -> list[tuple[Unit, dict[str, Any],
                                                      measure_truth_loader.MeasureTruth]]:
    prepared: list[tuple[Unit, dict[str, Any], measure_truth_loader.MeasureTruth]] = []
    for unit in units:
        try:
            expected = measure_expected_loader.load_measure_expected(unit.path)
        except (measure_expected_loader.MeasureExpectedError, OSError, ValueError) as exc:
            raise _DataError(
                f"{unit.cls}/{unit.unit_id}: expected/measure 读取失败: {exc}") from exc
        if expected is None:
            continue
        truth_path = _truth_path_or_raise(unit)
        if expected.get("unit") != unit.unit_id:
            raise _DataError(
                f"expected/measure unit={expected.get('unit')!r} 与目录 {unit.unit_id!r} 不一致")
        try:
            measure_truth = measure_truth_loader.load_measure_truth(truth_path)
            errors = measure_expected_loader.validate_measure_expected(expected, measure_truth)
        except (measure_expected_loader.MeasureExpectedError,
                measure_truth_loader.MeasureTruthError, OSError, ValueError) as exc:
            raise _DataError(f"{unit.cls}/{unit.unit_id}: {exc}") from exc
        if errors:
            raise _DataError(f"{unit.cls}/{unit.unit_id} expected/measure 与 truth 对账失败: "
                             + "; ".join(errors[:6]))
        prepared.append((unit, expected, measure_truth))
    return prepared
