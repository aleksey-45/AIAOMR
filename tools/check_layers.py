#!/usr/bin/env python3
"""层间契约与代码健康静态检查（M3 起，接 ctest label=health）。

检查四类问题：
1) 跨层 include：每层只能直接 include 自己的 public/internal 头 + 允许依赖层的 public 头；
   禁止直接 include 其它层 src/ 内部头。
2) measure 输入契约：measure 源码只能读 MeasureCrop 的白名单字段（见
   MEASURE_ALLOWED_FIELDS）。新增读取必须显式登记，否则视为契约外访问。
3) 单文件行数：src/**/*.cpp|hpp 默认 ≤500 行；白名单为空（不允许新增超限文件）。
4) 目录结构：非 tests 目录直接平铺的源文件 ≤MAX_FLAT_SOURCES；禁止只放 1 个源文件且没有
   子目录的“空壳子域”，这类目录应并回父目录。
5) Python 包：python/aiaomr_assess 根目录直接平铺的模块 ≤MAX_FLAT_PY_MODULES；按子域建子包。

用法：python tools/check_layers.py [--verbose]；失败 exit 1，成功 exit 0。
"""
from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SRC = ROOT / "src"
PY_PKG = ROOT / "python" / "aiaomr_assess"
MAX_LINES = 500
# 目录直接平铺源文件上限：超过按子域建子目录，避免目录再次摊大饼。
MAX_FLAT_SOURCES = 15
MAX_FLAT_PY_MODULES = 15

# 层依赖：每个层目录允许直接 include 的层（都是 public 头）。
ALLOWED_LAYER_INCLUDES = {
    "common": {"common"},
    "recognition": {"common", "recognition"},
    "purify": {"common", "recognition", "purify"},
    "skeleton": {"common", "purify", "skeleton"},
    "measure": {"common", "skeleton", "measure"},
    "writers": {"common", "measure", "skeleton", "writers"},
    "cli": {"common", "recognition", "purify", "skeleton", "measure", "writers"},
}

# 行数上限白名单：清理完成后必须为空；不允许新增条目。
LINE_EXEMPTIONS: set[str] = set()

# measure 允许读取的 MeasureCrop 字段（见 include/aiaomr/measure/api.hpp 契约注释）。
# 白名单而非黑名单：新增页面/全局字段读取必须显式登记，否则检查失败。
MEASURE_ALLOWED_FIELDS = frozenset(
    {
        "image",
        "staff_image",
        "tab_image",
        "slide_margin_left",
        "slide_margin_right",
        "rows",
        "staff_local_box",
        "tab_local_box",
        "staff_lines",
        "tab_lines",
        "deg",
        "index",
        "glyph_exclusions",
    }
)
MEASURE_CROP_FIELD_RE = re.compile(
    r"\b(?:crop|measure_crop|surface)\s*\.\s*([A-Za-z_][A-Za-z0-9_]*)"
)

INCLUDE_RE = re.compile(r'^\s*#\s*include\s+"([^"]+)"', re.MULTILINE)
AIAOMR_INCLUDE_RE = re.compile(r'^aiaomr/([a-z_]+)/')


def layer_of(path: Path) -> str | None:
    try:
        rel = path.relative_to(SRC)
    except ValueError:
        return None
    parts = rel.parts
    return parts[0] if len(parts) >= 2 else None


def check_includes(path: Path, layer: str) -> list[str]:
    errors: list[str] = []
    text = path.read_text(encoding="utf-8", errors="replace")
    for raw in INCLUDE_RE.findall(text):
        target = Path(raw)
        parts = target.parts
        if ".." in parts or (len(parts) >= 2 and parts[0] in {"src", "include"}):
            # 跨层/跨目录相对 include：只允许本层内部相对头。
            normalized = (path.parent / target).resolve()
            try:
                normalized.relative_to(ROOT)
            except ValueError:
                errors.append(f"{path}: include 越出仓库：{raw}")
                continue
            other_layer = layer_of(normalized)
            if other_layer is None or other_layer != layer:
                errors.append(f"{path}: 跨层相对 include 其它层内部头：{raw}")
            continue
        match = AIAOMR_INCLUDE_RE.match(raw)
        if match:
            target_layer = match.group(1)
            allowed = ALLOWED_LAYER_INCLUDES.get(layer, {layer})
            if target_layer not in allowed:
                errors.append(f"{path}: include 了非允许层 public 头：{raw}")
    return errors


