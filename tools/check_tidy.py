#!/usr/bin/env python3
"""对本轮改动的 .cpp 跑 clang-tidy，只汇总与报告，不阻塞日常提交。

口径（务必与 AGENTS.md §3.7 的“最小集、手工可选”一致）：
- report-only 不等于全过：末行明确 `clean` 或 `NOT CLEAN`，并单列
  `analysis_failed=<N>`（clang-tidy 非 0 / “Error while processing” 的 TU 数）；
  默认模式即使 NOT CLEAN 也 exit 0（只是不阻塞），要硬门用 `--strict`。
- 只检查**本次改动**的 `.cpp`（默认 `git diff --name-only HEAD`，外加未跟踪的新 .cpp），
  不对全仓做 tidy：存量告警是噪声，且全量 tidy 太慢。
- 排除 `third_party/`、`build*/`、`archive/`、`out/`、`.venv/` 下的文件（第三方/生成物/旧 Python 版）。
- 依赖 `build/ninja/compile_commands.json`（`dev-ninja` preset 已开
  `CMAKE_EXPORT_COMPILE_COMMANDS`）；缺失时退出码 2，提示先 `cmake --preset dev-ninja`。
- 每个文件执行 `clang-tidy -p build/ninja <file>`，配置取仓库根 `.clang-tidy`（HeaderFilterRegex
  覆盖 `include/`、`src/`）。统计 `warning:` / `error:` 诊断行数；`note:` 与
  “Suppressed/Skipping” 等汇总行不计入。
- clang-tidy 查找顺序：环境变量 `CLANG_TIDY` → PATH 上的 `clang-tidy` → VS 2022 自带 LLVM
  （`.../VC/Tools/Llvm/x64/bin/clang-tidy.exe`）。
- 已知限制：clang-tidy 需要能找到 MSVC 头文件，普通 PowerShell 下可能报系统头缺失；
  本机建议在 vcvars64 里跑（或已在 Developer PowerShell）。找不到编译命令的文件会被记为
  skipped，不计入 warning/error；它与分析失败 TU 一起计入 NOT CLEAN。

退出码：
- 0：默认模式，只报告；即使有 warning/error/skipped/分析失败 TU 也是 0（本检查非阻塞），
  但末行是 `NOT CLEAN`，不是 PASS。
- 1：`--strict` 且存在 warning/error/skipped/分析失败 TU。
- 2：工具或环境问题（找不到 clang-tidy、缺 compile_commands.json、git 失败、参数错误）。

用法：
    python tools/check_tidy.py                       # 报告 HEAD 起的改动文件
    python tools/check_tidy.py --base HEAD~3         # 报告相对某个基线
    python tools/check_tidy.py --files a.cpp b.cpp   # 只查指定文件（不依赖 git diff）
    python tools/check_tidy.py --strict              # CI/提交前硬门（本仓库默认不接）
"""
from __future__ import annotations

import argparse
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
DEFAULT_BUILD_DIR = "build/ninja"
EXCLUDED_PREFIXES = ("third_party/", "archive/", "out/", ".venv/")
DIAG_RE = re.compile(r"^.+?:\d+:\d+: (warning|error): ")
SKIP_RE = re.compile(r"Compile command not found|Skipping ")
FAILED_RE = re.compile(r"Error while processing|error: unable to handle compilation")


def find_clang_tidy() -> str | None:
    """按 CLANG_TIDY → PATH → VS 2022 LLVM 的顺序找 clang-tidy。"""
    candidate = os.environ.get("CLANG_TIDY")
    if candidate and Path(candidate).is_file():
        return candidate
    found = shutil.which("clang-tidy")
    if found:
        return found
    for base in ("C:/Program Files/Microsoft Visual Studio/2022",
                 "C:/Program Files (x86)/Microsoft Visual Studio/2022"):
        if not Path(base).is_dir():
            continue
        matches = sorted(Path(base).glob("*/VC/Tools/Llvm/x64/bin/clang-tidy.exe"))
        matches.extend(sorted(Path(base).glob("*/VC/Tools/Llvm/bin/clang-tidy.exe")))
        if matches:
            return str(matches[0])
    return None


def is_excluded(relative: str) -> bool:
    normalized = relative.replace("\\", "/")
    if normalized.startswith(EXCLUDED_PREFIXES):
        return True
    first = normalized.split("/", 1)[0]
    return first.startswith("build")


def changed_cpp_files(base: str) -> list[str]:
    """`git diff --name-only <base>` 的改动 .cpp + 未跟踪的新 .cpp，排除第三方/生成物。"""
    commands = [
        ["git", "diff", "--name-only", "--diff-filter=ACMR", base],
        ["git", "ls-files", "--others", "--exclude-standard"],
    ]
    files: list[str] = []
    for command in commands:
        proc = subprocess.run(
            command, cwd=ROOT, capture_output=True, text=True, encoding="utf-8",
            errors="replace", check=False,
        )
        if proc.returncode != 0:
            raise RuntimeError(proc.stderr.strip() or f"{' '.join(command)} failed")
        files.extend(proc.stdout.splitlines())
    selected: list[str] = []
    for relative in files:
        relative = relative.strip()
        if not relative or not relative.endswith(".cpp"):
            continue
        if is_excluded(relative):
            continue
        if not (ROOT / relative).is_file():
            continue
        if relative not in selected:
            selected.append(relative)
    return sorted(selected)


