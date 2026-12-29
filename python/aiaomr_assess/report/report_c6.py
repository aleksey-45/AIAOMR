"""C6 指标契约：把既有 report 字段派生为可复算指标、分组与同框总览。

本模块只读 report 与只读回填的结构证据（skeleton dump / expected measure /
staff truth，均来自报告里已经记录的路径），不改变任何层判定/阈值；
字段缺失一律显式 N/A + reason，不按 warning 文本猜指标。
"""
from __future__ import annotations

import json
import math
import re
from pathlib import Path
from typing import Any

from ..harness.harness_common import split_of
from ..measure import measure_trace

REPORT_SCHEMA_VERSION = 2
C6_CONTRACT_VERSION = 1
DEFAULT_ROOT = Path(__file__).resolve().parents[3]

_TIE_DROPPED_RE = re.compile(r"measure\s+\d+\s*:\s*(\d+)")
_CALIBRATION_BINS = 10
_DURATION_EXACT_CODES = ("empty_measure", "time_signature_defaulted")

DEFINITIONS: dict[str, str] = {
    "note_f1": "measure.metrics.tab_note_f1.value（有 measure truth 的单元）；无 truth/dev-only "
               "→ N/A；分报为可得单元宏平均（非 micro）。",
    "tie_retention": "跨小节/跨格 tie 延续保留率 = (measure.expected_ties - dropped) / "
                     "measure.expected_ties；dropped 取 write.lossy_reasons 中 code=tie_dropped "
                     "条目（message 'measure N: K ...' 的 K 累加，缺 K 记 1）；"
                     "expected_ties=0 或无 write/expected_ties → N/A。此值为 writer 侧未丢率；"
                     "检测侧 actual_ties 同时列在 tie_total，不单独作为保留证明。",
    "tie_total": "tie 总数：measure.expected_ties（truth tie_in，评分范围）、"
                 "measure.actual_ties（检测 tied 块）、measure.truth.tie_in_total。",
    "time_signature_inheritance": "skeleton measures[].time（解析/继承后的拍号）逐格对比 "
                                  "expected/measure.json cells[].time_signature（staff-only 用 "
                                  "staff truth bars[].timeSignature）；value=matched/total；"
                                  "actual 无 time（如 V 视频源未检测）→ N/A。skeleton 模式无 "
                                  "measure artifact 时回填 metrics.time_ok（shared 全部 time 条目）。",
    "measure_count": "skeleton 范围内 sum(measures[].multi_rest_count) 对比 expected cells 的 "
                     "sum(multi_rest_count)；skeleton 模式无 artifact 时复用 metrics.measure_count。",
    "printed_chain": "skeleton measures[].printed 序列逐格对比 expected cells[].printed"
                     "（staff-only 用 staff truth bars[].index）；value=matched/total；"
                     "printed 是既有 record 项，不参与 verdict。",
    "multirest": "skeleton measures[].multi_rest_count 逐格对比 expected cells；"
                 "value=matched/total；mismatch 列前 8 项。",
    "clef_ok": "T03 谱号子项：逐 staff/track 有效谱号 + 全部 clef_changes；另比 merged "
               "clef_key_time_ok 仍为 P 硬门/V 记录。旧全局 meta（meta.clef/clef_changes）"
               "fallback；dump/expected 提供 meta.tracks（或 staves）时按 (TrackId, staff) "
               "对齐，不按 instrument/顺序；缺/多 scope、重复 scope 均失败。多 scope 的 "
               "per-track dump 对 legacy expected 无法验证 → pending（T30 补 per-track "
               "expected）。status=pass/fail/pending；gate=P。",
    "key_ok": "T03 调号子项：逐 staff/track 写谱 key 的 fifths + 全部 key_changes；只比 "
              "fifths，不评 major 准确率（生产端 major 恒 true，已知 limitation）。key "
              "unknown（missing/null/非法 fifths）是独立状态，绝不等于 0（0=C/Am）："
              "expected=0 actual=unknown 与 expected=unknown actual=0 都 fail；两边 unknown 才"
              "匹配。expected legacy 缺 key 字段视为未冻结不检查首调，显式 null 视为 unknown。",
    "time_ok": "T03 拍号子项：比 shared 的全部 time 条目（meta.time_signatures，含首值），"
               "不只比第一条；按 (measure,beats,beat_type) 序列比较，缺失/多余/顺序/重复/"
               "与生效值相同的冗余条目/非法条目均 fail；courtesy 记录不算 change。"
               "expected 无 time_signatures 字段视为未冻结（旧行为不比较）；空列表则期望无条目。",
    "clef_changes": "T03 谱号变化明细（record-only，gate=false；不一致时 clef_ok fail）："
                    "courtesy 记录不算 change；measure=1 且等于初始生效值是初始声明，不是 "
                    "change（旧 expected 的初始条目由此归一化）；其余按 measure 递增序列比较，"
                    "missing/extra 按 (measure,clef) 多重集；同 measure 重复、与生效值相同的"
                    "冗余 change、measure=1 与初始值冲突都 fail。逐 scope 汇总，per-track 时"
                    "条目带 scope=track/staff。",
    "key_changes": "T03 调号变化明细（record-only，gate=false；不一致时 key_ok fail）：全部 "
                   "key_changes 都检查；只比 fifths（不评 major）；courtesy（courtesy=true 或 "
                   "source 含 courtesy）不算 change；measure=1 等于初始值是初始声明（不是 "
                   "change）；missing/extra 按 (measure,fifths) 多重集；顺序/重复/冗余/初始"
                   "冲突/非法均 fail；unknown 变化值记为 'unknown'，不与 0 合并。",
    "rests": "measure.rests 与 measure.metrics.rest_glyph_f1/rest_coverage/rest_cell_exact/"
             "rest_fabrication/rest_abstain_rate/whole_half_confusion；缺 rests → N/A。",
    "durations": "write.incomplete_beats、write.measures 对 measure truth scope_measure_sum、"
                 "write.lossy_reasons 中 duration_*/empty_measure/time_signature_defaulted 计数；"
                 "status=pass 当且仅当 incomplete_beats=0 且无 duration 类 lossy；缺 write → N/A。",
    "abstain": "measure.metrics.abstain_rate（actual=abstained、expected=cells）；"
               "dev-only 用 smoke.abstained/cells；缺 → N/A。分报为 sum(abstained)/sum(cells)。",
    "lossy": "write.lossy（bool）；lossy 率 = lossy=true 单元数 / 有 write.lossy 的单元数；"
             "reason_counts 为 write.lossy_reasons 的 code 计数。",
    "strict": "strict 可过 = write.lossy=false 且 final_gp 存在且 exit_code=0；评估默认未启用 "
              "--strict，此时 inferred=true（反事实推断）；write.strict=true 时为实际运行。"
              "strict 通过率 = pass 单元数 / 可评单元数；report 表格 inferred 时用 pass*/fail*、"
              "分组率带 *，JSON 见 strict.inferred，避免读成实际 --strict 运行。",
    "warnings_per_page": "结构化 warning 计数之和 / pages：report.warnings、purify.warnings"
                         "（或 purify.done.warnings）、skeleton.done.warnings、"
                         "write.done.warnings、audit_warnings（measure 或 smoke.audit）；"
                         "缺 pages → N/A；缺来源只列入 missing_sources，不猜 0。",
    "checks": "可选结构化输入 unit/measure.checks={attempts,hits,budget_per_page,pages[,"
              "budget_total,by_rule,by_page,by_scope]}，或 C6 从 unit.out_dir 的 "
              "staff/head_decision_trace.json + measure/rest_decision_trace.json"
              "（schema_version=2，B6 只观测）聚合；page 由 skeleton.measures[].page 回填。"
              "attempts=check trace 条目数；hits=passed&&accepted 条目数；"
              "hit_rate=hits/attempts；B6-2 起 trace 顶层 rule_budgets 声明保留规则的 "
              "budget_per_page（observed_max 监控阈值，enforced=false）；全部观测规则有声明时 "
              "budget_status=declared（聚合 budget_per_page=Σper-rule、budget_total="
              "budget_per_page*pages、utilization=attempts/budget_total），部分声明 partial，"
              "无声明 not_declared（budget_* 为 N/A，不编造）；"
              "缺 trace 与结构化字段 → N/A（不从 warning 文本猜）。",
    "calibration": "可选结构化输入 unit.calibration.samples=[{score∈[0,1],correct:bool}]；"
                   "按 10 个等宽分箱 [0,0.1)…[0.9,1.0] 统计 count/mean_score/accuracy/gap，"
                   "ECE=Σ(n/N)*|accuracy-mean_score|；缺样本 → N/A。B6 decision_trace 只有"
                   "规则分数、无逐候选正确性标签，不产出校准样本。",
    "groups": "分组：split（harness_common.split_of：DEV_UNITS/HOLDOUT_UNITS 单源）、"
              "source（manifest source.kind 只读回填）、domain（P_scan/V_video/V_row）、"
              "class（P/V/S）、dev_only（true=dev-only smoke 无 truth；false=truth 单元）；"
              "units 即按单元分报。",
    "verdict": "gate 取 unit.gate_status（--formal 时是降级前状态，否则=status）；"
               "formal_status 仅在 --formal 时为 unit.status；两者与 lossy/strict 同框展示，"
               "不把单项总表当全过；C6 字段不改 verdict。",
}


# ---------------------------------------------------------------------------
# 基础工具
# ---------------------------------------------------------------------------

def _as_int(value: Any) -> int | None:
    if isinstance(value, bool):
        return None
    if isinstance(value, int):
        return value
    if isinstance(value, float) and value.is_integer():
        return int(value)
    return None


def _as_float(value: Any) -> float | None:
    if isinstance(value, bool) or not isinstance(value, (int, float)):
        return None
    result = float(value)
    return result if math.isfinite(result) else None


def _na(reason: str, **extra: Any) -> dict[str, Any]:
    return {"status": "N/A", "reason": reason, **extra}


def _load_json(path: Path | None) -> dict[str, Any] | None:
    if path is None or not path.is_file():
        return None
    try:
        data = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError):
        return None
    return data if isinstance(data, dict) else None


def _resolve_path(raw: Any, root: Path) -> Path | None:
    if not isinstance(raw, str) or not raw.strip():
        return None
    path = Path(raw)
    if not path.is_absolute():
        path = root / path
    return path


def unit_key(unit: dict[str, Any]) -> str:
    cls = str(unit.get("class") or "?")
    uid = str(unit.get("id") or unit.get("unit") or "?")
    return f"{cls}/{uid}"


def _event_data(unit: dict[str, Any], name: str) -> dict[str, Any] | None:
    for event in unit.get("events") or []:
        if isinstance(event, dict) and event.get("event") == name:
            data = event.get("data")
            if isinstance(data, dict):
                return data
    return None