def check_measure_contract(path: Path) -> list[str]:
    if "tests" in path.parts:
        # 测试可以构造任意输入。
        return []
    text = path.read_text(encoding="utf-8", errors="replace")
    errors: list[str] = []
    for match in MEASURE_CROP_FIELD_RE.finditer(text):
        field = match.group(1)
        if field in MEASURE_ALLOWED_FIELDS:
            continue
        line = text.count("\n", 0, match.start()) + 1
        errors.append(
            f"{path}:{line}: measure 读取了契约外 MeasureCrop 字段 '{field}'"
            "（新增输入必须先登记到 measure/api.hpp 与 MEASURE_ALLOWED_FIELDS）"
        )
    return errors


def check_line_limit(path: Path) -> list[str]:
    rel = path.relative_to(ROOT).as_posix()
    if rel in LINE_EXEMPTIONS:
        return []
    lines = len(path.read_text(encoding="utf-8", errors="replace").splitlines())
    if lines > MAX_LINES:
        return [f"{rel}: {lines} 行 > 上限 {MAX_LINES}（请拆分模块；白名单只放 M2 遗留）"]
    return []


def check_directory_layout() -> list[str]:
    errors: list[str] = []
    for directory in sorted(SRC.rglob("*")):
        if not directory.is_dir():
            continue
        rel = directory.relative_to(ROOT)
        if "tests" in rel.parts:
            continue
        sources = [
            item
            for item in directory.iterdir()
            if item.is_file() and item.suffix in {".cpp", ".hpp"}
        ]
        if len(sources) > MAX_FLAT_SOURCES:
            errors.append(
                f"{rel}: 直接平铺 {len(sources)} 个源文件 > {MAX_FLAT_SOURCES}；"
                "请按子域建子目录"
            )
        subdirs = [item for item in directory.iterdir() if item.is_dir() and item.name != "tests"]
        if len(sources) == 1 and not subdirs:
            errors.append(
                f"{rel}: 只有 1 个源文件且没有子目录；请并回父目录（避免空壳子域）"
            )
    return errors


def check_python_layout() -> list[str]:
    if not PY_PKG.is_dir():
        return []
    modules = sorted(item.name for item in PY_PKG.iterdir() if item.is_file() and item.suffix == ".py")
    if len(modules) > MAX_FLAT_PY_MODULES:
        msg = (
            f"{PY_PKG.relative_to(ROOT)}: 直接平铺 {len(modules)} 个模块 > "
            f"{MAX_FLAT_PY_MODULES}；请按子域建子包"
        )
        return [msg]
    return []


def main(argv: list[str]) -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--verbose", action="store_true")
    args = parser.parse_args(argv)
    errors: list[str] = []
    checked = 0
    errors.extend(check_directory_layout())
    errors.extend(check_python_layout())
    for path in sorted(SRC.rglob("*")):
        if path.suffix not in {".cpp", ".hpp"}:
            continue
        layer = layer_of(path)
        if layer is None:
            continue
        checked += 1
        errors.extend(check_line_limit(path))
        # 测试可以用上游层 public API 构造真实输入（端到端诊断），测的是被测层契约。
        if "tests" not in path.parts:
            errors.extend(check_includes(path, layer))
        if layer == "measure":
            errors.extend(check_measure_contract(path))
    if errors:
        print("层契约/代码健康检查失败：", file=sys.stderr)
        for error in errors:
            print(f"  - {error}", file=sys.stderr)
        return 1
    if args.verbose:
        print(f"ok: {checked} 个源文件，层契约、行数与目录结构均通过")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))

