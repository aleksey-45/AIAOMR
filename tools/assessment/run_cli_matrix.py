#!/usr/bin/env python3
"""CLI 回归矩阵：固定参数组合跑 aiaomr run，保存/对比退出码与 JSON 事件。

用法：
  python tools/assessment/run_cli_matrix.py --save build/tmp/cli_baseline.json
  python tools/assessment/run_cli_matrix.py --compare build/tmp/cli_baseline.json
  python tools/assessment/run_cli_matrix.py --exe build/ninja/src/cli/aiaomr.exe --save ...

默认跑 `--exe` 指定的二进制（缺省 build/src/cli/Release/aiaomr.exe），输出与 review
都落在 build/tmp/cli_matrix 下，不创建 out/；每条命令先打印到 stderr 便于核对实际 argv。

只依赖标准库；默认用 assessment/P/old_man_and_sea（单页，离线、无 AI）。
"""
from __future__ import annotations

import argparse
import json
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
EXE = ROOT / "build" / "src" / "cli" / "Release" / "aiaomr.exe"
UNIT = ROOT / "assessment" / "P" / "old_man_and_sea"
OUT = ROOT / "build" / "tmp" / "cli_matrix"
REVIEW = OUT / "review"


def normalize_event(event: dict) -> dict:
    data = event.get("data", {})
    if "input" in data:
        data["input"] = "<input>"
    event["data"] = data
    return event


def cases(exe: Path) -> list[tuple[str, list[str]]]:
    base = [str(exe), "run", "--input", str(UNIT / "images"),
            "--out", str(OUT / "unit"), "--song", "old_man_and_sea",
            "--class", "P", "--provider", "stub", "--json"]
    return [
        ("p_until_recognition", base + ["--until", "recognition"]),
        ("p_until_purify_dump", base + ["--until", "purify", "--dump"]),
        ("p_review", base + ["--until", "purify", "--review",
                             "--review-root", str(REVIEW), "--review-group", "single"]),
        ("bad_class", base + ["--class", "X"]),
    ]


def run_case(name: str, args: list[str]) -> dict:
    print(f"run: {subprocess.list2cmdline(args)}", file=sys.stderr)
    process = subprocess.run(args, check=False, capture_output=True, text=True,
                             cwd=str(ROOT))
    events = []
    for line in process.stdout.splitlines():
        line = line.strip()
        if not line:
            continue
        try:
            events.append(normalize_event(json.loads(line)))
        except json.JSONDecodeError:
            events.append({"raw": line})
    return {"name": name, "exit_code": process.returncode, "events": events}


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="aiaomr CLI matrix regression")
    parser.add_argument("--exe", default=str(EXE))
    parser.add_argument("--save", default=None)
    parser.add_argument("--compare", default=None)
    args = parser.parse_args(argv)
    exe = Path(args.exe)
    if not exe.is_file():
        print(f"missing executable: {args.exe}", file=sys.stderr)
        return 2
    OUT.parent.mkdir(parents=True, exist_ok=True)
    results = [run_case(name, command) for name, command in cases(exe)]
    payload = {"schema_version": 1, "cases": results}
    if args.save:
        path = Path(args.save)
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(json.dumps(payload, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
        print(f"saved: {path}")
    if args.compare:
        baseline = json.loads(Path(args.compare).read_text(encoding="utf-8"))
        base_cases = {case["name"]: case for case in baseline.get("cases", [])}
        problems: list[str] = []
        for case in results:
            base = base_cases.get(case["name"])
            if base is None:
                problems.append(f"new case: {case['name']}")
                continue
            if case["exit_code"] != base["exit_code"]:
                problems.append(f"{case['name']}: exit {base['exit_code']} -> {case['exit_code']}")
            if case["events"] != base["events"]:
                problems.append(f"{case['name']}: events changed")
        for name in sorted(set(base_cases) - {case["name"] for case in results}):
            problems.append(f"missing case: {name}")
        if problems:
            print(f"DIFF: {len(problems)} problem(s)", file=sys.stderr)
            for problem in problems:
                print(f"  {problem}", file=sys.stderr)
            return 1
        print(f"OK: {len(results)} CLI cases match")
    return 0


if __name__ == "__main__":
    sys.exit(main())