def _pages(unit: dict[str, Any]) -> int | None:
    pages = _as_int(unit.get("pages"))
    if pages is not None and pages > 0:
        return pages
    purify = unit.get("purify")
    if isinstance(purify, dict) and isinstance(purify.get("pages"), list) and purify["pages"]:
        return len(purify["pages"])
    checks = unit.get("checks")
    if isinstance(checks, dict):
        count = _as_int(checks.get("page_count"))
        if count is not None and count > 0:
            return count
    data = _event_data(unit, "purify.done")
    if data is not None:
        count = _as_int(data.get("pages"))
        if count is not None and count > 0:
            return count
    return None


def _source_kind(unit: dict[str, Any], root: Path) -> str:
    source = unit.get("source")
    if isinstance(source, dict) and source.get("kind"):
        return str(source["kind"])
    if isinstance(source, str) and source:
        return source
    if unit.get("source_kind"):
        return str(unit["source_kind"])
    cls, uid = unit.get("class"), unit.get("id")
    if cls and uid:
        base = root / "assessment" / str(cls)
        candidates: list[Path] = []
        if unit.get("instrument"):
            candidates.append(base / str(unit["instrument"]) / str(uid))
        if base.is_dir():
            candidates.extend(path / str(uid) for path in sorted(base.iterdir())
                              if path.is_dir())
        for candidate in candidates:
            manifest = _load_json(candidate / "manifest.json")
            src = (manifest or {}).get("source")
            if isinstance(src, dict) and src.get("kind"):
                return str(src["kind"])
    return "unknown"


def _domain(unit: dict[str, Any]) -> str:
    cls = str(unit.get("class") or "")
    checks = unit.get("checks") if isinstance(unit.get("checks"), dict) else {}
    mode = checks.get("page_semantics_mode")
    if cls == "P" or mode == "scan_pages":
        return "P_scan"
    if mode == "video_row" or unit.get("stitch_domain") == "video_row":
        return "V_row"
    purify = unit.get("purify")
    if isinstance(purify, dict):
        codes = {str(item.get("code")) for item in purify.get("warnings") or []
                 if isinstance(item, dict)}
        if any(code.startswith("row_") for code in codes):
            return "V_row"
    if cls == "V":
        return "V_video"
    return "unknown"


# ---------------------------------------------------------------------------
# 单指标派生
# ---------------------------------------------------------------------------

def _note_f1(unit: dict[str, Any]) -> dict[str, Any]:
    if unit.get("dev_only"):
        return _na("dev-only（无 truth，不评 note F1）")
    measure = unit.get("measure") if isinstance(unit.get("measure"), dict) else {}
    metric = (measure.get("metrics") or {}).get("tab_note_f1")
    if not isinstance(metric, dict):
        return _na("无 measure.metrics.tab_note_f1（无 measure truth 或未评）")
    value = _as_float(metric.get("value"))
    if value is None:
        return _na(f"tab_note_f1 无 value（metric.status={metric.get('status')}）",
                   detail=str(metric.get("detail") or ""))
    return {
        "status": "available", "value": value,
        "actual": _as_int(metric.get("actual")), "expected": _as_int(metric.get("expected")),
        "gate": bool(metric.get("gate")), "gate_status": metric.get("status"),
        "detail": str(metric.get("detail") or ""),
        "source": "measure.metrics.tab_note_f1",
    }


def _abstain(unit: dict[str, Any]) -> dict[str, Any]:
    measure = unit.get("measure") if isinstance(unit.get("measure"), dict) else {}
    metric = (measure.get("metrics") or {}).get("abstain_rate")
    if isinstance(metric, dict):
        abstained = _as_int(metric.get("actual"))
        cells = _as_int(metric.get("expected"))
        rate = _as_float(metric.get("value"))
        if rate is None and abstained is not None and cells:
            rate = abstained / cells
        if rate is not None:
            return {
                "status": "available", "rate": rate, "abstained": abstained, "cells": cells,
                "scope": "measure", "gate_status": metric.get("status"),
                "source": "measure.metrics.abstain_rate",
            }
    smoke = unit.get("smoke")
    if isinstance(smoke, dict):
        abstained = _as_int(smoke.get("abstained"))
        cells = _as_int(smoke.get("cells"))
        if abstained is not None and cells:
            return {
                "status": "available", "rate": abstained / cells, "abstained": abstained,
                "cells": cells, "scope": "smoke（dev-only，不计准确率）",
                "source": "smoke.abstained/cells",
            }
    abstained = _as_int(measure.get("abstained"))
    cells = _as_int(measure.get("expected_cells"))
    if abstained is not None and cells:
        return {
            "status": "available", "rate": abstained / cells, "abstained": abstained,
            "cells": cells, "scope": "measure",
            "source": "measure.abstained/expected_cells",
        }
    return _na("无 abstain_rate / smoke abstained/cells")


def _lossy(unit: dict[str, Any]) -> dict[str, Any]:
    write = unit.get("write")
    if not isinstance(write, dict):
        return _na("无 write.done（未到 write 阶段或未产出）")
    lossy = write.get("lossy")
    if not isinstance(lossy, bool):
        return _na("write.lossy 缺失")
    counts: dict[str, int] = {}
    reasons = write.get("lossy_reasons")
    reasons = reasons if isinstance(reasons, list) else []
    for reason in reasons:
        code = reason.get("code") if isinstance(reason, dict) else reason
        code = str(code or "unknown")
        counts[code] = counts.get(code, 0) + 1
    return {
        "status": "available", "value": lossy, "reasons": len(reasons),
        "reason_counts": dict(sorted(counts.items())),
        "source": "write.lossy/lossy_reasons",
    }


def _strict(unit: dict[str, Any]) -> dict[str, Any]:
    write = unit.get("write")
    if not isinstance(write, dict):
        return _na("无 write.done，无法判定 strict 可过")
    lossy = write.get("lossy")
    if not isinstance(lossy, bool):
        return _na("write.lossy 缺失，无法判定 strict 可过")
    enabled = write.get("strict") if isinstance(write.get("strict"), bool) else None
    final_gp = bool(unit.get("final_gp"))
    exit_code = _as_int(unit.get("exit_code"))
    passed = (lossy is False) and final_gp and exit_code == 0
    inferred = enabled is not True
    basis = ("实际 --strict 运行：write.strict=true" if enabled is True else
             "评估未启用 --strict：按 write.lossy=false 且产出 .gp 且 exit=0 反事实推断可过 --strict")
    return {
        "status": "pass" if passed else "fail", "value": passed, "lossy": lossy,
        "enabled": enabled, "inferred": inferred, "final_gp": final_gp,
        "exit_code": exit_code, "basis": basis,
    }


def _tie_dropped(write: dict[str, Any] | None) -> int | None:
    if not isinstance(write, dict):
        return None
    reasons = write.get("lossy_reasons")
    if not isinstance(reasons, list):
        return None
    dropped = 0
    for reason in reasons:
        if not isinstance(reason, dict) or reason.get("code") != "tie_dropped":
            continue
        match = _TIE_DROPPED_RE.search(str(reason.get("message") or ""))
        dropped += int(match.group(1)) if match else 1
    return dropped


def _tie(unit: dict[str, Any], write: dict[str, Any] | None) -> dict[str, Any]:
    measure = unit.get("measure") if isinstance(unit.get("measure"), dict) else {}
    truth = measure.get("truth") if isinstance(measure.get("truth"), dict) else {}
    if not truth and isinstance(unit.get("truth"), dict):
        truth = unit["truth"]
    expected_ties = _as_int(measure.get("expected_ties"))
    actual_ties = _as_int(measure.get("actual_ties"))
    tie_in_truth = _as_int(truth.get("tie_in_total"))
    total_available = any(value is not None for value in
                          (expected_ties, actual_ties, tie_in_truth))
    dropped = _tie_dropped(write)
    result: dict[str, Any] = {
        "verdict_gate": False,
        "expected": expected_ties, "actual": actual_ties, "tie_in_truth": tie_in_truth,
        "dropped": dropped,
        "tie_total_status": "available" if total_available else "N/A",
    }
    if expected_ties is None:
        result.update(_na("无 measure.expected_ties（无 measure truth 或 staff-only 单元）",
                          value=None, retained=None, retention=None))
        return result
    if expected_ties == 0:
        result.update(_na("expected_ties=0（无 tie 可评保留率）", value=None, retained=0,
                          retention=None))
        return result
    if dropped is None:
        result.update(_na("无 write.lossy_reasons，无法确认 tie 是否保留",
                          value=None, retained=None, retention=None))
        return result
    retained = expected_ties - dropped
    retention = retained / expected_ties
    result.update({
        "status": "pass" if retained == expected_ties else "fail",
        "value": retention, "retained": retained, "retention": retention,
        "detail": f"retained {retained}/{expected_ties}（dropped={dropped}）",
        "source": "measure.expected_ties + write.lossy_reasons[tie_dropped]",
    })
    return result


def _rests(unit: dict[str, Any]) -> dict[str, Any]:
    measure = unit.get("measure") if isinstance(unit.get("measure"), dict) else {}
    rest = measure.get("rests")
    if not isinstance(rest, dict) or not rest:
        return _na("report 无 measure.rests（未评休止或未到 measure）")
    metrics = measure.get("metrics") if isinstance(measure.get("metrics"), dict) else {}

    def metric(name: str) -> dict[str, Any]:
        value = metrics.get(name)
        return value if isinstance(value, dict) else {}

    glyph = metric("rest_glyph_f1")
    abstain = metric("rest_abstain_rate")
    return {
        "status": glyph.get("status") or "available",
        "verdict_gate": bool(rest.get("gated")),
        "dump_present": bool(rest.get("dump_present")),
        "gated": bool(rest.get("gated")),
        "variant": rest.get("variant"),
        "expected_cells": _as_int(rest.get("expected_rest_cells")),
        "expected_glyphs": _as_int(rest.get("expected_rest_glyphs")),
        "actual_glyphs": _as_int(rest.get("actual_rest_glyphs")),
        "cell_exact_ok": _as_int(rest.get("cell_exact_ok")),
        "cell_exact_total": _as_int(rest.get("cell_exact_total")),
        "fabrication": _as_int(rest.get("fabrication")),
        "whole_half_confusion": _as_int(rest.get("whole_half_confusion")),
        "rest_glyph_f1": _as_float(glyph.get("value")),
        "rest_glyph_f1_status": glyph.get("status"),
        "rest_coverage": _as_float(metric("rest_coverage").get("value")),
        "rest_abstain_rate": _as_float(abstain.get("value")),
        "abstain_actual": _as_int(abstain.get("actual")),
        "abstain_expected": _as_int(abstain.get("expected")),
        "tab_clear_violations": _as_int(rest.get("tab_clear_violations")),
        "source": "measure.rests + measure.metrics.rest_*",
    }


