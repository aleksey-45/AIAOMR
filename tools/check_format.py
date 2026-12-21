#!/usr/bin/env python3
"""对“本次改动行”做 clang-format 检查，不对存量文件做全量格式化。

范围：`git diff --unified=0 <base>` 的改动行 + 未跟踪的新 `.cpp`/`.hpp` 整文件
（`git ls-files --others --exclude-standard`，`.gitignore` 里的 build/.venv 等天然排除）。
未跟踪新文件不检查会让“新文件永远绿”，所以按整文件查。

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
EXCLUDED_PREFIXES = ("third_party/", "archive/", "out/", ".venv/")


def find_clang_format() -> str | None:
    candidate = os.environ.get("CLANG_FORMAT")
    if candidate and Path(candidate).is_file():
        return candidate
    found = shutil.which("clang-format")
    if found:
        return found
    # Visual Studio 的 Community/Professional/Enterprise 在 Program Files，Build Tools 常在
    # Program Files (x86)；两种安装位置都要找（与 tools/check_tidy.py 的发现顺序一致）。
    for base in (
        "C:/Program Files/Microsoft Visual Studio/2022",
        "C:/Program Files (x86)/Microsoft Visual Studio/2022",
    ):
        if not Path(base).is_dir():
            continue
        matches = sorted(Path(base).glob("*/VC/Tools/Llvm/x64/bin/clang-format.exe"))
        matches.extend(sorted(Path(base).glob("*/VC/Tools/Llvm/bin/clang-format.exe")))
        if matches:
            return str(matches[0])
    return None


def _git(args: list[str], root: Path) -> str:
    proc = subprocess.run(
        ["git", *args], cwd=root, capture_output=True, text=True, encoding="utf-8",
        errors="replace", check=False,
    )
    if proc.returncode != 0:
        raise RuntimeError(proc.stderr.strip() or f"git {' '.join(args)} failed")
    return proc.stdout


def is_excluded(relative: str) -> bool:
    normalized = relative.replace("\\", "/")
    if normalized.startswith(EXCLUDED_PREFIXES):
        return True
    return normalized.split("/", 1)[0].startswith("build")


def untracked_ranges(root: Path = ROOT) -> dict[str, list[tuple[int, int]]]:
    """未跟踪的新 `.cpp`/`.hpp`（未忽略）按整文件检查；build/.venv 等不纳入。"""
    stdout = _git(
        ["ls-files", "--others", "--exclude-standard", "--", "*.cpp", "*.hpp"], root
    )
    ranges: dict[str, list[tuple[int, int]]] = {}
    for relative in stdout.splitlines():
        relative = relative.strip()
        if not relative or is_excluded(relative):
            continue
        path = root / relative
        if not path.is_file() or path.suffix not in SUFFIXES:
            continue
        lines = len(path.read_text(encoding="utf-8", errors="replace").splitlines())
        if lines:
            ranges[relative] = [(1, lines)]
    return ranges


def changed_ranges(
    base: str, root: Path = ROOT, include_untracked: bool = True
) -> dict[str, list[tuple[int, int]]]:
    stdout = _git(
        ["diff", "--unified=0", "--no-color", base, "--", "*.cpp", "*.hpp"], root
    )
    ranges: dict[str, list[tuple[int, int]]] = {}
    current: str | None = None
    for line in stdout.splitlines():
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
    changed = {path: spans for path, spans in ranges.items() if spans}
    if include_untracked:
        changed.update(untracked_ranges(root))
    return changed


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
        print("check_format: no changed or untracked .cpp/.hpp")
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
            print(f"{relative}: changed/untracked lines are not clang-format clean")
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
