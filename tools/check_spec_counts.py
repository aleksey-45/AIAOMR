#!/usr/bin/env python3
"""校验 spec 里的“阈值/键”数字与代码/配置一致；不运行流水线。

单一真相：
- 阈值组数 = `SkeletonThresholds` 的成员 struct 数；
- 配置项 options 个数 = `SkeletonOptions` 里由 `configs/skeleton.toml` 映射的标量字段
  （运行期专用字段如 `keep_crop_sub_images` 不对应 TOML 键，不算配置项）；
- 键数 = `configs/skeleton.toml` 显式键数（含 `[skeleton.<module>]` 嵌套子段）。
三者都必须与 `docs/spec/skeleton_spec.md` §4 写死的数字一致（数字由本脚本守护，
避免靠人工维护继续漂）。
"""
from __future__ import annotations

import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
API_HEADER = ROOT / "include" / "aiaomr" / "skeleton" / "api.hpp"
CONFIG = ROOT / "configs" / "skeleton.toml"
SPEC = ROOT / "docs" / "spec" / "skeleton_spec.md"

FIELD_RE = re.compile(r"^\s{8}(?:bool|int|double)\s+(\w+)\s*\{")
GROUP_RE = re.compile(r"^    struct (\w+) \{")
OPTION_RE = re.compile(r"^    (?:bool|int|double)\s+(\w+)\s*\{")

# 运行期选项：由调用方（CLI/测试）直接设置，不走 configs/skeleton.toml，因此不占配置键。
RUNTIME_ONLY_OPTIONS = frozenset({"keep_crop_sub_images", "polish_system_lines",
                                  "string_count_hint",
                                      "system_sort_printed"})


def count_threshold_fields() -> tuple[list[str], int]:
    """返回 (阈值字段名, 阈值组数)；只统计 SkeletonThresholds 内部各组。"""
    lines = API_HEADER.read_text(encoding="utf-8").splitlines()
    try:
        start = lines.index("struct SkeletonThresholds {")
    except ValueError:
        raise SystemExit(f"找不到 SkeletonThresholds: {API_HEADER}")
    names: list[str] = []
    groups = 0
    in_group = False
    for line in lines[start + 1:]:
        if line == "};":
            break
        if GROUP_RE.match(line):
            groups += 1
            in_group = True
            continue
        if in_group and line.startswith("    }"):
            in_group = False
            continue
        if in_group:
            match = FIELD_RE.match(line)
            if match:
                names.append(match.group(1))
    return names, groups


def count_option_fields() -> tuple[list[str], list[str]]:
    """返回 (配置项字段名, 运行期专用字段名)；只统计 SkeletonOptions 的标量 option 字段。"""
    lines = API_HEADER.read_text(encoding="utf-8").splitlines()
    try:
        start = lines.index("struct SkeletonOptions {")
    except ValueError:
        raise SystemExit(f"找不到 SkeletonOptions: {API_HEADER}")
    config_options: list[str] = []
    runtime_only: list[str] = []
    for line in lines[start + 1:]:
        if line == "};":
            break
        match = OPTION_RE.match(line)
        if not match:
            continue
        name = match.group(1)
        if name in RUNTIME_ONLY_OPTIONS:
            runtime_only.append(name)
        else:
            config_options.append(name)
    return config_options, runtime_only


def config_key_names() -> list[str]:
    """configs/skeleton.toml 的显式键名（含嵌套段里的键；段头不算键）。"""
    names: list[str] = []
    for line in CONFIG.read_text(encoding="utf-8").splitlines():
        stripped = line.strip()
        if not stripped or stripped.startswith(("#", "[")):
            continue
        if "=" in stripped:
            names.append(stripped.split("=", 1)[0].strip())
    return names


def spec_numbers() -> dict[str, int]:
    text = SPEC.read_text(encoding="utf-8")
    found: dict[str, int] = {}
    match = re.search(r"(\d+) 组阈值", text)
    if not match:
        raise SystemExit("spec 缺少“N 组阈值”")
    found["groups"] = int(match.group(1))
    match = re.search(r"配置面只保留 (\d+) 键", text)
    if not match:
        raise SystemExit("spec 缺少“配置面只保留 N 键”")
    found["keys"] = int(match.group(1))
    return found


def main() -> int:
    threshold_names, groups = count_threshold_fields()
    thresholds = len(threshold_names)
    config_options, runtime_only = count_option_fields()
    key_names = config_key_names()
    spec = spec_numbers()

    checks: list[tuple[str, int, int]] = [
        ("阈值组 = spec", groups, spec["groups"]),
        ("config 键 = spec", len(key_names), spec["keys"]),
    ]
    failed = False
    print(
        f"thresholds={thresholds} groups={groups} "
        f"config_options={len(config_options)} runtime_only={len(runtime_only)} "
        f"keys={len(key_names)}"
    )
    for name, actual, expected in checks:
        status = "ok" if actual == expected else "FAIL"
        failed = failed or actual != expected
        print(f"{status:4} {name}: {actual} vs {expected}")
    # 配置项必须真的能在 toml 里找到键；运行期专用字段必须不在 toml 里。
    for name in config_options:
        if name not in key_names:
            print(f"FAIL 配置项缺 toml 键: {name}")
            failed = True
    for name in runtime_only:
        if name in key_names:
            print(f"FAIL 运行期专用字段不应有 toml 键: {name}")
            failed = True
    # 每个 TOML 键都必须有消费者：配置项或阈值字段；否则是“改了不生效”的孤儿键。
    valid_keys = set(config_options) | set(threshold_names)
    for name in key_names:
        if name not in valid_keys:
            print(f"FAIL toml 键没有对应字段/阈值: {name}")
            failed = True
    if failed:
        print("spec 数字与代码/配置不一致；请同步 docs/spec/skeleton_spec.md §4。")
        return 1
    print("PASS: spec 阈值/键/配置项数字与代码、配置一致")
    return 0


if __name__ == "__main__":
    sys.exit(main())