def _durations(unit: dict[str, Any]) -> dict[str, Any]:
    write = unit.get("write")
    if not isinstance(write, dict):
        return _na("无 write.done，无法评时值/小结构")
    measure = unit.get("measure") if isinstance(unit.get("measure"), dict) else {}
    truth = measure.get("truth") if isinstance(measure.get("truth"), dict) else {}
    if not truth and isinstance(unit.get("truth"), dict):
        truth = unit["truth"]
    measures_written = _as_int(write.get("measures"))
    scope_kind = truth.get("scope_kind")
    measures_expected = (_as_int(truth.get("scope_measure_sum"))
                         if scope_kind in (None, "full") else None)
    incomplete_beats = _as_int(write.get("incomplete_beats"))
    reasons = write.get("lossy_reasons")
    reasons = reasons if isinstance(reasons, list) else []
    counts: dict[str, int] = {}
    for reason in reasons:
        if not isinstance(reason, dict):
            continue
        code = str(reason.get("code") or "")
        if code.startswith("duration_") or code in _DURATION_EXACT_CODES:
            counts[code] = counts.get(code, 0) + 1
    if incomplete_beats is None and measures_written is None:
        return _na("write 无 incomplete_beats/measures 字段")
    measures_match = (measures_written == measures_expected
                      if measures_written is not None and measures_expected is not None else None)
    if incomplete_beats is None and not counts:
        return _na("write 无 incomplete_beats，无法评时值完整性",
                   verdict_gate=False, measures_written=measures_written,
                   measures_expected=measures_expected, measures_match=measures_match,
                   lossy_code_counts={})
    clean = (incomplete_beats == 0) and not counts
    detail = "写出的整页 measure 数与 truth 全量 scope 比较"
    if scope_kind not in (None, "full"):
        detail = f"truth scope={scope_kind}（局部 truth），不比较整页 write.measures"
    return {
        "status": "pass" if clean else "fail", "verdict_gate": False,
        "incomplete_beats": incomplete_beats,
        "measures_written": measures_written, "measures_expected": measures_expected,
        "measures_match": measures_match,
        "lossy_code_counts": dict(sorted(counts.items())),
        "detail": detail,
        "source": "write.incomplete_beats/measures/lossy_reasons",
    }


# ---------------------------------------------------------------------------
# 结构指标（artifact 只读回填；缺失 → N/A）
# ---------------------------------------------------------------------------

def _load_artifacts(unit: dict[str, Any], root: Path) -> tuple[
        dict[str, Any] | None, dict[str, Any] | None, dict[str, Any] | None]:
    skeleton = None
    review_dir = unit.get("review_dir")
    out_dir = unit.get("out_dir")
    candidates: list[Any] = []
    if isinstance(review_dir, str) and review_dir:
        candidates.append(str(Path(review_dir) / "json" / "skeleton.json"))
    if isinstance(out_dir, str) and out_dir:
        candidates.append(str(Path(out_dir) / "dump" / "skeleton" / "skeleton.json"))
    for raw in candidates:
        skeleton = _load_json(_resolve_path(raw, root))
        if skeleton is not None:
            break
    measure = unit.get("measure") if isinstance(unit.get("measure"), dict) else {}
    expected = None
    for raw in (measure.get("expected_path"), unit.get("expected_path")):
        expected = _load_json(_resolve_path(raw, root))
        if expected is not None:
            break
    staff_truth = None
    truth = unit.get("truth") if isinstance(unit.get("truth"), dict) else {}
    if truth.get("type") == "staff_symbols":
        staff_truth = _load_json(_resolve_path(truth.get("path"), root))
    return skeleton, expected, staff_truth


def _sorted_measures(skeleton: dict[str, Any]) -> list[dict[str, Any]]:
    measures = skeleton.get("measures")
    if not isinstance(measures, list):
        return []
    return sorted((item for item in measures if isinstance(item, dict)),
                  key=lambda item: int(item.get("index", 0) or 0))


def _time_pair(value: Any) -> tuple[int, int] | None:
    if not isinstance(value, dict):
        return None
    beats = _as_int(value.get("beats"))
    beat_type = _as_int(value.get("beat_type"))
    if beats is None or beat_type is None:
        return None
    return beats, beat_type


def _time_runs(sequence: list[tuple[int, int] | None]) -> int:
    runs = 0
    previous: Any = object()
    for item in sequence:
        if item != previous:
            runs += 1
            previous = item
    return runs


def _time_signature_from(actual_measures: list[dict[str, Any]],
                         expected_times: list[tuple[int, int] | None],
                         source: str) -> dict[str, Any]:
    actual_times = [_time_pair(measure.get("time")) for measure in actual_measures]
    expected_changes = _time_runs(expected_times)
    if not any(item is not None for item in actual_times):
        return _na("skeleton.json 无 time（未检测/未接线拍号），无法核对继承",
                   verdict_gate=False, expected_changes=expected_changes,
                   actual_changes=None, matched=None, total=len(expected_times),
                   inherited_cells=None, header_cells=None, value=None, source=source)
    total = len(expected_times)
    matched = 0
    mismatches: list[dict[str, Any]] = []
    actual_seq: list[tuple[int, int] | None] = []
    inherited = header = 0
    for index in range(total):
        actual = actual_times[index] if index < len(actual_times) else None
        actual_seq.append(actual)
        expected = expected_times[index]
        if actual is not None and actual == expected:
            matched += 1
        else:
            action = actual_measures[index].get("time") if index < len(actual_measures) else None
            mismatches.append({
                "cell": index + 1,
                "actual": list(actual) if actual is not None else None,
                "expected": list(expected) if expected is not None else None,
                "source": action.get("source") if isinstance(action, dict) else None,
            })
    for measure in actual_measures[:total]:
        time = measure.get("time")
        if isinstance(time, dict):
            if time.get("source") == "inherit":
                inherited += 1
            elif time.get("source") == "header":
                header += 1
    value = matched / total if total else None
    status = "pass" if total and matched == total else "fail"
    return {
        "status": status, "verdict_gate": False, "matched": matched, "total": total,
        "value": value, "expected_changes": expected_changes,
        "actual_changes": _time_runs(actual_seq) if total else None,
        "inherited_cells": inherited, "header_cells": header,
        "mismatches": mismatches[:8], "mismatch_count": len(mismatches),
        "detail": f"拍号逐格一致 {matched}/{total}；变化点 expected={expected_changes} "
                  f"actual={_time_runs(actual_seq) if total else None}；"
                  f"inherit={inherited} header={header}",
        "source": source,
    }


def _printed_from(actual_printed: list[int], expected_printed: list[int],
                  source: str) -> dict[str, Any]:
    total = len(expected_printed)
    matched = sum(1 for actual, expected in zip(actual_printed, expected_printed)
                  if actual == expected)
    mismatches = [
        {"cell": index + 1, "actual": actual_printed[index]
         if index < len(actual_printed) else None, "expected": expected}
        for index, expected in enumerate(expected_printed)
        if index >= len(actual_printed) or actual_printed[index] != expected
    ]
    same_len = len(actual_printed) == len(expected_printed)
    value = matched / total if total else None
    status = "pass" if total and same_len and matched == total else "fail"
    return {
        "status": status, "verdict_gate": False, "matched": matched, "total": total,
        "value": value, "actual_count": len(actual_printed),
        "expected_count": len(expected_printed),
        "mismatches": mismatches[:8], "mismatch_count": len(mismatches),
        "detail": f"printed 逐格一致 {matched}/{total}（actual={len(actual_printed)} "
                  f"expected={len(expected_printed)}）",
        "source": source,
    }


def _multirest_from(actual_counts: list[int], expected_counts: list[int],
                    source: str) -> dict[str, Any]:
    total = len(expected_counts)
    matched = sum(1 for actual, expected in zip(actual_counts, expected_counts)
                  if actual == expected)
    mismatches = [
        {"cell": index + 1, "actual": actual_counts[index]
         if index < len(actual_counts) else None, "expected": expected}
        for index, expected in enumerate(expected_counts)
        if index >= len(actual_counts) or actual_counts[index] != expected
    ]
    same_len = len(actual_counts) == len(expected_counts)
    value = matched / total if total else None
    return {
        "status": "pass" if total and same_len and matched == total else "fail",
        "verdict_gate": False, "matched": matched, "total": total, "value": value,
        "actual_cells": len(actual_counts), "expected_cells": len(expected_counts),
        "actual_multi_cells": sum(1 for count in actual_counts if count > 1),
        "expected_multi_cells": sum(1 for count in expected_counts if count > 1),
        "actual_expanded": sum(actual_counts), "expected_expanded": sum(expected_counts),
        "mismatches": mismatches[:8], "mismatch_count": len(mismatches),
        "detail": f"multi_rest_count 逐格一致 {matched}/{total}；expanded actual="
                  f"{sum(actual_counts)} expected={sum(expected_counts)}",
        "source": source,
    }


def _measure_count_from(actual_cells: int, expected_cells: int,
                        actual_sum: int | None, expected_sum: int | None,
                        source: str) -> dict[str, Any]:
    if actual_sum is None or expected_sum is None:
        return _na("缺 measure count 输入", verdict_gate=False, source=source)
    status = "pass" if actual_sum == expected_sum and actual_cells == expected_cells else "fail"
    return {
        "status": status, "verdict_gate": False, "actual": actual_sum,
        "expected": expected_sum, "actual_cells": actual_cells,
        "expected_cells": expected_cells,
        "detail": f"展开 measure sum actual={actual_sum} expected={expected_sum}；"
                  f"cells actual={actual_cells} expected={expected_cells}",
        "source": source,
    }


def _structure_from_expected(measures: list[dict[str, Any]],
                             expected: dict[str, Any]) -> dict[str, Any]:
    cells = expected.get("cells")
    cells = [cell for cell in cells if isinstance(cell, dict)] if isinstance(cells, list) else []
    if not measures or not cells:
        return {}
    scope = expected.get("truth_scope") if isinstance(expected.get("truth_scope"), dict) else {}
    scope_kind = str(scope.get("kind") or "full")
    actual_scope = measures if scope_kind == "full" else measures[:len(cells)]
    actual_counts = [int(measure.get("multi_rest_count", 1) or 1) for measure in actual_scope]
    expected_counts = [int(cell.get("multi_rest_count", 1) or 1) for cell in cells]
    actual_printed = [int(measure.get("printed", 0) or 0) for measure in actual_scope]
    expected_printed = [int(cell.get("printed", 0) or 0) for cell in cells]
    expected_times = [_time_pair(cell.get("time_signature")) for cell in cells]
    measure_count = _measure_count_from(
        len(actual_scope), len(cells), sum(actual_counts), sum(expected_counts),
        "skeleton measures[].multi_rest_count vs expected/measure.json cells[]")
    printed = _printed_from(actual_printed, expected_printed,
                            "skeleton measures[].printed vs expected/measure.json cells[].printed")
    time_sig = _time_signature_from(
        actual_scope, expected_times,
        "skeleton measures[].time vs expected/measure.json cells[].time_signature")
    multirest = _multirest_from(
        actual_counts, expected_counts,
        "skeleton measures[].multi_rest_count vs expected/measure.json cells[]")
    return {"measure_count": measure_count, "printed_chain": printed,
            "time_signature": time_sig, "multirest": multirest}


