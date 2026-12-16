"""比较与输出：逐键三方比较与汇聚统计。"""

from __future__ import annotations

import math
from dataclasses import dataclass

from . import ROOT
from .api_parser import resolve_api_default
from .mapping import api_header_for, extract_mapping
from .registry import ConfigCheck, MappingSource
from .spec_parser import SpecValue, collect_spec_defaults
from .toml_reader import flatten_toml, load_toml

# ---------------------------------------------------------------------------
# 比较与输出
# ---------------------------------------------------------------------------


def values_equal(left: object, right: object) -> bool:
    if isinstance(left, bool) or isinstance(right, bool):
        return isinstance(left, bool) and isinstance(right, bool) and left == right
    if isinstance(left, (int, float)) and isinstance(right, (int, float)):
        return math.isclose(float(left), float(right), rel_tol=1e-12, abs_tol=1e-12)
    return type(left) is type(right) and left == right


def format_value(value: object) -> str:
    if isinstance(value, bool):
        return "true" if value else "false"
    if isinstance(value, float):
        return f"{value:.1f}" if value.is_integer() else str(value)
    if isinstance(value, int):
        return str(value)
    if isinstance(value, str):
        return f'"{value}"'
    return repr(value)


def format_spec(values: list[SpecValue]) -> str:
    if not values:
        return "<无>"
    groups: dict[tuple[str, str], list[str]] = {}
    for item in values:
        signature = (type(item.value).__name__, format_value(item.value))
        groups.setdefault(signature, []).append(item.source)
    parts = [
        f"{signature[1]}({', '.join(sorted(sources))})"
        for signature, sources in groups.items()
    ]
    return " | ".join(parts)


@dataclass
class Stats:
    checked: int = 0
    ok: int = 0
    drift: int = 0
    skipped: int = 0
    spec_covered: int = 0
    uncovered: int = 0  # 非 skip 键在 spec 里没有默认值（覆盖缺口，按失败处理）


def audit_config(check: ConfigCheck, quiet: bool) -> tuple[Stats, list[str]]:
    """返回 (统计, 失败行列表)；漂移/覆盖缺口行同时打印。

    失败行包含 MISMATCH（api/toml/spec 漂移、孤儿键）与 UNCOVERED（非显式 skip 的键在 spec
    里没有默认值）。只有 registry 里显式登记过 skip（skip_keys 或 config.cpp 映射 override）
    的键才允许没有 spec 默认值。
    """
    stats = Stats()
    drift_lines: list[str] = []
    uncovered_items: list[tuple[tuple[str, ...], str, object]] = []
    config_path = ROOT / "configs" / check.name
    if not config_path.is_file():
        raise RuntimeError(f"config 不存在: configs/{check.name}")
    if not check.sections and not check.skip_keys:
        raise RuntimeError(f"configs/{check.name} 未在 CONFIGS 注册映射来源")
    table, _ = load_toml(config_path)
    spec_defaults = collect_spec_defaults(check)
    mapping_cache: dict[str, dict[str, tuple | None]] = {}

    def mapping_for(
        section: tuple[str, ...], key: str
    ) -> tuple[MappingSource | None, tuple | None]:
        for source in sorted(check.sections, key=lambda item: -len(item.section)):
            if section[: len(source.section)] != source.section:
                continue
            if source.path not in mapping_cache:
                mapping_cache[source.path] = extract_mapping(source)
            mapping = mapping_cache[source.path]
            if key in mapping:
                return source, mapping[key]
        return None, None

    for section, key, toml_value in flatten_toml(table):
        stats.checked += 1
        skip_reason = check.skip_keys.get(key)
        if skip_reason is not None:
            print(f"skip {check.name} {key}={format_value(toml_value)} ({skip_reason})")
            stats.skipped += 1
            continue
        spec_values = spec_defaults.get(key, [])
        if spec_values:
            stats.spec_covered += 1
        source, target = mapping_for(section, key)
        if source is None or target is None:
            if not spec_values:
                stats.uncovered += 1
                uncovered_items.append((section, key, toml_value))
            line = (
                f"MISMATCH {check.name}:{key}: api=<无解析映射（config.cpp 未读该键，孤儿键）> "
                f"toml={format_value(toml_value)} spec={format_spec(spec_defaults.get(key, []))}"
            )
            drift_lines.append(line)
            print(line)
            stats.drift += 1
            continue
        if target[0] == "skip":
            print(f"skip {check.name} {key}={format_value(toml_value)} ({target[1]})")
            stats.skipped += 1
            continue
        _, root_var, path = target
        struct_name = source.roots.get(root_var)
        if struct_name is None:
            raise RuntimeError(f"{source.path}: 未注册根变量 {root_var} 的 struct 名")
        header = api_header_for(source)
        found, api_value, api_reason = resolve_api_default(header, struct_name, path)
        if not found:
            if not spec_values:
                stats.uncovered += 1
                uncovered_items.append((section, key, toml_value))
            line = (
                f"MISMATCH {check.name}:{key}: api=<{api_reason}> "
                f"toml={format_value(toml_value)} spec={format_spec(spec_defaults.get(key, []))}"
            )
            drift_lines.append(line)
            print(line)
            stats.drift += 1
            continue
        if not spec_values:
            stats.uncovered += 1
            uncovered_items.append((section, key, toml_value))
        problems: list[str] = []
        if not values_equal(toml_value, api_value):
            problems.append("toml!=api")
        for item in spec_values:
            if not values_equal(api_value, item.value):
                problems.append("spec!=api")
                break
        if problems:
            line = (
                f"MISMATCH {check.name}:{key}: api={format_value(api_value)} "
                f"toml={format_value(toml_value)} spec={format_spec(spec_values)}"
            )
            drift_lines.append(line)
            print(line)
            stats.drift += 1
        else:
            stats.ok += 1
            if not quiet:
                print(f"ok {check.name} {key}={format_value(toml_value)}")
    for _section, key, toml_value in uncovered_items:
        line = (
            f"UNCOVERED {check.name}:{key}: toml={format_value(toml_value)} "
            "spec=<缺默认值表> (请在 docs/spec 补默认值表；确属无结构体默认值的键须在 "
            "registry 的 skip_keys/映射 override 显式登记)"
        )
        drift_lines.append(line)
        print(line)
    return stats, drift_lines
