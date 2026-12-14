#!/usr/bin/env python3
"""CLI 回归矩阵：固定参数组合跑 aiaomr run，保存/对比退出码与 JSON 事件。

用法：
  python tools/assessment/run_cli_matrix.py --save build/tmp/cli_baseline.json
  python tools/assessment/run_cli_matrix.py --compare build/tmp/cli_baseline.json
  python tools/assessment/run_cli_matrix.py --exe build/ninja/src/cli/aiaomr.exe --save ...

默认跑 `--exe` 指定的二进制（缺省取 python/aiaomr_assess/core/exe.py 解析的当前构建产物，
Ninja preset 优先，避免误跑旧 CMake Release），输出与 review
都落在 build/tmp/cli_matrix 下，不创建 out/；每条命令先打印到 stderr 便于核对实际 argv。

只依赖标准库 + 仓库内 aiaomr_assess（仅用于默认 exe 解析）；默认用
assessment/P/old_man_and_sea（单页，离线、无 AI）。

比对口径：耗时字段（duration_ms/timings_ms/review_render_ms/measure_cell_ms 等任意
`*_ms` 或键名含 duration/elapsed/timing/latency 的字段）与绝对路径（输入/输出/临时
目录随机器和运行变化）在 save 与 compare 两侧都归一化后再比；退出码与其余稳定事件
字段原样比较，真实差异会按 JSON 路径打印（含旧版 baseline 的落盘归一化）。
"""
from __future__ import annotations

import argparse
import json
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "python"))

from aiaomr_assess.core.exe import default_exe

EXE = default_exe()
UNIT = ROOT / "assessment" / "P" / "old_man_and_sea"
OUT = ROOT / "build" / "tmp" / "cli_matrix"
REVIEW = OUT / "review"

# 键名命中即剔除：耗时/耗时明细不是行为契约，逐次运行必然变化。
VOLATILE_KEY = re.compile(r"duration|elapsed|timing|latency|_ms$", re.IGNORECASE)
# 字符串值命中即归一化：绝对路径（Windows 盘符/UNC 或 POSIX 根）随机器、工作目录变化。
ABS_PATH = re.compile(r"^(?:[A-Za-z]:[\\/]|\\\\|/)")

_MAX_DIFFS = 12


def _normalize(value: object) -> object:
    """递归返回剔除易变字段后的副本；不修改入参。"""
    if isinstance(value, dict):
        return {
            key: _normalize(item)
            for key, item in value.items()
            if not VOLATILE_KEY.search(key)
        }
    if isinstance(value, list):
        return [_normalize(item) for item in value]
    if isinstance(value, str):
        if value == "<input>":
            return value
        if ABS_PATH.match(value):
            return "<abs>"
    return value


def normalize_event(event: dict) -> dict:
    normalized = _normalize(event)
    # 输入路径统一成占位符（与旧版 baseline 的写法保持一致，便于跨版本对比）。
    data = normalized.get("data")
    if isinstance(data, dict) and "input" in data:
        data["input"] = "<input>"
    return normalized


def normalize_case(case: dict) -> dict:
    events = case.get("events", [])
    return {**case, "events": [normalize_event(e) for e in events]}


def _join(path: str, key: object) -> str:
    if isinstance(key, str) and key.isidentifier():
        return f"{path}.{key}"
    return f"{path}[{key!r}]"


def diff_values(expected: object, actual: object, path: str, out: list[str]) -> None:
    """把 expected(baseline) 与 actual(current) 的差异按 JSON 路径追加到 out。"""
    if len(out) >= _MAX_DIFFS:
        return
    if type(expected) is not type(actual):
        out.append(f"{path}: {expected!r} -> {actual!r} (type changed)")
    elif isinstance(expected, dict) and isinstance(actual, dict):
        for key in sorted(set(expected) | set(actual)):
            if key not in expected:
                out.append(f"{_join(path, key)}: only in current: {actual[key]!r}")
            elif key not in actual:
                out.append(f"{_join(path, key)}: missing in current (baseline {expected[key]!r})")
            else:
                diff_values(expected[key], actual[key], _join(path, key), out)
    elif isinstance(expected, list) and isinstance(actual, list):
        if len(expected) != len(actual):
            out.append(f"{path}: length {len(expected)} -> {len(actual)}")
        for index in range(min(len(expected), len(actual))):
            diff_values(expected[index], actual[index], f"{path}[{index}]", out)
    elif expected != actual:
        out.append(f"{path}: {expected!r} -> {actual!r}")


def cases(exe: Path) -> list[tuple[str, list[str]]]:
    base = [str(exe), "run", "--input", str(UNIT / "images"),
            "--out", str(OUT / "unit"), "--song", "old_man_and_sea",
            "--class", "P", "--provider", "stub",
            "--stub-path", str(ROOT / "tools" / "assessment" / "fixtures" / "stub" / "P"),
            "--json"]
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


def compare(baseline_path: Path, results: list[dict]) -> int:
    try:
        baseline = json.loads(baseline_path.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError) as exc:
        print(f"bad baseline {baseline_path}: {exc}", file=sys.stderr)
        return 2
    # 旧版 baseline 也可能带耗时字段，载入时同样归一化，避免拿历史文件误报。
    base_cases = {
        case["name"]: normalize_case(case) for case in baseline.get("cases", [])
    }
    report: list[str] = []
    differing_cases = 0
    for case in results:
        base = base_cases.get(case["name"])
        if base is None:
            differing_cases += 1
            report.append(f"{case['name']}: new case")
            continue
        problems: list[str] = []
        if case["exit_code"] != base["exit_code"]:
            problems.append(f"exit {base['exit_code']} -> {case['exit_code']}")
        diffs: list[str] = []
        diff_values(base["events"], case["events"], "events", diffs)
        if diffs:
            problems.append(f"events changed ({len(diffs)} diff(s))")
            problems.extend(f"  {diff}" for diff in diffs)
        if problems:
            differing_cases += 1
            report.append(f"{case['name']}:")
            report.extend(f"  {problem}" for problem in problems)
    for name in sorted(set(base_cases) - {case["name"] for case in results}):
        differing_cases += 1
        report.append(f"missing case: {name}")
    if report:
        print(f"DIFF: {differing_cases} case(s) differ", file=sys.stderr)
        for line in report:
            print(line, file=sys.stderr)
        return 1
    print(f"OK: {len(results)} CLI cases match")
    return 0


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
        return compare(Path(args.compare), results)
    return 0


if __name__ == "__main__":
    sys.exit(main())