def _structure_from_staff_truth(measures: list[dict[str, Any]],
                                staff_truth: dict[str, Any]) -> dict[str, Any]:
    bars = staff_truth.get("bars")
    bars = [bar for bar in bars if isinstance(bar, dict)] if isinstance(bars, list) else []
    if not measures or not bars:
        return {}
    actual_printed = [int(measure.get("printed", 0) or 0) for measure in measures]
    expected_printed = [int(bar.get("index", 0) or 0) for bar in bars]
    expected_times: list[tuple[int, int] | None] = []
    for bar in bars:
        signature = bar.get("timeSignature")
        if isinstance(signature, list) and len(signature) == 2:
            expected_times.append((_as_int(signature[0]), _as_int(signature[1])))
        else:
            expected_times.append(_time_pair(bar.get("timeSignature")))
    expected_times = [item if item is not None and item[0] is not None and item[1] is not None
                      else None for item in expected_times]
    measure_count = {
        "status": "pass" if len(measures) == len(bars) else "fail", "verdict_gate": False,
        "actual": len(measures), "expected": len(bars),
        "actual_cells": len(measures), "expected_cells": len(bars),
        "detail": f"显示格/小节数 actual={len(measures)} expected(staff truth bars)={len(bars)}"
                  "（无 expected/measure.json，非展开 measure 数）",
        "source": "skeleton measures vs staff truth bars[]",
    }
    printed = _printed_from(
        actual_printed, expected_printed,
        "skeleton measures[].printed vs staff truth bars[].index（staff-only）")
    time_sig = _time_signature_from(
        measures, expected_times,
        "skeleton measures[].time vs staff truth bars[].timeSignature（staff-only）")
    if any(bar.get("multi_rest_count") is not None for bar in bars):
        actual_counts = [int(measure.get("multi_rest_count", 1) or 1) for measure in measures]
        expected_counts = [int(bar.get("multi_rest_count") or 1) for bar in bars]
        multirest = _multirest_from(
            actual_counts, expected_counts,
            "skeleton measures[].multi_rest_count vs staff truth bars[]（staff-only）")
    else:
        multirest = _na("staff truth bars[] 无 multi_rest_count（staff-only）",
                        verdict_gate=False, matched=None, total=None, value=None)
    return {"measure_count": measure_count, "printed_chain": printed,
            "time_signature": time_sig, "multirest": multirest}


def _structure_from_metrics(metrics: dict[str, Any]) -> dict[str, Any]:
    if not any(name in metrics for name in
               ("clef_key_time_ok", "clef_ok", "key_ok", "time_ok",
                "clef_changes", "key_changes", "multirest_exact", "structure_f1")):
        return {}

    def metric(name: str) -> dict[str, Any]:
        value = metrics.get(name)
        return value if isinstance(value, dict) else {}

    count = metric("measure_count")
    printed = metric("printed_coverage")
    combined = metric("clef_key_time_ok")
    clef_ok = metric("clef_ok")
    key_ok = metric("key_ok")
    time_ok = metric("time_ok")
    multi = metric("multirest_exact")
    result: dict[str, Any] = {}
    if count:
        result["measure_count"] = {
            "status": count.get("status"), "verdict_gate": bool(count.get("gate")),
            "actual": count.get("actual"), "expected": count.get("expected"),
            "detail": str(count.get("detail") or ""), "source": "metrics.measure_count",
        }
    if printed:
        result["printed_chain"] = {
            "status": printed.get("status"), "verdict_gate": False,
            "value": printed.get("value"), "actual": printed.get("actual"),
            "expected": printed.get("expected"), "matched": None, "total": None,
            "detail": str(printed.get("detail") or ""), "source": "metrics.printed_coverage",
        }
    for name, source in (("clef", "metrics.clef_ok"), ("key", "metrics.key_ok")):
        item = clef_ok if name == "clef" else key_ok
        if not item:
            continue
        result[name] = {
            "status": item.get("status"), "verdict_gate": bool(item.get("gate")),
            "matched": item.get("matched"), "total": item.get("total"),
            "actual": item.get("actual"), "expected": item.get("expected"),
            "mismatches": item.get("mismatches")
            if isinstance(item.get("mismatches"), list) else [],
            "detail": str(item.get("detail") or ""), "source": source,
        }

    def _change_structure(item: dict[str, Any], source: str) -> dict[str, Any]:
        return {
            "status": item.get("status"), "verdict_gate": False,
            "matched": item.get("matched"), "total": item.get("total"),
            "actual": item.get("actual"), "expected": item.get("expected"),
            "missing": item.get("missing") if isinstance(item.get("missing"), list) else [],
            "extra": item.get("extra") if isinstance(item.get("extra"), list) else [],
            "order_ok": item.get("order_ok"),
            "duplicates": item.get("duplicates")
            if isinstance(item.get("duplicates"), list) else [],
            "redundant": item.get("redundant")
            if isinstance(item.get("redundant"), list) else [],
            "base_conflicts": item.get("base_conflicts")
            if isinstance(item.get("base_conflicts"), list) else [],
            "courtesy_ignored": item.get("courtesy_ignored"),
            "initial_ignored": item.get("initial_ignored"),
            "detail": str(item.get("detail") or ""), "source": source,
        }

    changes_clef = metric("clef_changes")
    if changes_clef:
        result["clef_changes"] = _change_structure(changes_clef, "metrics.clef_changes")
    changes_key = metric("key_changes")
    if changes_key:
        result["key_changes"] = _change_structure(changes_key, "metrics.key_changes")

    if time_ok:
        matched = time_ok.get("matched")
        total = time_ok.get("total")
        value = (matched / total if isinstance(matched, (int, float))
                 and isinstance(total, (int, float)) and total else None)
        result["time_signature"] = {
            "status": time_ok.get("status"), "verdict_gate": bool(time_ok.get("gate")),
            "matched": matched, "total": total, "value": value,
            "actual": time_ok.get("actual"), "expected": time_ok.get("expected"),
            "missing": time_ok.get("missing")
            if isinstance(time_ok.get("missing"), list) else [],
            "extra": time_ok.get("extra")
            if isinstance(time_ok.get("extra"), list) else [],
            "order_ok": time_ok.get("order_ok"),
            "duplicates": time_ok.get("duplicates")
            if isinstance(time_ok.get("duplicates"), list) else [],
            "detail": str(time_ok.get("detail") or ""),
            "source": "metrics.time_ok（shared 全部 time 条目）",
        }
    elif combined:
        result["time_signature"] = {
            "status": combined.get("status"), "verdict_gate": bool(combined.get("gate")),
            "matched": None, "total": None, "value": None,
            "detail": str(combined.get("detail") or ""),
            "source": "metrics.clef_key_time_ok（clef+key+time 合并口径）",
        }
    if multi:
        result["multirest"] = {
            "status": multi.get("status"), "verdict_gate": bool(multi.get("gate")),
            "actual": multi.get("actual"), "expected": multi.get("expected"),
            "matched": None, "total": None,
            "detail": str(multi.get("detail") or ""), "source": "metrics.multirest_exact",
        }
    return result


def _structure(unit: dict[str, Any], root: Path) -> dict[str, Any]:
    skeleton, expected, staff_truth = _load_artifacts(unit, root)
    measures = _sorted_measures(skeleton) if skeleton is not None else []
    derived: dict[str, Any] = {}
    if measures and expected is not None:
        derived = _structure_from_expected(measures, expected)
    if not derived and measures and staff_truth is not None:
        derived = _structure_from_staff_truth(measures, staff_truth)
    if not derived:
        metrics = unit.get("metrics") if isinstance(unit.get("metrics"), dict) else {}
        derived = _structure_from_metrics(metrics)
    missing_reason = "缺 skeleton dump 与 expected/staff truth 结构证据（或无该层 metrics）"
    result = {
        "tie": _tie(unit, unit.get("write")),
        "clef": derived.get("clef", _na(f"谱号：{missing_reason}", verdict_gate=False)),
        "key": derived.get("key", _na(f"调号：{missing_reason}", verdict_gate=False)),
        "time_signature": derived.get(
            "time_signature", _na(f"拍号继承：{missing_reason}", verdict_gate=False)),
        "clef_changes": derived.get(
            "clef_changes", _na(f"谱号变化：{missing_reason}", verdict_gate=False)),
        "key_changes": derived.get(
            "key_changes", _na(f"调号变化：{missing_reason}", verdict_gate=False)),
        "measure_count": derived.get(
            "measure_count", _na(f"measure 数：{missing_reason}", verdict_gate=False)),
        "printed_chain": derived.get(
            "printed_chain", _na(f"printed 链：{missing_reason}", verdict_gate=False)),
        "multirest": derived.get(
            "multirest", _na(f"多小节休止：{missing_reason}", verdict_gate=False)),
        "rests": _rests(unit),
        "durations": _durations(unit),
    }
    return result


# ---------------------------------------------------------------------------
# check / calibration / warnings
# ---------------------------------------------------------------------------

def _check(unit: dict[str, Any], page_count: int | None,
            root: Path | None = None) -> dict[str, Any]:
    measure = unit.get("measure") if isinstance(unit.get("measure"), dict) else {}
    raw = None
    source = ""
    candidates: list[tuple[str, Any]] = []
    if isinstance(unit.get("checks"), dict):
        candidates.append(("unit.checks（结构化字段）", unit["checks"]))
    if isinstance(measure.get("checks"), dict):
        candidates.append(("measure.checks（结构化字段）", measure["checks"]))
    if isinstance(unit.get("trace"), dict) and isinstance(unit["trace"].get("checks"), dict):
        candidates.append(("unit.trace.checks（结构化字段）", unit["trace"]["checks"]))
    for label, candidate in candidates:
        # 只有带结构化 attempts/hits 的才是 checks 统计；unit.checks 通常混有 purify 页门字段。
        if _as_int(candidate.get("attempts")) is not None \
                and _as_int(candidate.get("hits")) is not None:
            raw = candidate
            source = label
            break
    if raw is None and root is not None:
        # B6：B6 trace 生产者（decision_trace.json）兜底；旧 dump 无 trace → N/A。
        derived = measure_trace.check_stats_for_unit(unit, root)
        if isinstance(derived, dict) and derived.get("status") == "available":
            raw = derived
            source = str(derived.get("source") or "decision_trace")
    if not isinstance(raw, dict):
        return _na("report 无结构化 checks 统计（unit/measure checks 无 attempts/hits，"
                   "B6 decision_trace 未接入或旧 dump；不从 warning 文本猜）")
    attempts = _as_int(raw.get("attempts"))
    hits = _as_int(raw.get("hits"))
    if attempts is None or hits is None:
        return _na("checks 缺 attempts/hits")
    if attempts == 0:
        return _na("checks attempts=0（无可评 check 条目，0/0 无样本；不按通过计）",
                   attempts=0, hits=hits, source=source)
    budget_per_page = _as_float(raw.get("budget_per_page"))
    pages = _as_int(raw.get("pages"))
    if pages is None:
        pages = page_count
    budget_total = _as_float(raw.get("budget_total"))
    if budget_total is None and budget_per_page is not None and pages:
        budget_total = budget_per_page * pages
    hit_rate = hits / attempts if attempts > 0 else None
    utilization = attempts / budget_total if budget_total else None
    budget_status = raw.get("budget_status")
    if budget_status is None:
        budget_status = "declared" if budget_per_page is not None else "not_declared"
    budget_source = raw.get("budget_source")
    budget_enforced = raw.get("budget_enforced")
    if budget_enforced is None and budget_status == "declared":
        budget_enforced = False
    return {
        "status": "available", "attempts": attempts, "hits": hits, "hit_rate": hit_rate,
        "budget_per_page": budget_per_page,
        "budget_status": budget_status,
        "budget_source": budget_source,
        "budget_enforced": budget_enforced,
        "budget_exceeded_pages": (
            raw.get("budget_exceeded_pages")
            if isinstance(raw.get("budget_exceeded_pages"), list) else []),
        "budget_undeclared_rules": (
            raw.get("budget_undeclared_rules")
            if isinstance(raw.get("budget_undeclared_rules"), list) else []),
        "rule_budgets": raw.get("rule_budgets")
        if isinstance(raw.get("rule_budgets"), list) else [],
        "budget_reason": raw.get("budget_reason"),
        "pages": pages,
        "budget_total": budget_total, "budget_used": attempts,
        "budget_utilization": utilization,
        "by_rule": raw.get("by_rule") if isinstance(raw.get("by_rule"), list) else [],
        "by_page": raw.get("by_page") if isinstance(raw.get("by_page"), list) else [],
        "by_scope": raw.get("by_scope") if isinstance(raw.get("by_scope"), dict) else {},
        "trace_files": raw.get("trace_files") if isinstance(raw.get("trace_files"), dict) else {},
        "trace_schema_versions": (
            raw.get("trace_schema_versions")
            if isinstance(raw.get("trace_schema_versions"), dict) else {}),
        "pages_source": raw.get("pages_source"),
        "source": source,
    }


