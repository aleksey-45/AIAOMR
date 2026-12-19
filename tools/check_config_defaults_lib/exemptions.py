"""不进 TOML 的层内阈值结构：显式豁免清单（D6）。

按 docs/plan/20261214_architecture_algorithm_plan.md §8 D6 的折中口径：运行面/类画像进 configs，
算法阈值保留 `api.hpp` 结构体默认值并由 C4 calibration registry 校验 provenance。
`check_config_defaults.py` 在此显式登记“不是 configs/*.toml 键”的阈值结构，并校验结构名与
标量默认值数量；结构缺失/字段数漂移都会让检查失败，避免豁免变成静默漏检。

唯一例外是 `RestThresholds::types`：loader 支持可选 `[measure.rests.types.<kind>]` 覆盖，
但 `configs/measure.toml` 不写默认键（7 类 × 12 字段），默认值来自 `RestTypeSpec`。
"""

from __future__ import annotations

from dataclasses import dataclass
from pathlib import Path

from . import ROOT
from .api_parser import ApiStruct, parse_api_header


@dataclass(frozen=True)
class InternalExemption:
    label: str
    header: str  # api.hpp 相对路径（正斜杠）
    structs: tuple[str, ...]  # api_parser 解析出的 struct 名（嵌套 struct 用裸名）
    multiplier: int  # 同一结构在多处重复使用时的份数（types 为 7 类）
    fields: int  # 期望的标量默认值总数（递归统计 × multiplier）
    reason: str
    spec: str  # 文档说明所在 spec（相对路径，校验存在）


INTERNAL_EXEMPTIONS: tuple[InternalExemption, ...] = (
    InternalExemption(
        label="skeleton::SkeletonThresholds::header",
        header="include/aiaomr/skeleton/api.hpp",
        structs=("Header",),
        multiplier=1,
        fields=28,
        reason="D6：谱号/调号/拍号与 header 链路阈值保留 api.hpp 默认常量，不扩 TOML；C4 registry 已登记",
        spec="docs/spec/skeleton_spec.md",
    ),
    InternalExemption(
        label="skeleton::SkeletonThresholds::marks",
        header="include/aiaomr/skeleton/api.hpp",
        structs=("Marks",),
        multiplier=1,
        fields=33,
        reason="D6：小节线/反复/ending/导航判据保留 api.hpp 默认常量，不扩 TOML；C4 registry 已登记",
        spec="docs/spec/skeleton_spec.md",
    ),
    InternalExemption(
        label="skeleton::SkeletonThresholds::printed",
        header="include/aiaomr/skeleton/api.hpp",
        structs=("Printed",),
        multiplier=1,
        fields=17,
        reason="D6：印刷小节号链的几何/模板阈值保留 api.hpp 默认常量，不扩 TOML；C4 registry 已登记",
        spec="docs/spec/skeleton_spec.md",
    ),
    InternalExemption(
        label="skeleton::SkeletonThresholds::count",
        header="include/aiaomr/skeleton/api.hpp",
        structs=("Count",),
        multiplier=1,
        fields=14,
        reason="D6：多小节休止计数大字的几何/模板阈值保留 api.hpp 默认常量，不扩 TOML；C4 registry 已登记",
        spec="docs/spec/skeleton_spec.md",
    ),
    InternalExemption(
        label="measure::StaffSymbolOptions",
        header="include/aiaomr/measure/api.hpp",
        structs=("StaffSymbolOptions",),
        multiplier=1,
        fields=108,
        reason="8 组 108 个符头/符干/梁/尾/滑线/连音弧/临时记号/附点阈值；read_staff_cells 默认参数（api.hpp = {}），无 TOML loader；按 D6 留结构默认值，整组接入前不 half-config",
        spec="docs/spec/measure_spec.md",
    ),
    InternalExemption(
        label="measure::AuditOptions",
        header="include/aiaomr/measure/api.hpp",
        structs=("AuditOptions",),
        multiplier=1,
        fields=1,
        reason="仅 min_uncovered_ratio=0.06；CLI 默认构造；与 StaffSymbolOptions 同批评估，不单独为 1 键开 TOML 面（避免 half-config）",
        spec="docs/spec/measure_spec.md",
    ),
    InternalExemption(
        label="measure::MeasureThresholds",
        header="include/aiaomr/measure/api.hpp",
        structs=("MeasureThresholds",),
        multiplier=1,
        fields=20,
        reason="TAB 数字/滑音/字形/列阈值已内聚；[measure] 顶层只允许 rests，ReadOptions 无 TOML 键",
        spec="docs/spec/measure_spec.md",
    ),
    InternalExemption(
        label="measure::RestThresholds::types",
        header="include/aiaomr/measure/api.hpp",
        structs=("RestTypeSpec",),
        multiplier=7,
        fields=84,
        reason="7 类 × 12 字段；[measure.rests.types.<kind>] 可选覆盖由 load_rest_options 读取，configs 不写默认键；C4 registry 记为 out_of_scope",
        spec="docs/spec/measure_spec.md",
    ),
)


def recursive_scalar_defaults(
    structs: dict[str, ApiStruct], name: str, stack: tuple[str, ...] = ()
) -> int:
    """递归统计 struct 内带默认值的标量字段数；struct 缺失/循环时抛 KeyError/ValueError。"""
    if name in stack:
        raise ValueError(f"struct 嵌套成环: {' -> '.join(stack + (name,))}")
    struct = structs.get(name)
    if struct is None:
        raise KeyError(name)
    total = 0
    for member in struct.members.values():
        if member.is_struct:
            total += recursive_scalar_defaults(structs, member.ctype, stack + (name,))
        elif member.has_default:
            total += 1
    return total


def audit_internal_exemptions(
    root: Path = ROOT,
) -> tuple[list[str], list[str], int, int]:
    """校验显式豁免清单；返回 (输出行, 错误列表, 豁免字段总数, 豁免项数)。

    每项校验：api.hpp 存在、struct 可解析、递归标量默认值数 × multiplier == 登记 fields、
    spec 文件存在。任何一项失败都记入错误（调用方按非 0 退出）。
    """
    lines: list[str] = []
    errors: list[str] = []
    total_fields = 0
    parsed: dict[Path, dict[str, ApiStruct]] = {}
    for item in INTERNAL_EXEMPTIONS:
        header = root / item.header
        if header not in parsed:
            if not header.is_file():
                errors.append(f"内部豁免项 {item.label}: 缺 api.hpp {item.header}")
                continue
            parsed[header] = parse_api_header(header)
        structs = parsed[header]
        try:
            count = (
                sum(recursive_scalar_defaults(structs, name) for name in item.structs)
                * item.multiplier
            )
        except KeyError as exc:
            errors.append(f"内部豁免项 {item.label}: {item.header} 无 struct {exc.args[0]}")
            continue
        except ValueError as exc:
            errors.append(f"内部豁免项 {item.label}: {exc}")
            continue
        if count != item.fields:
            errors.append(
                f"内部豁免项 {item.label}: 字段数漂移（登记 {item.fields}，实际 {count}）；"
                "请同步 tools/check_config_defaults_lib/exemptions.py、spec 与 C4 registry"
            )
            continue
        if not (root / item.spec).is_file():
            errors.append(f"内部豁免项 {item.label}: 缺 spec {item.spec}")
            continue
        total_fields += count
        lines.append(
            f"exempt internal {item.label} fields={count} spec={item.spec} ({item.reason})"
        )
    return lines, errors, total_fields, len(INTERNAL_EXEMPTIONS)
