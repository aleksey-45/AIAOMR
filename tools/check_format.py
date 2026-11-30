#!/usr/bin/env python3
"""对“本次改动行”做 clang-format 检查，不对存量文件做全量格式化。

用法：python tools/check_format.py [--base HEAD] [--verbose]
退出码：0 合规；1 有格式差异；2 工具缺失/参数错误。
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
SUFFIXES = (".cpp", ".hpp")
HUNK_RE = re.compile(r"^@@ -\d+(?:,\d+)? \+(\d+)(?:,(\d+))? @@")
FILE_RE = re.compile(r"^\+\+\+ b/(.+)$")


def find_clang_format() -> str | None:
    candidate = os.environ.get("CLANG_FORMAT")
    if candidate and Path(candidate).is_file():
        return candidate
    found = shutil.which("clang-format")
    if found:
        return found
    patterns = [
        r"C:/Program Files/Microsoft Visual Studio/2022/*/VC/Tools/Llvm/x64/bin/clang-format.exe",
        r"C:/Program Files/Microsoft Visual Studio/2022/*/VC/Tools/Llvm/bin/clang-format.exe",
    ]
    for pattern in patterns:
        matches = sorted(Path("C:/Program Files/Microsoft Visual Studio/2022").glob(
            pattern.split("2022/", 1)[1]))
        if matches:
            return str(matches[0])
    return None


def changed_ranges(base: str) -> dict[str, list[tuple[int, int]]]:
    proc = subprocess.run(
        ["git", "diff", "--unified=0", "--no-color", base, "--", "*.cpp", "*.hpp"],
        cwd=ROOT, capture_output=True, text=True, encoding="utf-8", errors="replace",
        check=False,
    )
    if proc.returncode != 0:
        raise RuntimeError(proc.stderr.strip() or "git diff failed")
    ranges: dict[str, list[tuple[int, int]]] = {}
    current: str | None = None
    for line in proc.stdout.splitlines():
        match = FILE_RE.match(line)
        if match:
            current = match.group(1)
            ranges.setdefault(current, [])
            continue
        hunk = HUNK_RE.match(line)
        if hunk and current is not None:
            start = int(hunk.group(1))
            count = int(hunk.group(2) or "1")
            if count > 0:
                ranges[current].append((start, start + count - 1))
    return {path: spans for path, spans in ranges.items() if spans}


def main(argv: list[str]) -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--base", default="HEAD")
    parser.add_argument("--verbose", action="store_true")
    args = parser.parse_args(argv)

    clang_format = find_clang_format()
    if clang_format is None:
        print("check_format: clang-format not found (set CLANG_FORMAT)", file=sys.stderr)
        return 2
    try:
        ranges = changed_ranges(args.base)
    except RuntimeError as error:
        print(f"check_format: {error}", file=sys.stderr)
        return 2
    if not ranges:
        print("check_format: no changed lines")
        return 0

    failures = 0
    for relative, spans in sorted(ranges.items()):
        path = ROOT / relative
        if not path.is_file() or path.suffix not in SUFFIXES:
            continue
        line_args = [f"--lines={start}:{end}" for start, end in spans]
        formatted = subprocess.run(
            [clang_format, "--style=file", *line_args, str(path)],
            capture_output=True, text=True, encoding="utf-8", errors="replace", check=False,
        )
        if formatted.returncode != 0:
            print(f"check_format: {relative}: clang-format failed", file=sys.stderr)
            failures += 1
            continue
        original = path.read_text(encoding="utf-8", errors="replace")
        if formatted.stdout != original:
            failures += 1
            print(f"{relative}: changed lines are not clang-format clean")
            if args.verbose:
                for index, (before, after) in enumerate(
                        zip(original.splitlines(), formatted.stdout.splitlines()), start=1):
                    if before != after:
                        print(f"  L{index}-: {before}")
                        print(f"  L{index}+: {after}")
                        break
        elif args.verbose:
            print(f"{relative}: ok ({len(spans)} hunk(s))")
    return 0 if failures == 0 else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