def _calibration_from_samples(samples: list[Any]) -> dict[str, Any]:
    buckets = [{"lo": round(index / _CALIBRATION_BINS, 1),
                "hi": round((index + 1) / _CALIBRATION_BINS, 1),
                "count": 0, "score_sum": 0.0, "correct": 0}
               for index in range(_CALIBRATION_BINS)]
    valid = 0
    invalid = 0
    for sample in samples:
        if not isinstance(sample, dict):
            invalid += 1
            continue
        score = _as_float(sample.get("score"))
        correct = sample.get("correct")
        if score is None or not isinstance(correct, bool) or score < 0.0 or score > 1.0:
            invalid += 1
            continue
        index = min(int(score * _CALIBRATION_BINS), _CALIBRATION_BINS - 1)
        bucket = buckets[index]
        bucket["count"] += 1
        bucket["score_sum"] += score
        bucket["correct"] += int(correct)
        valid += 1
    if valid == 0:
        return _na(f"calibration samples 为空或全部非法（invalid={invalid}）",
                   samples=valid, invalid_samples=invalid)
    bins = []
    ece = 0.0
    for bucket in buckets:
        count = bucket["count"]
        mean_score = bucket["score_sum"] / count if count else None
        accuracy = bucket["correct"] / count if count else None
        gap = accuracy - mean_score if count else None
        if count and gap is not None:
            ece += count / valid * abs(gap)
        bins.append({"lo": bucket["lo"], "hi": bucket["hi"], "count": count,
                     "mean_score": mean_score, "accuracy": accuracy, "gap": gap})
    return {
        "status": "available", "samples": valid, "invalid_samples": invalid,
        "accuracy": sum(bucket["correct"] for bucket in buckets) / valid,
        "mean_score": sum(bucket["score_sum"] for bucket in buckets) / valid,
        "ece": ece, "bins": bins, "source": "unit.calibration.samples",
    }


def _calibration(unit: dict[str, Any]) -> dict[str, Any]:
    raw = unit.get("calibration")
    samples: list[Any] | None = None
    if isinstance(raw, dict) and isinstance(raw.get("samples"), list):
        samples = raw["samples"]
    elif isinstance(unit.get("calibration_samples"), list):
        samples = unit["calibration_samples"]
    if samples is None:
        return _na("无配对 score/correct 样本（报告未携带逐样本置信度；B6 decision_trace "
                   "只有规则分数，无逐候选正确性标签，故不产出校准样本）")
    return _calibration_from_samples(samples)


def _warnings_per_page(unit: dict[str, Any], page_count: int | None) -> dict[str, Any]:
    sources: dict[str, int] = {}
    missing: list[str] = []
    warnings = unit.get("warnings")
    if isinstance(warnings, list):
        sources["report"] = len(warnings)
    else:
        missing.append("report.warnings")
    purify = unit.get("purify")
    if isinstance(purify, dict) and isinstance(purify.get("warnings"), list):
        sources["purify"] = len(purify["warnings"])
    else:
        data = _event_data(unit, "purify.done")
        count = _as_int((data or {}).get("warnings"))
        if count is not None:
            sources["purify"] = count
        else:
            missing.append("purify.warnings")
    data = _event_data(unit, "skeleton.done")
    count = _as_int((data or {}).get("warnings"))
    if count is not None:
        sources["skeleton"] = count
    else:
        missing.append("skeleton.done.warnings")
    data = _event_data(unit, "write.done")
    if data is not None:
        raw = data.get("warnings")
        if isinstance(raw, list):
            sources["write"] = len(raw)
        else:
            count = _as_int(raw)
            if count is not None:
                sources["write"] = count
            else:
                missing.append("write.done.warnings")
    else:
        missing.append("write.done.warnings")
    audit_count = None
    measure = unit.get("measure") if isinstance(unit.get("measure"), dict) else {}
    metric = (measure.get("metrics") or {}).get("audit_warnings")
    if isinstance(metric, dict):
        audit_count = _as_int(metric.get("actual"))
    if audit_count is None and isinstance(unit.get("smoke"), dict):
        audit = unit["smoke"].get("audit")
        if isinstance(audit, dict):
            audit_count = _as_int(audit.get("warnings"))
    if audit_count is not None:
        sources["audit"] = audit_count
    else:
        missing.append("audit_warnings")
    total = sum(sources.values())
    if page_count is None or page_count <= 0:
        return _na("缺 pages，无法计算每页 warning 数", total=total, pages=None, value=None,
                   sources=sources, missing_sources=missing)
    return {
        "status": "available", "total": total, "pages": page_count,
        "value": total / page_count, "sources": sources, "missing_sources": missing,
        "source": "report.warnings + purify.warnings + skeleton.done.warnings + "
                  "write.done.warnings + audit_warnings",
    }


# ---------------------------------------------------------------------------
# 单元条目 / 分组 / 契约
# ---------------------------------------------------------------------------

def _unit_entry(unit: dict[str, Any], report: dict[str, Any], root: Path) -> dict[str, Any]:
    key = unit_key(unit)
    uid = str(unit.get("id") or unit.get("unit") or "?")
    cls = str(unit.get("class") or "?")
    page_count = _pages(unit)
    gate_status = unit.get("gate_status") or unit.get("status") or "unknown"
    formal_status = unit.get("status") if report.get("formal") else None
    return {
        "unit": key, "id": uid, "class": cls,
        "dev_only": bool(unit.get("dev_only")),
        "split": split_of(uid),
        "source": _source_kind(unit, root),
        "domain": _domain(unit),
        "gate": str(gate_status),
        "formal_status": formal_status,
        "pages": page_count,
        "note_f1": _note_f1(unit),
        "abstain": _abstain(unit),
        "lossy": _lossy(unit),
        "strict": _strict(unit),
        "warnings_per_page": _warnings_per_page(unit, page_count),
        "checks": _check(unit, page_count, root),
        "calibration": _calibration(unit),
        "structure": _structure(unit, root),
    }


def _mean(values: list[float]) -> float | None:
    return sum(values) / len(values) if values else None


def _rate(hits: int, attempts: int) -> float | None:
    return hits / attempts if attempts > 0 else None


def _status_counts(entries: list[dict[str, Any]], field: str) -> dict[str, int]:
    counts = {"pass": 0, "pending": 0, "fail": 0, "error": 0}
    for entry in entries:
        status = entry.get(field)
        if status in counts:
            counts[status] += 1
        elif status is not None:
            counts[str(status)] = counts.get(str(status), 0) + 1
    return counts


def _merge_calibration(entries: list[dict[str, Any]]) -> dict[str, Any]:
    usable = [entry["calibration"] for entry in entries
              if entry["calibration"].get("status") == "available"]
    if not usable:
        return _na("分组内无 calibration samples")
    merged: dict[tuple[float, float], dict[str, Any]] = {}
    samples = 0
    invalid = 0
    for item in usable:
        samples += int(item.get("samples") or 0)
        invalid += int(item.get("invalid_samples") or 0)
        for bucket in item.get("bins") or []:
            key = (float(bucket["lo"]), float(bucket["hi"]))
            target = merged.setdefault(key, {"count": 0, "score_sum": 0.0, "correct": 0.0})
            count = int(bucket.get("count") or 0)
            target["count"] += count
            if count:
                target["score_sum"] += float(bucket["mean_score"]) * count
                target["correct"] += float(bucket["accuracy"]) * count
    if samples <= 0:
        return _na("分组内 calibration samples 为空")
    bins = []
    ece = 0.0
    for (lo, hi), bucket in sorted(merged.items()):
        count = bucket["count"]
        mean_score = bucket["score_sum"] / count if count else None
        accuracy = bucket["correct"] / count if count else None
        gap = accuracy - mean_score if count else None
        if count and gap is not None:
            ece += count / samples * abs(gap)
        bins.append({"lo": lo, "hi": hi, "count": count, "mean_score": mean_score,
                     "accuracy": accuracy, "gap": gap})
    return {"status": "available", "samples": samples, "invalid_samples": invalid,
            "ece": ece, "bins": bins,
            "accuracy": sum(b["accuracy"] * b["count"] for b in bins if b["count"]) / samples,
            "mean_score": sum(b["mean_score"] * b["count"] for b in bins if b["count"])
            / samples,
            "source": "pooled unit.calibration.samples bins"}


