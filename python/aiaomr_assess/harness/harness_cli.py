"""harness 命令行入口（从 eval_harness.py 拆出）。"""
from __future__ import annotations

import argparse
import json
from pathlib import Path

from .harness_common import ROOT, select_units
from .harness_report import render_markdown, run_harness


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="V/P audit+stitch eval harness")
    parser.add_argument("--dump-root", default=str(ROOT / "build" / "tmp" / "eval_runs"),
                        help="runs root：<root>/<unit>/dump/...")
    parser.add_argument("--units", nargs="*", default=None,
                        help="默认：holdout + dev 中有 truth 的单元")
    parser.add_argument("--split", default="all", choices=("all", "dev", "holdout"))
    parser.add_argument("--dump-override", action="append", default=None,
                        metavar="UNIT=PATH",
                        help="按 unit 覆盖 dump 目录（如 da_shi=build/tmp/eval_m4/da_shi/dump）")
    parser.add_argument("--json-out", default=None)
    parser.add_argument("--md-out", default=None)
    parser.add_argument("--json", action="store_true", help="stdout 输出 JSON")
    args = parser.parse_args(argv)
    overrides: dict[str, Path] = {}
    for item in args.dump_override or []:
        unit, _, path = item.partition("=")
        if not unit or not path:
            parser.error(f"--dump-override 需要 UNIT=PATH: {item!r}")
        overrides[unit] = Path(path)
    # C2：单元清单按 --split 先过滤再进入 harness（run_harness 内仍保留过滤做防御）。
    units = select_units(args.units, args.split)
    report = run_harness(Path(args.dump_root), units, args.split, overrides)
    if args.json_out:
        path = Path(args.json_out)
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(json.dumps(report, indent=2, ensure_ascii=False) + "\n",
                        encoding="utf-8")
    if args.md_out:
        path = Path(args.md_out)
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(render_markdown(report), encoding="utf-8")
    if args.json:
        # 同 cli.py：stdout 可能是 GBK 控制台，JSON 用 ASCII 转义避免 UnicodeEncodeError。
        print(json.dumps(report, ensure_ascii=True))
    else:
        print(render_markdown(report))
    return 0
