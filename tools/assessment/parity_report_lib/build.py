"""构建 parity 报告数据结构并渲染 markdown。"""

from __future__ import annotations

import hashlib
import json
from pathlib import Path
from typing import Any

from .collect import collect_unit
from .metrics import MetricBag, _stats, _threshold_pass
from .spec_constants import CODE_THRESHOLDS, IMAGING_PARAMS, PARITY_ASSERTIONS


def build_report(dump_root: Path, unit_groups: dict[str, str]) -> dict[str, Any]:
    groups: dict[str, MetricBag] = {}
    unit_meta: dict[str, Any] = {}
    for unit, group in unit_groups.items():
        bag, meta = collect_unit(dump_root, unit)
        groups.setdefault(group, MetricBag())
        target = groups[group]
        target.cells += bag.cells
        target.systems += bag.systems
        target.pages += bag.pages
        for name, values in bag.values.items():
            target.values.setdefault(name, []).extend(values)
        unit_meta[unit] = {**meta, "group": group}

    metrics = sorted({name for bag in groups.values() for name in bag.values})
    distributions = {
        metric: {group: _stats(bag.values.get(metric, [])) for group, bag in groups.items()}
        for metric in metrics
    }

    threshold_rows: list[dict[str, Any]] = []
    for spec in CODE_THRESHOLDS:
        row = {
            "id": spec["id"],
            "metric": spec["metric"],
            "op": spec["op"],
            "threshold": spec["value"],
            "source": spec["source"],
            "why": spec["why"],
            "pass_rate": {},
        }
        rates: dict[str, float] = {}
        for group, bag in groups.items():
            values = bag.values.get(spec["metric"], [])
            if not values:
                row["pass_rate"][group] = None
                continue
            passed = sum(1 for value in values if _threshold_pass(value, spec["op"], spec["value"]))
            rate = passed / len(values)
            row["pass_rate"][group] = round(rate, 4)
            rates[group] = rate
        if rates:
            row["spread"] = round(max(rates.values()) - min(rates.values()), 4)
            row["inconsistent"] = bool(row["spread"] >= 0.20)
        else:
            row["spread"] = None
            row["inconsistent"] = None
        threshold_rows.append(row)

    parity_pairs = [
        ("P_scan", "V_video"),
        ("P_scan", "V_row"),
    ]
    assertions: list[dict[str, Any]] = []
    for spec in PARITY_ASSERTIONS:
        metric = spec["metric"]
        for left, right in parity_pairs:
            left_stats = distributions.get(metric, {}).get(left, {})
            right_stats = distributions.get(metric, {}).get(right, {})
            if not left_stats.get("p50") or not right_stats.get("p50"):
                continue
            left_median = float(left_stats["p50"])
            right_median = float(right_stats["p50"])
            ratio = right_median / left_median if left_median else 0.0
            kind = spec.get("kind", "ratio")
            if kind == "abs_from_one":
                observed = round(abs(left_median - 1.0), 4)
                ok = observed <= float(spec.get("tolerance", 0.05))
            elif kind == "absdiff":
                observed = round(abs(right_median - left_median), 4)
                ok = observed <= float(spec.get("tolerance", 0.10))
            else:
                observed = round(ratio, 4)
                if kind == "ratio_wide":
                    ok = 0.75 <= ratio <= 1.25
                else:
                    ok = 0.90 <= ratio <= 1.10
            assertions.append(
                {
                    "id": spec["id"],
                    "pair": f"{left} vs {right}",
                    "metric": metric,
                    "left_p50": round(left_median, 4),
                    "right_p50": round(right_median, 4),
                    "observed": observed,
                    "target": spec["target"],
                    "ok": bool(ok),
                    "why": spec["why"],
                }
            )

    imaging = []
    for param in IMAGING_PARAMS:
        imaging.append(
            {
                **param,
                "observed": {
                    group: distributions.get(param["name"], {}).get(group)
                    for group in groups
                },
            }
        )

    return {
        "schema": "aiaomr.parity_geometry.v1",
        "generated_by": "tools/assessment/parity_report.py",
        "dump_root": str(dump_root),
        "unit_groups": unit_groups,
        "units": unit_meta,
        "groups": {
            group: {
                "cells": bag.cells,
                "systems": bag.systems,
                "pages": bag.pages,
                "metrics": sorted(bag.values),
            }
            for group, bag in groups.items()
        },
        "distributions": distributions,
        "thresholds": threshold_rows,
        "parity_assertions": assertions,
        "imaging_params": imaging,
        "priority_refactors": [
            {
                "id": "P1",
                "location": "src/skeleton/system/printed/number.cpp:128-132 + configs/skeleton.toml:169-170",
                "absolute_threshold": "V 预滤字号带 0.80–1.70deg（P 搜索带 0.35–2.60deg）",
                "normalized_quantity": "printed digit height / deg（本报告 printed_digit_height_deg）",
                "risk": "中：去掉 V 预滤后 1×6px 噪点会并入 token；需同时保留连通域面积/长宽比闸。",
            },
            {
                "id": "P2",
                "location": "src/skeleton/system/printed/count.cpp:225-228",
                "absolute_threshold": "粗条厚度门 P 0.20deg / V 0.35deg",
                "normalized_quantity": "line_thickness_deg（本报告 p50：P 0.059、V_row 0.143）",
                "risk": "中：改为 ≥3×实测线厚后，V_row 线厚 0.143*3=0.43deg 会把真实 0.6deg 粗条保留，但 P 0.059*3=0.18deg 仍需下限防 raster；需 dump 复核。",
            },
            {
                "id": "P3",
                "location": "src/skeleton/system/lines/tab.cpp:107-149",
                "absolute_threshold": "TAB 线 coverage 0.85（过滤）与 0.55（恢复）",
                "normalized_quantity": "tab_line_coverage（本报告 p10：P ~0.77、V_video/V_row ~0.87）",
                "risk": "中低：改为相对本页线覆盖率分位后，V 叠色线不再触发恢复分支；但低对比扫描可能整体偏低，需自适应下限。",
            },
            {
                "id": "P4",
                "location": "src/measure/staff/beam/adaptive.cpp:111-114",
                "absolute_threshold": "符干宽 px 下限 2px、梁厚 ratio 基于 px",
                "normalized_quantity": "stem_width_over_deg（本报告 V 中位 2–3px ≈0.10–0.15deg）",
                "risk": "中：1px 量化下 px→deg 会有 ±0.05deg 抖动；保留 1px 下限保护。",
            },
            {
                "id": "P5",
                "location": "src/measure/staff/head/internal.hpp:38-56",
                "absolute_threshold": "WZNCC 0.68/0.52 等语料校准分",
                "normalized_quantity": "notehead height/ellipse deg + interior ink/ring white 几何比（本报告 P/V notehead_height_deg 中位 1.06/1.00/1.06 基本一致）",
                "risk": "中高：WZNCC 绝对值与语料绑定；替换为几何比需要逐符号回归（P gallery 逐字节 / V 冻结基线）。",
            },
        ],
    }