def _group_entry(entries: list[dict[str, Any]]) -> dict[str, Any]:
    gate = _status_counts(entries, "gate")
    formal_values = [entry.get("formal_status") for entry in entries
                     if entry.get("formal_status") is not None]
    formal = None
    if formal_values:
        counts = {"units": len(entries), "pass": 0, "pending": 0, "fail": 0, "error": 0}
        for value in formal_values:
            if value in counts:
                counts[value] += 1
            else:
                counts[str(value)] = counts.get(str(value), 0) + 1
        formal = counts

    lossy_units = [entry["lossy"] for entry in entries
                   if entry["lossy"].get("status") == "available"]
    lossy_true = sum(1 for item in lossy_units if item.get("value") is True)
    lossy = {
        "evaluated_units": len(lossy_units), "lossy_units": lossy_true,
        "rate": lossy_true / len(lossy_units) if lossy_units else None,
        "reasons_total": sum(int(item.get("reasons") or 0) for item in lossy_units),
    }

    strict_units = [entry["strict"] for entry in entries
                    if entry["strict"].get("status") in ("pass", "fail")]
    strict_passed = sum(1 for item in strict_units if item.get("status") == "pass")
    strict = {
        "evaluated_units": len(strict_units), "passed_units": strict_passed,
        "failed_units": len(strict_units) - strict_passed,
        "rate": strict_passed / len(strict_units) if strict_units else None,
        "inferred_units": sum(1 for item in strict_units if item.get("inferred")),
    }

    f1_items = [entry["note_f1"] for entry in entries]
    f1_values = [float(item["value"]) for item in f1_items
                 if item.get("status") == "available" and item.get("value") is not None]
    note_f1 = {
        "status": "available" if f1_values else "N/A",
        "value": _mean(f1_values), "aggregation": "macro_mean",
        "units_available": len(f1_values),
        "units_na": len(f1_items) - len(f1_values),
    }

    abstain_items = [entry["abstain"] for entry in entries
                     if entry["abstain"].get("status") == "available"]
    abstain_abstained = sum(int(item.get("abstained") or 0) for item in abstain_items
                            if item.get("abstained") is not None)
    abstain_cells = sum(int(item.get("cells") or 0) for item in abstain_items
                        if item.get("cells") is not None)
    abstain = {
        "units_available": len(abstain_items),
        "abstained": abstain_abstained if abstain_items else None,
        "cells": abstain_cells if abstain_items else None,
        "rate": (abstain_abstained / abstain_cells) if abstain_cells else None,
        "aggregation": "micro" if abstain_cells else "N/A",
    }

    tie_items = [entry["structure"]["tie"] for entry in entries]
    retention_items = [item for item in tie_items
                       if item.get("retention") is not None and item.get("expected")]
    expected_ret = sum(int(item["expected"]) for item in retention_items)
    retained = sum(int(item["retained"]) for item in retention_items)

    def _sum_or_none(name: str) -> int | None:
        values = [int(item[name]) for item in tie_items if item.get(name) is not None]
        return sum(values) if values else None

    tie = {
        "units_available": len(retention_items),
        "expected": expected_ret, "retained": retained,
        "dropped": sum(int(item["dropped"]) for item in retention_items),
        "retention": (retained / expected_ret) if expected_ret else None,
        "expected_all": _sum_or_none("expected"),
        "actual": _sum_or_none("actual"),
        "tie_in_truth": _sum_or_none("tie_in_truth"),
    }

    warn_items = [entry["warnings_per_page"] for entry in entries
                  if entry["warnings_per_page"].get("status") == "available"]
    warnings = {
        "units_available": len(warn_items),
        "warnings": sum(int(item.get("total") or 0) for item in warn_items),
        "pages": sum(int(item.get("pages") or 0) for item in warn_items),
        "per_page": None,
    }
    if warnings["pages"]:
        warnings["per_page"] = warnings["warnings"] / warnings["pages"]

    check_items = [entry["checks"] for entry in entries
                   if entry["checks"].get("status") == "available"]
    if check_items:
        attempts = sum(int(item.get("attempts") or 0) for item in check_items)
        hits = sum(int(item.get("hits") or 0) for item in check_items)
        budgets = [item.get("budget_total") for item in check_items]
        has_budget = all(isinstance(value, (int, float)) for value in budgets)
        budget_total = sum(float(value) for value in budgets) if has_budget else None
        merged_rules: dict[tuple[str, str, str], dict[str, Any]] = {}
        for item in check_items:
            for rule in item.get("by_rule") or []:
                if not isinstance(rule, dict):
                    continue
                key = (str(rule.get("scope") or "?"), str(rule.get("rule_id") or "?"),
                       str(rule.get("target") or "?"))
                entry = merged_rules.setdefault(key, {
                    "rule_id": key[1], "scope": key[0], "target": key[2],
                    "rule": str(rule.get("rule") or ""),
                    "evidence": str(rule.get("evidence") or ""),
                    "check_kind": str(rule.get("check_kind") or ""),
                    "attempts": 0, "hits": 0,
                    "budget_per_page": None, "budget_source": None,
                    "enforced": None, "budget_status": "not_declared",
                })
                entry["attempts"] += int(rule.get("attempts") or 0)
                entry["hits"] += int(rule.get("hits") or 0)
                if (entry["budget_per_page"] is None
                        and isinstance(rule.get("budget_per_page"), (int, float))):
                    entry["budget_per_page"] = rule.get("budget_per_page")
                for field in ("budget_source", "enforced"):
                    if entry[field] is None and rule.get(field) is not None:
                        entry[field] = rule.get(field)
                if entry["budget_per_page"] is not None:
                    entry["budget_status"] = "declared"
        by_rule = []
        for key in sorted(merged_rules):
            entry = merged_rules[key]
            by_rule.append({**entry, "hit_rate": _rate(entry["hits"], entry["attempts"])})
        statuses = [item.get("budget_status") for item in check_items]
        if statuses and all(status == "declared" for status in statuses):
            budget_status = "declared"
        elif any(status in ("declared", "partial") for status in statuses):
            budget_status = "partial"
        else:
            budget_status = "not_declared"
        sources = sorted({str(item.get("budget_source")) for item in check_items
                          if item.get("budget_source")})
        enforced_flags = [item.get("budget_enforced") for item in check_items
                          if isinstance(item.get("budget_enforced"), bool)]
        check = {
            "status": "available", "units_available": len(check_items),
            "attempts": attempts, "hits": hits,
            "hit_rate": hits / attempts if attempts else None,
            "budget_status": budget_status,
            "budget_source": "; ".join(sources) if sources else None,
            "budget_enforced": any(enforced_flags) if enforced_flags else None,
            "budget_total": budget_total,
            "budget_utilization": (attempts / budget_total) if budget_total else None,
            "by_rule": by_rule,
        }
    else:
        check = _na("分组内无 checks 统计（B6 decision_trace 未接入或旧 dump）")

    structure = _group_structure(entries)
    return {
        "units": len(entries),
        "gate": gate,
        "formal": formal,
        "lossy": lossy,
        "strict": strict,
        "note_f1": note_f1,
        "abstain": abstain,
        "tie": tie,
        "warnings_per_page": warnings,
        "checks": check,
        "calibration": _merge_calibration(entries),
        "structure": structure,
    }


def _group_structure(entries: list[dict[str, Any]]) -> dict[str, Any]:
    structures = [entry["structure"] for entry in entries]

    def items(name: str) -> list[dict[str, Any]]:
        return [item[name] for item in structures if isinstance(item.get(name), dict)]

    def sum_field(rows: list[dict[str, Any]], key: str) -> int | float | None:
        values = [row.get(key) for row in rows if row.get(key) is not None]
        if not values or not all(isinstance(value, (int, float))
                                 and not isinstance(value, bool) for value in values):
            return None
        return sum(values)

    def mean_field(rows: list[dict[str, Any]], key: str) -> float | None:
        values = [float(row[key]) for row in rows
                  if isinstance(row.get(key), (int, float))
                  and not isinstance(row.get(key), bool)]
        return _mean(values)

    def ratio_metric(name: str) -> dict[str, Any]:
        items = [item[name] for item in structures if isinstance(item.get(name), dict)]
        matched = sum(int(item.get("matched") or 0) for item in items
                      if item.get("matched") is not None)
        total = sum(int(item.get("total") or 0) for item in items
                    if item.get("total") is not None)
        avail = sum(1 for item in items if item.get("status") in ("pass", "fail"))
        return {"units": len(items), "units_available": avail,
                "units_pass": sum(1 for item in items if item.get("status") == "pass"),
                "units_fail": sum(1 for item in items if item.get("status") == "fail"),
                "matched": matched, "total": total,
                "value": (matched / total) if total else None}

    def signature_metric(name: str) -> dict[str, Any]:
        """签名子项按单元聚合：pass/fail 单元数 + 可得的 matched/total。"""
        rows = items(name)
        counts = [item for item in rows
                  if isinstance(item.get("matched"), (int, float))
                  and isinstance(item.get("total"), (int, float))]
        matched = sum(int(item["matched"]) for item in counts)
        total = sum(int(item["total"]) for item in counts)
        return {
            "units": len(rows),
            "units_available": sum(1 for item in rows
                                   if item.get("status") in ("pass", "fail")),
            "units_pass": sum(1 for item in rows if item.get("status") == "pass"),
            "units_fail": sum(1 for item in rows if item.get("status") == "fail"),
            "matched": matched if counts else None,
            "total": total if counts else None,
            "value": (matched / total) if total else None,
        }

    count_rows = items("measure_count")
    rest_rows = items("rests")
    duration_rows = items("durations")
    abstain_actual = sum_field(rest_rows, "abstain_actual")
    abstain_expected = sum_field(rest_rows, "abstain_expected")
    rest_abstain = (abstain_actual / abstain_expected
                    if isinstance(abstain_actual, (int, float))
                    and isinstance(abstain_expected, (int, float))
                    and abstain_expected else None)
    return {
        "measure_count": {
            "units": len(count_rows),
            "actual": sum_field(count_rows, "actual"),
            "expected": sum_field(count_rows, "expected"),
            "units_pass": sum(1 for row in count_rows if row.get("status") == "pass"),
        },
        "printed_chain": ratio_metric("printed_chain"),
        "clef": signature_metric("clef"),
        "key": signature_metric("key"),
        "time_signature": ratio_metric("time_signature"),
        "clef_changes": signature_metric("clef_changes"),
        "key_changes": signature_metric("key_changes"),
        "multirest": ratio_metric("multirest"),
        "rests": {
            "units": len(rest_rows),
            "expected_glyphs": sum_field(rest_rows, "expected_glyphs"),
            "actual_glyphs": sum_field(rest_rows, "actual_glyphs"),
            "cell_exact_ok": sum_field(rest_rows, "cell_exact_ok"),
            "cell_exact_total": sum_field(rest_rows, "cell_exact_total"),
            "fabrication": sum_field(rest_rows, "fabrication"),
            "rest_glyph_f1_mean": mean_field(rest_rows, "rest_glyph_f1"),
            "rest_abstain_rate": rest_abstain,
        },
        "durations": {
            "units": len(duration_rows),
            "incomplete_beats": sum_field(duration_rows, "incomplete_beats"),
            "measures_written": sum_field(duration_rows, "measures_written"),
            "measures_expected": sum_field(duration_rows, "measures_expected"),
            "units_pass": sum(1 for row in duration_rows if row.get("status") == "pass"),
        },
    }


def _verdict(report: dict[str, Any], entries: list[dict[str, Any]]) -> dict[str, Any]:
    gate_counts = {"units": len(entries), **_status_counts(entries, "gate")}
    formal = bool(report.get("formal"))
    formal_counts = ({"units": len(entries), **_status_counts(entries, "formal_status")}
                     if formal else None)
    summary = report.get("summary") if isinstance(report.get("summary"), dict) else None
    gate_summary = (report.get("gate_summary")
                    if isinstance(report.get("gate_summary"), dict) else None)
    degraded = report.get("degraded") if isinstance(report.get("degraded"), list) else []
    return {
        "formal": formal,
        "formal_summary": summary if summary is not None else formal_counts,
        "gate_summary": gate_summary if gate_summary is not None else gate_counts,
        "gate_counts": gate_counts,
        "formal_counts": formal_counts,
        "degraded_units": [entry.get("unit") for entry in degraded
                           if isinstance(entry, dict) and entry.get("unit")],
        "degraded": degraded,
    }


