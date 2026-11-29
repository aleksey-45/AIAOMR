#!/usr/bin/env python3
"""校验 spec 里的“阈值/键”数字与代码/配置一致；不运行流水线。

单一真相：
- 阈值个数 = `SkeletonThresholds` 各组成员字段总数；
- 配置项 options 个数 = `SkeletonOptions` 里由 `configs/skeleton.toml` 映射的标量字段
  （运行期专用字段如 `keep_crop_sub_images` 不对应 TOML 键，不算配置项）；
- 键数 = `configs/skeleton.toml` 显式键数（含 `[skeleton.<module>]` 嵌套子段）。
三者都必须等于 `docs/spec/skeleton_spec.md` §4 写死的数字（数字由本脚本守护，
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

FIELD_RE = re.compile(r"^\s{8}(?:bool|int|double)\s+\w+\s*\{")
GROUP_RE = re.compile(r"^    struct (\w+) \{")
OPTION_RE = re.compile(r"^    (?:bool|int|double)\s+(\w+)\s*\{")

# 运行期选项：由调用方（CLI/测试）直接设置，不走 configs/skeleton.toml，因此不占配置键。
RUNTIME_ONLY_OPTIONS = frozenset({"keep_crop_sub_images", "systems_from_purify",
                                      "polish_system_lines", "system_sort_printed"})


def count_threshold_fields() -> tuple[int, int]:
    """返回 (阈值字段数, 阈值组数)；只统计 SkeletonThresholds 内部各组。"""
    lines = API_HEADER.read_text(encoding="utf-8").splitlines()
    try:
        start = lines.index("struct SkeletonThresholds {")
    except ValueError:
        raise SystemExit(f"找不到 SkeletonThresholds: {API_HEADER}")
    fields = 0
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
        if in_group and FIELD_RE.match(line):
            fields += 1
    return fields, groups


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
    match = re.search(r"(\d+) 个阈值", text)
    if not match:
        raise SystemExit("spec 缺少“N 个阈值”")
    found["thresholds"] = int(match.group(1))
    match = re.search(r"(\d+) 键 = (\d+) (?:配置 )?options \+ (\d+) 阈值", text)
    if not match:
        raise SystemExit("spec 缺少“N 键 = M options + K 阈值”")
    found["keys"] = int(match.group(1))
    found["options"] = int(match.group(2))
    found["thresholds_in_keys"] = int(match.group(3))
    return found


def main() -> int:
    thresholds, groups = count_threshold_fields()
    config_options, runtime_only = count_option_fields()
    key_names = config_key_names()
    spec = spec_numbers()

    checks: list[tuple[str, int, int]] = [
        ("阈值字段 = spec", thresholds, spec["thresholds"]),
        ("config 键 = spec", len(key_names), spec["keys"]),
        ("配置项 options = spec", len(config_options), spec["options"]),
        (
            "spec 分解（options+阈值）= 键",
            spec["options"] + spec["thresholds"],
            spec["keys"],
        ),
        (
            "spec 分解阈值 = 阈值字段",
            spec["thresholds_in_keys"],
            spec["thresholds"],
        ),
        (
            "config 键 = 配置项+阈值",
            len(key_names),
            len(config_options) + thresholds,
        ),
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
    if failed:
        print("spec 数字与代码/配置不一致；请同步 docs/spec/skeleton_spec.md §4。")
        return 1
    print("PASS: spec 阈值/键/配置项数字与代码、配置一致")
    return 0


if __name__ == "__main__":
    sys.exit(main())