def _fmt(value: Any) -> str:
    if value is None:
        return "—"
    if isinstance(value, float):
        return f"{value:.3f}"
    return str(value)


def render_markdown(report: dict[str, Any]) -> str:
    lines: list[str] = []
    lines.append("# P/V 归一化几何 parity 报告（统一几何 M1）")
    lines.append("")
    lines.append("只读 fixed dump 生成；不改检测代码/配置。")
    lines.append("")
    lines.append("## 分组与样本")
    lines.append("")
    lines.append("| unit | group | cells | systems | pages |")
    lines.append("|---|---|---|---|---|")
    for unit, meta in report["units"].items():
        lines.append(
            f"| {unit} | {meta['group']} | {meta['cells']} | {meta['systems']} | {meta['pages']} |"
        )
    lines.append("")
    lines.append("## 无量纲几何分布（p10 / p50 / p90）")
    lines.append("")
    groups = sorted(report["groups"].keys())
    metrics = sorted(report["distributions"].keys())
    lines.append("| metric | " + " | ".join(groups) + " |")
    lines.append("|---|" + "---|" * len(groups))
    for metric in metrics:
        cells = []
        for group in groups:
            stats = report["distributions"][metric].get(group, {})
            if not stats.get("n"):
                cells.append("—")
            else:
                cells.append(
                    f"{_fmt(stats['p10'])} / {_fmt(stats['p50'])} / {_fmt(stats['p90'])} (n={stats['n']})"
                )
        lines.append(f"| {metric} | " + " | ".join(cells) + " |")
    lines.append("")
    lines.append("## 同一绝对阈值的通过率（P/V 含义是否一致）")
    lines.append("")
    lines.append("| id | metric | 阈值 | P_scan | V_video | V_row | spread | 不一致 | 来源 |")
    lines.append("|---|---|---|---|---|---|---|---|---|")
    for row in report["thresholds"]:
        rates = row["pass_rate"]
        lines.append(
            f"| {row['id']} | {row['metric']} | {row['op']} {json.dumps(row['threshold'])} | "
            f"{_fmt(rates.get('P_scan'))} | {_fmt(rates.get('V_video'))} | {_fmt(rates.get('V_row'))} | "
            f"{_fmt(row['spread'])} | {'YES' if row['inconsistent'] else 'no'} | {row['source']} |"
        )
    lines.append("")
    lines.append("## parity 断言（P vs V 无量纲量）")
    lines.append("")
    lines.append("| id | pair | metric | 观测 | 目标 | 结果 |")
    lines.append("|---|---|---|---|---|---|")
    for row in report["parity_assertions"]:
        lines.append(
            f"| {row['id']} | {row['pair']} | {row['metric']} | {row['observed']} | "
            f"{row['target']} | {'PASS' if row['ok'] else 'FAIL'} |"
        )
    lines.append("")
    lines.append("## 最小 ImagingParams 字段集")
    lines.append("")
    lines.append("| 字段 | 单位 | 来源 | 更新粒度 |")
    lines.append("|---|---|---|---|")
    for param in report["imaging_params"]:
        lines.append(
            f"| `{param['name']}` | {param['unit']} | {param['source']} | {param['update']} |"
        )
    lines.append("")
    lines.append("## 优先改造点（按风险从低到高）")
    lines.append("")
    for item in report["priority_refactors"]:
        lines.append(f"### {item['id']}")
        lines.append("")
        lines.append(f"- 位置：`{item['location']}`")
        lines.append(f"- 当前绝对阈值：{item['absolute_threshold']}")
        lines.append(f"- 建议归一化量：{item['normalized_quantity']}")
        lines.append(f"- 风险：{item['risk']}")
        lines.append("")
    return "\n".join(lines) + "\n"


def _hash(text: str) -> str:
    return hashlib.sha256(text.encode("utf-8")).hexdigest()