def _build_groups(entries: dict[str, dict[str, Any]]) -> dict[str, dict[str, Any]]:
    buckets: dict[str, list[dict[str, Any]]] = {}
    for entry in entries.values():
        keys = [
            f"split:{entry['split']}",
            f"source:{entry['source']}",
            f"domain:{entry['domain']}",
            f"class:{entry['class']}",
            f"dev_only:{str(entry.get('dev_only', False)).lower()}",
        ]
        for key in keys:
            buckets.setdefault(key, []).append(entry)
    return {key: _group_entry(buckets[key]) for key in sorted(buckets)}


def derive_c6(report: dict[str, Any], root: Path | str | None = None) -> dict[str, Any]:
    """从 report（schema v1/v2）派生 C6 指标契约；不修改传入 report。"""
    root_path = Path(root) if root is not None else DEFAULT_ROOT
    raw_units = report.get("units")
    units = [unit for unit in raw_units if isinstance(unit, dict)] \
        if isinstance(raw_units, list) else []
    entries: dict[str, dict[str, Any]] = {}
    for unit in units:
        entries[unit_key(unit)] = _unit_entry(unit, report, root_path)
    summary = _group_entry(list(entries.values()))
    return {
        "version": C6_CONTRACT_VERSION,
        "report_schema_version": REPORT_SCHEMA_VERSION,
        "definitions": dict(DEFINITIONS),
        "units": entries,
        "groups": _build_groups(entries),
        "summary": summary,
        "verdict": _verdict(report, list(entries.values())),
        "notes": [
            "C6 字段只观测、不改变任何层判定/阈值；verdict 仍以既有 gate/formal 口径为准。",
            "N/A=报告字段或结构证据缺失（reason 给出原因），不是 0；不写无数据支撑的指标。",
            "gate 与 formal（--formal 时）分列并与 lossy/strict 同框；单项总表不等于全过。",
            "dev_only:true/false 分组把 dev-only smoke 与 truth 单元分开计数，不改 gate 口径。",
        ],
    }


def enrich_report(report: dict[str, Any], root: Path | str | None = None) -> dict[str, Any]:
    """写盘前原地迁移：补齐 metric_contract，并把 schema_version 升到当前版本。"""
    existing = report.get("metric_contract")
    if not (isinstance(existing, dict)
            and existing.get("version") == C6_CONTRACT_VERSION):
        report["metric_contract"] = derive_c6(report, root)
    current = report.get("schema_version")
    if not isinstance(current, int) or isinstance(current, bool) or \
            current < REPORT_SCHEMA_VERSION:
        report["schema_version"] = REPORT_SCHEMA_VERSION
    return report


# ---------------------------------------------------------------------------
# markdown 渲染
# ---------------------------------------------------------------------------

def _num(value: Any, digits: int = 3) -> str:
    if value is None:
        return "—"
    if isinstance(value, bool):
        return "yes" if value else "no"
    if isinstance(value, int):
        return str(value)
    if isinstance(value, (int, float)):
        return f"{value:.{digits}f}"
    return str(value)


def _pct(value: Any) -> str:
    if value is None:
        return "—"
    return f"{float(value) * 100:.1f}%"


def _pct_or_na(value: Any) -> str:
    return "N/A" if value is None else _pct(value)


def _strict_cell(strict: dict[str, Any]) -> str:
    """strict 表格单元：推断结果加 *（pass*/fail*），实际 --strict 运行不加星。"""
    status = str(strict.get("status", "N/A"))
    if status in ("pass", "fail") and strict.get("inferred"):
        return f"{status}*"
    return status


def _contract_for(report: dict[str, Any]) -> dict[str, Any]:
    existing = report.get("metric_contract")
    if isinstance(existing, dict) and existing.get("version") == C6_CONTRACT_VERSION:
        return existing
    return derive_c6(report)