def run_one(clang_tidy: str, build_dir: Path, relative: str) -> dict[str, object]:
    """对单个文件跑 clang-tidy，返回 warning/error 计数与诊断文本。"""
    proc = subprocess.run(
        [clang_tidy, "-p", str(build_dir), str(ROOT / relative)],
        cwd=ROOT, capture_output=True, text=True, encoding="utf-8", errors="replace",
        check=False,
    )
    output = (proc.stdout + proc.stderr).splitlines()
    warnings: list[str] = []
    errors: list[str] = []
    for line in output:
        match = DIAG_RE.match(line)
        if match is None:
            continue
        if match.group(1) == "warning":
            warnings.append(line)
        else:
            errors.append(line)
    skipped = any(SKIP_RE.search(line) for line in output) and not warnings and not errors
    failed = proc.returncode != 0 or any(FAILED_RE.search(line) for line in output)
    return {
        "file": relative,
        "warnings": warnings,
        "errors": errors,
        "skipped": skipped,
        "failed": failed,
        "returncode": proc.returncode,
        "output": output,
    }


def main(argv: list[str]) -> int:
    parser = argparse.ArgumentParser(
        description="对改动 .cpp 跑 clang-tidy（默认只报告，--strict 才 exit 1）")
    parser.add_argument("--base", default="HEAD", help="git diff 基线，默认 HEAD")
    parser.add_argument("--build-dir", default=DEFAULT_BUILD_DIR,
                        help=f"含 compile_commands.json 的构建目录，默认 {DEFAULT_BUILD_DIR}")
    parser.add_argument("--files", nargs="*", default=None,
                        help="显式文件列表（相对仓库根）；给了就不再走 git diff")
    parser.add_argument("--strict", action="store_true",
                        help="有 warning/error/skipped 时 exit 1（默认 exit 0）")
    parser.add_argument("--verbose", action="store_true", help="打印每条诊断")
    args = parser.parse_args(argv)

    clang_tidy = find_clang_tidy()
    if clang_tidy is None:
        print("check_tidy: clang-tidy not found (set CLANG_TIDY or use VS 2022 LLVM)",
              file=sys.stderr)
        return 2
    build_dir = (ROOT / args.build_dir).resolve()
    compile_commands = build_dir / "compile_commands.json"
    if not compile_commands.is_file():
        print(f"check_tidy: {compile_commands} missing; run `cmake --preset dev-ninja` first",
              file=sys.stderr)
        return 2

    if args.files is not None:
        files = sorted({f.replace("\\", "/") for f in args.files})
        missing = [f for f in files if not (ROOT / f).is_file()]
        if missing:
            print(f"check_tidy: files not found: {', '.join(missing)}", file=sys.stderr)
            return 2
    else:
        try:
            files = changed_cpp_files(args.base)
        except RuntimeError as error:
            print(f"check_tidy: {error}", file=sys.stderr)
            return 2

    print(f"check_tidy: clang-tidy = {clang_tidy}")
    print(f"check_tidy: build dir  = {build_dir}")
    print(f"check_tidy: scope      = {len(files)} .cpp "
          f"({'explicit --files' if args.files is not None else f'changed vs {args.base}'})")
    if not files:
        print("check_tidy: no changed .cpp (nothing to do)")
        return 0

    total_warnings = total_errors = total_skipped = 0
    failed_files: list[str] = []
    for relative in files:
        result = run_one(clang_tidy, build_dir, relative)
        warnings = len(result["warnings"])  # type: ignore[arg-type]
        errors = len(result["errors"])  # type: ignore[arg-type]
        diagnostic_lines = [*result["warnings"], *result["errors"]]  # type: ignore[misc]
        total_warnings += warnings
        total_errors += errors
        if result["skipped"]:
            total_skipped += 1
        status = (
            "error" if (errors or result["failed"])
            else ("warn" if warnings else ("skip" if result["skipped"] else "clean"))
        )
        print(f"check_tidy: {relative}: {warnings} warning(s), {errors} error(s) [{status}]")
        if args.verbose:
            for line in diagnostic_lines:
                print(f"  {line}")
        if result["failed"]:
            failed_files.append(relative)
            if not errors:
                print(f"  clang-tidy exited {result['returncode']} (analysis failed)",
                      file=sys.stderr)

    analysis_failed = len(failed_files)
    detail = (
        f"warnings={total_warnings} errors={total_errors} "
        f"skipped={total_skipped} analysis_failed={analysis_failed}"
    )
    print(f"check_tidy: total {detail}")
    problems = total_warnings + total_errors + total_skipped + analysis_failed
    if args.strict and problems:
        print(f"check_tidy: FAIL (--strict; {detail})", file=sys.stderr)
        return 1
    if problems:
        print(
            f"check_tidy: NOT CLEAN (report only, exit 0; {detail}; "
            "not all TUs passed; use --strict to fail)"
        )
    else:
        print("check_tidy: clean (report only; no warnings/errors/skipped/analysis failures)")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
