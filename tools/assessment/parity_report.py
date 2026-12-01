#!/usr/bin/env python
"""P/V 归一化几何 parity 报告（统一几何 M1）。

只读使用 fixed dump（默认 build/tmp/eval_fixed）里的 skeleton/staff/measure/audit
JSON 与 skeleton 导出的裁片 PNG，统计 P_scan / V_video / V_row 三组的无量纲几何分布，
并用当前生产代码中的绝对阈值反过来算“同一阈值通过率”，为 ImagingParams 重构提供证据。

用法：
    .venv/Scripts/python.exe tools/assessment/parity_report.py \
        --dump-root build/tmp/eval_fixed \
        --out build/tmp/parity_geometry \
        --evidence-root assessment/review/<timestamp>/evidence

产物（两份内容相同，JSON/MD 便于 diff）：
    <out>/parity_geometry.json
    <out>/parity_geometry.md
    <evidence-root>/parity_geometry.json / .md（如指定）

约束：不改产品代码/配置，不写 dump 内容；只读 PNG/JSON。
"""

from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path

from parity_report_lib.build import _hash, build_report, render_markdown
from parity_report_lib.spec_constants import DEFAULT_UNITS

ROOT = Path(__file__).resolve().parents[2]


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--dump-root",
        default=str(ROOT / "build" / "tmp" / "eval_fixed"),
        help="fixed dump root（<root>/<unit>/dump/...）",
    )
    parser.add_argument(
        "--out",
        default=str(ROOT / "build" / "tmp" / "parity_geometry"),
        help="输出目录（JSON/MD）",
    )
    parser.add_argument(
        "--evidence-root",
        default=None,
        help="证据副本目录（如 assessment/review/<ts>/evidence）",
    )
    parser.add_argument(
        "--unit",
        action="append",
        default=[],
        metavar="UNIT=GROUP",
        help="覆盖默认 unit->group 映射，可重复",
    )
    parser.add_argument(
        "--assert-parity",
        action="store_true",
        help="parity 断言失败时返回非 0（默认只报告）",
    )
    parser.add_argument("--json", action="store_true", help="stdout 输出 JSON 摘要")
    args = parser.parse_args(argv)

    unit_groups = dict(DEFAULT_UNITS)
    for item in args.unit:
        if "=" not in item:
            parser.error(f"--unit expects UNIT=GROUP, got {item!r}")
        unit, group = item.split("=", 1)
        unit_groups[unit] = group
    dump_root = Path(args.dump_root)
    if not dump_root.is_dir():
        print(f"missing dump root: {dump_root}", file=sys.stderr)
        return 2
    missing = [unit for unit in unit_groups if not (dump_root / unit / "dump").is_dir()]
    if missing:
        print(f"missing units under {dump_root}: {missing}", file=sys.stderr)
        return 2

    report = build_report(dump_root, unit_groups)
    json_text = json.dumps(report, indent=2, ensure_ascii=False, sort_keys=False) + "\n"
    md_text = render_markdown(report)
    out_dir = Path(args.out)
    out_dir.mkdir(parents=True, exist_ok=True)
    (out_dir / "parity_geometry.json").write_text(json_text, encoding="utf-8")
    (out_dir / "parity_geometry.md").write_text(md_text, encoding="utf-8")
    if args.evidence_root:
        evidence_dir = Path(args.evidence_root)
        evidence_dir.mkdir(parents=True, exist_ok=True)
        (evidence_dir / "parity_geometry.json").write_text(json_text, encoding="utf-8")
        (evidence_dir / "parity_geometry.md").write_text(md_text, encoding="utf-8")
    summary = {
        "json": str(out_dir / "parity_geometry.json"),
        "md": str(out_dir / "parity_geometry.md"),
        "json_sha256": _hash(json_text),
        "md_sha256": _hash(md_text),
        "units": {unit: meta["group"] for unit, meta in report["units"].items()},
        "threshold_inconsistent": [
            row["id"] for row in report["thresholds"] if row.get("inconsistent")
        ],
        "parity_failures": [
            row["id"] for row in report["parity_assertions"] if not row["ok"]
        ],
    }
    if args.json:
        print(json.dumps(summary, ensure_ascii=False, indent=2))
    else:
        print(f"parity report: {out_dir / 'parity_geometry.json'}")
        print(f"parity markdown: {out_dir / 'parity_geometry.md'}")
        print(f"json sha256: {summary['json_sha256']}")
        print(f"threshold inconsistencies: {summary['threshold_inconsistent']}")
        print(f"parity failures: {summary['parity_failures']}")
    if args.assert_parity and summary["parity_failures"]:
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