def render_c6_section(report: dict[str, Any]) -> list[str]:
    """C6 汇总（同框）、结构门、休止/时值、分组与口径；纯渲染，不写文件。"""
    contract = _contract_for(report)
    entries = contract.get("units") or {}
    ordered = list(entries.values())
    summary = contract.get("summary") or {}
    verdict = contract.get("verdict") or {}
    lines: list[str] = []
    lines.append("## C6 指标总览（gate / formal / lossy / strict 同框）")
    lines.append("")
    gate = verdict.get("gate_summary") or summary.get("gate") or {}
    formal_summary = verdict.get("formal_summary")
    strict_summary = summary.get("strict") or {}
    strict_evaluated = int(strict_summary.get("evaluated_units") or 0)
    strict_inferred = int(strict_summary.get("inferred_units") or 0)
    strict_marker = ""
    if strict_evaluated:
        strict_marker = (f"（inferred={strict_inferred}/{strict_evaluated}；* 为反事实推断，"
                         "非实际 --strict）" if strict_inferred else "（实际 --strict 运行）")
    formal_text = "（未启用 --formal）"
    if formal_summary:
        formal_text = (f"pass={formal_summary.get('pass', 0)} "
                       f"pending={formal_summary.get('pending', 0)} "
                       f"fail={formal_summary.get('fail', 0)} "
                       f"error={formal_summary.get('error', 0)}")
    lines.append(
        f"- 汇总：gate（降级前）pass={gate.get('pass', 0)} pending={gate.get('pending', 0)} "
        f"fail={gate.get('fail', 0)} error={gate.get('error', 0)}；formal {formal_text}；"
        f"lossy={summary.get('lossy', {}).get('lossy_units', 0)}/"
        f"{summary.get('lossy', {}).get('evaluated_units', 0)}；"
        f"strict 可过={summary.get('strict', {}).get('passed_units', 0)}/"
        f"{strict_evaluated}{strict_marker}；"
        f"degraded={', '.join(verdict.get('degraded_units') or []) or '无'}")
    lines.append("- 读法：gate 是门状态（--formal 时为降级前 `gate_status`），formal 是交付状态；"
                 "lossy/strict 来自 write 输出；本表同框展示，不把单项总表当“全过”。"
                 "strict 默认是反事实推断（评估未启用 `--strict`）：lossy=false 且产出 .gp "
                 "且 exit=0 才记 pass；表格用 `pass*`/`fail*`、分组率用 * 标记推断，"
                 "不是实际 --strict 运行。N/A=无数据（原因见 `metric_contract.units[*].*`）。")
    signature = (summary.get("structure") or {})
    signature_parts = []
    for name, label in (("clef", "clef_ok"), ("key", "key_ok"),
                        ("time_signature", "time_ok"), ("clef_changes", "clef_changes"),
                        ("key_changes", "key_changes")):
        item = signature.get(name) or {}
        if item.get("units_available"):
            signature_parts.append(
                f"{label}={item.get('units_pass', 0)}/{item.get('units_available', 0)}")
    if signature_parts:
        lines.append("- 签名子项 gate pass（只观测；merged gate 仍以上方 gate 汇总/verdict 为准）："
                     + "，".join(signature_parts) + "。")
    lines.append("")
    lines.append("| unit | split | source | domain | gate | formal | lossy | strict | note F1 | "
                 "tie retained | abstain | warn/page | check | calibration |")
    lines.append("|---|---|---|---|---|---|---|---|---|---|---|---|---|---|")
    for entry in ordered:
        lossy = entry.get("lossy") or {}
        strict = entry.get("strict") or {}
        note_f1 = entry.get("note_f1") or {}
        tie = (entry.get("structure") or {}).get("tie") or {}
        abstain = entry.get("abstain") or {}
        warn = entry.get("warnings_per_page") or {}
        check = entry.get("checks") or {}
        calibration = entry.get("calibration") or {}
        formal_cell = entry.get("formal_status") if report.get("formal") else "—"
        tie_cell = "N/A"
        if tie.get("retention") is not None:
            tie_cell = f"{tie.get('retained')}/{tie.get('expected')} ({_pct(tie.get('retention'))})"
        check_cell = "N/A"
        if check.get("status") == "available":
            hit_rate = check.get("hit_rate")
            check_cell = (f"{check.get('hits')}/{check.get('attempts')}"
                           + (f" ({_pct(hit_rate)})" if hit_rate is not None else ""))
        calibration_cell = ("N/A" if calibration.get("status") != "available"
                            else f"ECE={_num(calibration.get('ece'))}")
        lines.append(
            f"| `{entry.get('unit')}` | {entry.get('split')} | {entry.get('source')} | "
            f"{entry.get('domain')} | {entry.get('gate')} | {formal_cell if formal_cell else '—'} | "
            f"{_num(lossy.get('value')) if lossy.get('status') == 'available' else 'N/A'} | "
            f"{_strict_cell(strict)} | "
            f"{_num(note_f1.get('value')) if note_f1.get('status') == 'available' else 'N/A'} | "
            f"{tie_cell} | "
            f"{_pct_or_na(abstain.get('rate')) if abstain.get('status') == 'available' else 'N/A'} | "
            f"{_num(warn.get('value'), 2) if warn.get('status') == 'available' else 'N/A'} | "
            f"{check_cell} | {calibration_cell} |")
    lines.append("")
    lines.append("> strict 列：`pass*`/`fail*` 表示评估未启用 `--strict`，按 lossy=false 且产出"
                 " .gp 且 exit=0 反事实推断（JSON `metric_contract.units[*].strict.inferred=true`）；"
                 "仅 `write.strict=true` 的实际运行不加星。")
    lines.append("")
    check_summary = summary.get("checks") or {}
    check_rules = check_summary.get("by_rule") or []
    if check_rules:
        check_budget_status = check_summary.get("budget_status") or "not_declared"
        check_enforced = check_summary.get("budget_enforced")
        enforced_text = ("false" if check_enforced is False else
                         "true" if check_enforced is True else "N/A")
        lines.append("### 检查规则命中（B6 decision_trace；只观测；"
                     f"budget_status={check_budget_status}；enforced={enforced_text}）")
        lines.append("")
        lines.append("| rule_id | scope | target | check_kind | attempts | hits | hit_rate | "
                     "budget_per_page | enforced |")
        lines.append("|---|---|---|---|---|---|---|---|---|")
        for rule in check_rules:
            budget_cell = rule.get("budget_per_page")
            budget_cell = "N/A" if budget_cell is None else str(budget_cell)
            enforced_cell = rule.get("enforced")
            enforced_cell = ("N/A" if enforced_cell is None
                             else ("true" if enforced_cell else "false"))
            lines.append(
                f"| `{rule.get('rule_id')}` | {rule.get('scope')} | {rule.get('target')} | "
                f"{rule.get('check_kind')} | {rule.get('attempts')} | {rule.get('hits')} | "
                f"{_pct_or_na(rule.get('hit_rate'))} | {budget_cell} | {enforced_cell} |")
        lines.append("")
        if check_budget_status in ("declared", "partial"):
            lines.append(
                "> attempts=check trace 条目数；hits=passed 且 accepted 的条目数；"
                "B6-2 预算：`rule_budgets` 为保留规则的 budget_per_page（observed_max 监控"
                "阈值），enforced=false——只观测、不截断、不改判定；聚合 budget_total="
                "budget_per_page×pages。逐页/逐规则明细在 JSON `metric_contract` 的 "
                "`checks.by_page` / `checks.by_rule`。")
        else:
            lines.append("> attempts=check trace 条目数；hits=passed 且 accepted 的条目数；"
                         "当前无显式每页预算（budget=N/A，budget_status=not_declared），"
                         "不反推预算；逐页/逐规则明细在 JSON `metric_contract` 的 "
                         "`checks.by_page` / `checks.by_rule`。")
        lines.append("")
    lines.append("### 结构门（tie / 拍号继承 / measure / printed / 多小节休止）")
    lines.append("")
    lines.append("| unit | tie retained | tie total exp/act/tie_in | tie dropped | "
                 "time sig | measure count act/exp | printed chain | multirest |")
    lines.append("|---|---|---|---|---|---|---|---|")
    for entry in ordered:
        structure = entry.get("structure") or {}
        tie = structure.get("tie") or {}
        time_sig = structure.get("time_signature") or {}
        count = structure.get("measure_count") or {}
        printed = structure.get("printed_chain") or {}
        multi = structure.get("multirest") or {}
        if all(tie.get(key) is None for key in ("expected", "actual", "tie_in_truth")):
            tie_total = "N/A"
        else:
            tie_total = (f"{_num(tie.get('expected'))}/{_num(tie.get('actual'))}/"
                         f"{_num(tie.get('tie_in_truth'))}")
        time_cell = "N/A"
        if time_sig.get("status") != "N/A" and time_sig.get("matched") is not None:
            time_cell = (f"{time_sig.get('matched')}/{time_sig.get('total')} "
                         f"{time_sig.get('status')}")
        elif time_sig.get("status") not in (None, "N/A"):
            time_cell = f"{time_sig.get('status')}（{time_sig.get('source', '')}）"
        count_cell = "N/A"
        if count.get("status") != "N/A":
            count_cell = f"{_num(count.get('actual'))}/{_num(count.get('expected'))} " \
                         f"{count.get('status')}"
        printed_cell = "N/A"
        if printed.get("status") != "N/A" and printed.get("matched") is not None:
            printed_cell = f"{printed.get('matched')}/{printed.get('total')} " \
                           f"{printed.get('status')}"
        elif printed.get("status") not in (None, "N/A"):
            printed_cell = f"{printed.get('status')}（{_num(printed.get('value'))}）"
        multi_cell = "N/A"
        if multi.get("status") != "N/A" and multi.get("matched") is not None:
            multi_cell = f"{multi.get('matched')}/{multi.get('total')} {multi.get('status')}"
        elif multi.get("status") not in (None, "N/A"):
            multi_cell = str(multi.get("status"))
        tie_cell = "N/A"
        if tie.get("retention") is not None:
            tie_cell = f"{tie.get('retained')}/{tie.get('expected')} ({_pct(tie.get('retention'))})"
        lines.append(
            f"| `{entry.get('unit')}` | {tie_cell} | {tie_total} | "
            f"{'N/A' if tie.get('dropped') is None else _num(tie.get('dropped'))} | "
            f"{time_cell} | {count_cell} | {printed_cell} | {multi_cell} |")
    lines.append("")
    lines.append("> 结构门读数：tie retained=0/6 之类的结构损失会与 gate 同页暴露，但 C6 字段"
                 "本身不改 verdict（`verdict_gate=false` 的为观测项；skeleton 模式已有硬门"
                 "复用既有判据）。拍号/printed/multirest 的 artifact 口径见下方定义。")
    lines.append("")
    lines.append("### 谱号 / 调号 / 拍号子项（T03；逐 staff/track；key 只比 fifths）")
    lines.append("")
    lines.append("| unit | clef_ok | key_ok | time_ok | clef_changes | key_changes |")
    lines.append("|---|---|---|---|---|---|")
    for entry in ordered:
        structure = entry.get("structure") or {}
        cells = []
        for name in ("clef", "key", "time_signature", "clef_changes", "key_changes"):
            item = structure.get(name) or {}
            status = item.get("status")
            if status in (None, "N/A"):
                cells.append("N/A")
                continue
            matched = item.get("matched")
            total = item.get("total")
            if isinstance(matched, (int, float)) and isinstance(total, (int, float)):
                cells.append(f"{matched}/{total} {status}")
            else:
                cells.append(str(status))
        lines.append(f"| `{entry.get('unit')}` | " + " | ".join(cells) + " |")
    lines.append("")
    lines.append("> 读法：clef_ok=有效谱号+全部 clef_changes；key_ok=有效 fifths+全部 "
                 "key_changes（不比 major 准确率，生产端 major 恒 true 是已知 limitation；"
                 "unknown 不等于 0）；time_ok=shared 全部 time 条目。P 时子项 gate 硬门、V 只"
                 "记录；`clef_changes`/`key_changes` 是 record-only 明细；merged "
                 "`clef_key_time_ok` 仍为兼容 gate。courtesy 不算 change；change 的 "
                 "missing/extra/order/duplicate/base 冲突判失败；per-track 按 (TrackId,staff) "
                 "对齐，旧全局 meta fallback 见口径定义；C6 字段本身不改 verdict。")
    lines.append("")
    lines.append("### 休止 / 时值")
    lines.append("")
    lines.append("| unit | rests dump | expected cells/glyphs | actual glyphs | rest_glyph_f1 | "
                 "cell exact | fabrication | rest abstain | write measures | incomplete beats | "
                 "duration lossy codes |")
    lines.append("|---|---|---|---|---|---|---|---|---|---|---|")
    for entry in ordered:
        structure = entry.get("structure") or {}
        rests = structure.get("rests") or {}
        durations = structure.get("durations") or {}
        # 无评分样本（rest_glyph_f1=N/A）时仍保留 dump/计数/fabrication 的可读性；
        # 只有整段缺失才整行 N/A，避免把 0/0、actual=0、fabrication=0 一并抹成 N/A。
        if not rests:
            rests_cells = ["N/A"] * 8
        else:
            rests_cells = [
                "present" if rests.get("dump_present") else "missing",
                f"{_num(rests.get('expected_cells'))}/{_num(rests.get('expected_glyphs'))}",
                _num(rests.get("actual_glyphs")),
                _num(rests.get("rest_glyph_f1")),
                f"{_num(rests.get('cell_exact_ok'))}/{_num(rests.get('cell_exact_total'))}",
                _num(rests.get("fabrication")),
                _pct(rests.get("rest_abstain_rate")),
            ]
        if durations.get("status") == "N/A":
            dur_cells = ["N/A", "N/A", "N/A"]
        else:
            codes = ", ".join(f"{code}={count}"
                              for code, count in (durations.get("lossy_code_counts") or {}).items())
            dur_cells = [
                (f"{_num(durations.get('measures_written'))}/"
                 f"{_num(durations.get('measures_expected'))}"),
                _num(durations.get("incomplete_beats")),
                codes or "—",
            ]
        lines.append(
            f"| `{entry.get('unit')}` | " + " | ".join(rests_cells) + " | " +
            " | ".join(dur_cells) + " |")
    lines.append("")
    lines.append("### 分组（来源 / 域 / 单元 / dev / holdout）")
    lines.append("")
    lines.append("| group | units | gate pass/fail/pending/error | lossy rate | strict pass rate | "
                 "note F1 | tie retention | abstain | warn/page | checks hit/budget | calib ECE |")
    lines.append("|---|---|---|---|---|---|---|---|---|---|---|")
    all_row = {"group": "all", **summary}
    group_rows = [all_row] + [{"group": key, **value}
                              for key, value in (contract.get("groups") or {}).items()]
    for row in group_rows:
        gate_counts = row.get("gate") or {}
        lossy = row.get("lossy") or {}
        strict = row.get("strict") or {}
        f1 = row.get("note_f1") or {}
        tie = row.get("tie") or {}
        abstain = row.get("abstain") or {}
        warnings = row.get("warnings_per_page") or {}
        check = row.get("checks") or {}
        calibration = row.get("calibration") or {}
        check_cell = "N/A"
        if check.get("status") == "available":
            check_cell = f"{check.get('hits')}/{check.get('attempts')} / " \
                          f"{_num(check.get('budget_total'))}"
        lines.append(
            f"| {row.get('group')} | {row.get('units', 0)} | "
            f"{gate_counts.get('pass', 0)}/{gate_counts.get('fail', 0)}/"
            f"{gate_counts.get('pending', 0)}/{gate_counts.get('error', 0)} | "
            f"{_pct_or_na(lossy.get('rate'))} ({lossy.get('lossy_units', 0)}/"
            f"{lossy.get('evaluated_units', 0)}) | "
            f"{_pct_or_na(strict.get('rate'))} ({strict.get('passed_units', 0)}/"
            f"{strict.get('evaluated_units', 0)}"
            + (f"*; inferred={strict.get('inferred_units')}"
               if strict.get("inferred_units") else "") + ") | "
            f"{_num(f1.get('value'))} (n={f1.get('units_available', 0)}/"
            f"N/A={f1.get('units_na', 0)}) | "
            f"{_pct_or_na(tie.get('retention'))} ({tie.get('retained', 0)}/"
            f"{tie.get('expected', 0)}) | "
            f"{_pct_or_na(abstain.get('rate'))} | "
            f"{'N/A' if warnings.get('per_page') is None else _num(warnings.get('per_page'), 2)} | "
            f"{check_cell} | "
            f"{_num(calibration.get('ece')) if calibration.get('status') == 'available' else 'N/A'} |")
    lines.append("")
    lines.append("> 分组：split 复用 `harness_common.DEV_UNITS/HOLDOUT_UNITS`；source 由 manifest "
                 "`source.kind` 只读回填（缺失 unknown）；domain=P_scan/V_video/V_row。"
                 "dev_only:true=dev-only smoke（无 truth，只验证 exit/schema/计数），"
                 "dev_only:false=truth 单元；units 逐单元分报见上表；groups 的 `unit` 维度即每个"
                 "单元条目本身。strict pass rate 带 * = 该组含 inferred 反事实推断单元"
                 "（inferred 数已在括号内列出）。")
    lines.append("")
    lines.append("### C6 口径（可复算；JSON 完整定义见 `metric_contract.definitions`）")
    lines.append("")
    for name, definition in (contract.get("definitions") or {}).items():
        lines.append(f"- **{name}**：{definition}")
    lines.append("")
    return lines


__all__ = [
    "C6_CONTRACT_VERSION", "DEFAULT_ROOT", "DEFINITIONS", "REPORT_SCHEMA_VERSION",
    "derive_c6", "enrich_report", "render_c6_section", "unit_key",
]
