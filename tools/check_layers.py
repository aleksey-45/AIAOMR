#!/usr/bin/env python3
"""层间契约与代码健康静态检查（M3 起，接 ctest label=health）。

检查三类问题：
1) 跨层 include：每层只能直接 include 自己的 public/internal 头 + 允许依赖层的 public 头；
   禁止直接 include 其它层 src/ 内部头。
2) measure 输入契约：measure 源码不得读 MeasureCrop 的页面/全局字段
   （box/page/system/printed/multi_rest_count/header_clipped），只允许
   image/staff_lines/tab_lines/deg/index。
3) 单文件行数：src/**/*.cpp|hpp 默认 ≤500 行；M2 遗留超限文件在 EXEMPTIONS 里，
   清理后必须从白名单删除（新增超限文件即失败）。

用法：python tools/check_layers.py [--verbose]；失败 exit 1，成功 exit 0。
"""
from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SRC = ROOT / "src"
MAX_LINES = 500

# 层依赖：每个层目录允许直接 include 的层（都是 public 头）。
ALLOWED_LAYER_INCLUDES = {
    "common": {"common"},
    "recognition": {"common", "recognition"},
    "purify": {"common", "recognition", "purify"},
    "skeleton": {"common", "purify", "skeleton"},
    "measure": {"common", "skeleton", "measure"},
    "writers": {"common", "measure", "writers"},
    "cli": {"common", "recognition", "purify", "skeleton", "measure", "writers"},
}

# M2 遗留超限文件：拆分完成后从这里删除；不允许新增条目。
LINE_EXEMPTIONS = {
    "src/skeleton/review.cpp",
    "src/skeleton/system/printed_chain.cpp",
    "src/skeleton/system/marks.cpp",
    "src/skeleton/api.cpp",          # M2 编排 + 序列化，M3h 拆分
    "src/purify/stitch/system.cpp",  # M2 系统带拼接，M3h 拆分
}

# measure 不得访问的 MeasureCrop 字段（见 include/aiaomr/measure/api.hpp 契约注释）。
MEASURE_FORBIDDEN_FIELDS = (
    "box",
    "page",
    "system",
    "printed",
    "multi_rest_count",
    "header_clipped",
)
MEASURE_FORBIDDEN_RE = re.compile(
    r"\b(?:crop|measure_crop|m|surface)\s*\.\s*(" + "|".join(MEASURE_FORBIDDEN_FIELDS) + r")\b"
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
                rel = normalized.relative_to(ROOT)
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
    if "tests" in path.parts or "internal" in path.parts:
        # 测试可以构造字段；internal 只做几何/栅格，也不应读页面语义，但测试不强制。
        return []
    text = path.read_text(encoding="utf-8", errors="replace")
    errors: list[str] = []
    for match in MEASURE_FORBIDDEN_RE.finditer(text):
        line = text.count("\n", 0, match.start()) + 1
        errors.append(
            f"{path}:{line}: measure 读取了 MeasureCrop 页面/全局字段 "
            f"'{match.group(1)}'（输入契约只允许 image/staff_lines/tab_lines/deg/index）"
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


def main(argv: list[str]) -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--verbose", action="store_true")
    args = parser.parse_args(argv)
    errors: list[str] = []
    checked = 0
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
        print(f"ok: {checked} 个源文件，层契约与行数均通过")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
