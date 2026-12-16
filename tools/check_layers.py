#!/usr/bin/env python3
"""层间契约与代码健康静态检查（独立脚本；已接入 ctest `health`，见 cmake/Health.cmake）。

`ctest --test-dir build/ninja -L health` 会运行本脚本；任一违规 exit 1，门禁 fail-closed。

检查六类问题：
1) 跨层 include：解析引号与尖括号并归一化 `\\`/`/`；支持 `aiaomr/<layer>/...`、
   `src/<layer>/...`、`include/aiaomr/...` 与相对路径；每层只能 include 允许依赖层的
   public 头与自己的内部头，public 头不得 include 内部头。
2) measure 输入契约：只能用白名单读 MeasureCrop/MeasureRow 字段（MEASURE_ALLOWED_FIELDS、
   MEASURE_ROW_ALLOWED_FIELDS）。正则建变量/别名表（`MeasureCrop& crop`、`const auto& c =
   crop`、指针/引用）并沿 `.`/`->`/`[]`/`rows` 链路检查；越界读取必须登记在
   CONTRACT_EXEMPTIONS，`--verbose` 逐条报出；纯赋值写入局部副本不算读取。
3) 公共头预算：`include/aiaomr/*/api.hpp` 非空行数 ≤ PUBLIC_HEADER_BUDGETS。
4) 单文件行数：src/**/*.cpp|hpp 默认 ≤500 行；白名单为空。
5) 目录结构：非 tests 目录平铺源文件 ≤15、禁止单文件空壳子域；Python 根目录模块 ≤15。
6) 二级模块边界（A12，measure 试点；契约见 docs/architecture/module_contracts.md）：
   - measure 内部 include 按二级模块白名单（MEASURE_SUBMODULE_ALLOWED，目标 DAG）检查；
     白名单外的边默认报错；当前树已知待迁移边登记在 MEASURE_SUBMODULE_LEGACY_ALLOWLIST，
     默认模式放行并在 --verbose 逐条列出，`--strict-submodules`（目标模式）不放行、一律失败。
   - 全层只读方向：`<layer>/evidence/` 与 measure 的 `audit/` 是只读 sink，只有其自身、
     同层 api 入口（与 measure 的 evidence→audit）可以 include；生产者反向 include 即失败。
     （recognition/purify/measure 有 evidence 目录；writers 的 dump 在根目录，暂不纳入。）
   - 未登记子模块目录/未登记目标报错（fail-closed）；legacy 项未命中只报 stale，不失败，
     便于迁移后删除 allowlist（不允许把新违规写成 legacy）。

已知取舍：不做作用域/遮蔽、多声明符、容器迭代（span/vector、auto range-for）与 typedef
分析，非常规写法会漏报；同一文件里同名变量在首次 MeasureCrop/MeasureRow 声明之后被复用
为别的类型会误报。简单别名、指针/引用、`rows[]`、`row.field` 与带类型 range-for 仍覆盖。
只读、不构建、不访问网络。

用法：python tools/check_layers.py [--verbose] [--strict-submodules]；失败 exit 1，成功 exit 0。
--strict-submodules = 目标模式：measure 子模块 legacy allowlist 不放行（当前树预期在 legacy 项清零前失败）。
"""
from __future__ import annotations

import argparse
import re
import sys
from dataclasses import dataclass, field
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
MAX_LINES = 500
MAX_FLAT_SOURCES = 15
MAX_FLAT_PY_MODULES = 15

# 层依赖：每个层目录允许直接 include 的层（都是 public 头）。
ALLOWED_LAYER_INCLUDES: dict[str, set[str]] = {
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

# measure 允许读取的 MeasureCrop 字段（见 include/aiaomr/skeleton/api.hpp 契约注释）。
# 白名单而非黑名单：新增页面/全局字段读取必须显式登记，否则检查失败。
MEASURE_ALLOWED_FIELDS = frozenset(
    {"image", "staff_image", "tab_image", "slide_margin_left", "slide_margin_right", "rows",
     "staff_local_box", "tab_local_box", "staff_lines", "tab_lines", "deg", "index",
     "glyph_exclusions"}
)
# rows[] 元素（MeasureRow）允许读取的结构字段；页面/全局字段不得经 rows[] 读取。
MEASURE_ROW_ALLOWED_FIELDS = frozenset({"kind", "box", "local_box", "image", "lines"})

# A4 已迁移：`cross_measure` 相邻对改读 skeleton::measure_neighbor 显式投影，当前无已知越界
# 豁免。机制保留：新增豁免必须是评审过的 TODO 并在迁移后删除；--verbose 报未命中豁免。
CONTRACT_EXEMPTIONS: dict[tuple[str, str], str] = {}

# 公共头非空行预算：基线为 2026-12-15 非空行数（common 231 / recognition 59 / purify 200 /
# skeleton 395 / measure 670 / writers 185），+约 15% 余量并向上取整到 10。
# D3 决定不拆公共头；调整预算属评审事项（先把新增类型迁出或说明必要性）。
PUBLIC_HEADER_BUDGETS: dict[str, int] = {
    "include/aiaomr/common/api.hpp": 270,
    "include/aiaomr/measure/api.hpp": 780,
    "include/aiaomr/purify/api.hpp": 230,
    "include/aiaomr/recognition/api.hpp": 70,
    "include/aiaomr/skeleton/api.hpp": 460,
    "include/aiaomr/writers/api.hpp": 220,
}

INCLUDE_RE = re.compile(r'^\s*#\s*include\s*(?:<([^>]+)>|"([^"]+)")', re.MULTILINE)
AIAOMR_INCLUDE_RE = re.compile(r"^aiaomr/([a-z_]+)/")
SRC_INCLUDE_RE = re.compile(r"^src/([a-z_]+)/")
PUBLIC_INCLUDE_RE = re.compile(r"^include/aiaomr/([a-z_]+)/")


# ---- 路径与通用工具 ----


def _read_text(path: Path) -> str:
    return path.read_text(encoding="utf-8", errors="replace")


def _parts(path: Path, root: Path) -> tuple[str, ...] | None:
    try:
        return path.resolve().relative_to(root.resolve()).parts
    except (ValueError, OSError):
        return None


def _rel(path: Path, root: Path = ROOT) -> str:
    parts = _parts(path, root)
    return path.as_posix() if parts is None else "/".join(parts)


def layer_of(path: Path, root: Path = ROOT) -> str | None:
    """src/<layer>/... -> layer；其它路径返回 None。"""
    parts = _parts(path, root)
    if parts is None or len(parts) < 3 or parts[0] != "src":
        return None
    return parts[1]


def public_layer_of(path: Path, root: Path = ROOT) -> str | None:
    """include/aiaomr/<layer>/... -> layer；其它路径返回 None。"""
    parts = _parts(path, root)
    if parts is None or len(parts) < 4 or (parts[0], parts[1]) != ("include", "aiaomr"):
        return None
    return parts[2]


def _in_tests(path: Path, root: Path) -> bool:
    parts = _parts(path, root)
    return "tests" in (parts if parts is not None else path.parts)


# ---- include 检查 ----


def _include_error(
    path: Path, layer: str, source_is_public: bool, raw: str, root: Path
) -> str | None:
    allowed = ALLOWED_LAYER_INCLUDES.get(layer, {layer})

    def internal(target: str) -> str | None:
        if source_is_public:
            return f"public 头 include 了内部头：{raw}"
        if target != layer:
            return f"跨层 include 了其它层内部头：{raw}"
        return None

    match = AIAOMR_INCLUDE_RE.match(raw) or PUBLIC_INCLUDE_RE.match(raw)
    if match:
        if match.group(1) not in allowed:
            return f"include 了非允许层 public 头：{raw}"
        return None
    match = SRC_INCLUDE_RE.match(raw)
    if match:
        return internal(match.group(1))

    target = Path(raw)
    resolved = target if target.is_absolute() else (path.parent / target)
    try:
        rel = resolved.resolve().relative_to(root.resolve())
    except (ValueError, OSError):
        return f"include 越出仓库：{raw}"
    parts = rel.parts
    if len(parts) >= 3 and parts[0] == "src":
        return internal(parts[1])
    if (
        len(parts) >= 4
        and parts[0] == "include"
        and parts[1] == "aiaomr"
        and parts[2] not in allowed
    ):
        return f"include 了非允许层 public 头：{raw}"
    # 其它：系统头（<vector> 等）、include/ 下非分层头、third_party 等，不检查。
    return None


def check_includes(path: Path, layer: str, root: Path = ROOT) -> list[str]:
    text = _read_text(path)
    source_is_public = public_layer_of(path, root) is not None
    errors: list[str] = []
    for match in INCLUDE_RE.finditer(text):
        raw = (match.group(1) or match.group(2) or "").strip().replace("\\", "/")
        if not raw:
            continue
        error = _include_error(path, layer, source_is_public, raw, root)
        if error:
            line = text.count("\n", 0, match.start()) + 1
            errors.append(f"{_rel(path, root)}:{line}: {error}")
    return errors


# ---- 二级模块边界（A12；measure 试点 + evidence/audit 只读方向） ----

# measure 二级模块；模块归属由路径决定（docs/architecture/module_contracts.md §3.1）。
MEASURE_SUBMODULES = (
    "api", "config", "shared", "tab", "staff.head", "staff.rest", "staff.symbols",
    "staff.beam", "staff.marks", "audit", "evidence",
)

# 目标依赖白名单（只允许单向）：键 = 源模块，值 = 允许 include 的目标模块。
# 叶子（tab / staff.head / staff.rest / staff.beam / staff.marks）只依赖 shared；
# staff.symbols（merge）只依赖叶子 + shared；audit / evidence 是只读 sink；
# api 是入口编排，可读全部（含 audit/evidence 的导出实现）。
MEASURE_SUBMODULE_ALLOWED: dict[str, frozenset[str]] = {
    "api": frozenset(MEASURE_SUBMODULES),
    "config": frozenset({"config"}),
    "shared": frozenset({"shared"}),
    "tab": frozenset({"tab", "shared"}),
    "staff.head": frozenset({"staff.head", "shared"}),
    "staff.rest": frozenset({"staff.rest", "shared"}),
    "staff.beam": frozenset({"staff.beam", "shared"}),
    "staff.marks": frozenset({"staff.marks", "shared"}),
    "staff.symbols": frozenset(
        {"staff.symbols", "staff.head", "staff.rest", "staff.beam", "staff.marks", "shared"}
    ),
    "audit": frozenset({"audit", "shared"}),
    "evidence": frozenset({"evidence", "audit", "shared"}),
}

# 当前树已知的待迁移边（source, target 均相对仓库根）：只放 A12 迁移期的存量，
# 新违规不得加入；迁移完成后删除条目（未命中会报 stale）。默认/health 模式放行并在
# --verbose 报出；`--strict-submodules` 不放行。键是精确文件对，新增同模块边不会自动放行。
MEASURE_SUBMODULE_LEGACY_ALLOWLIST: dict[tuple[str, str], str] = {
    ("src/measure/staff/marks/accidental_scan.cpp",
     "src/measure/staff/rest/rest_template.hpp"):
        "待迁移：accidental 复用 rest 模板匹配；抽 staff 共享模板核心后删除 marks→rest",
    ("src/measure/staff/marks/accidental_scan.cpp",
     "src/measure/staff/rest/rest_template_match.hpp"):
        "待迁移：accidental 复用 rest 模板匹配；抽 staff 共享模板核心后删除 marks→rest",
    ("src/measure/staff/rest/rest_dots.cpp",
     "src/measure/staff/marks/dot_scan.hpp"):
        "待迁移：rest 附点复用 marks/dot_scan；抽 shared 或改由 symbols 传参",
    ("src/measure/staff/rest/rests.cpp",
     "src/measure/audit/evidence_semantics.hpp"):
        "待迁移：evidence 语义表移出 audit 到 shared（audit 只读 sink）",
    ("src/measure/staff/rest/rests.cpp",
     "src/measure/audit/row_frame.hpp"):
        "待迁移：row_frame helper 移出 audit 到 shared（audit 只读 sink）",
    ("src/measure/staff/symbols/heads.cpp",
     "src/measure/audit/evidence_semantics.hpp"):
        "待迁移：evidence 语义表移出 audit 到 shared（audit 只读 sink）",
    ("src/measure/staff/symbols/merge.cpp",
     "src/measure/audit/row_frame.hpp"):
        "待迁移：row_frame helper 移出 audit 到 shared（audit 只读 sink）",
    ("src/measure/staff/symbols/staff_symbols.cpp",
     "src/measure/audit/row_frame.hpp"):
        "待迁移：row_frame helper 移出 audit 到 shared（audit 只读 sink）",
    ("src/measure/evidence/rest_dump.cpp",
     "src/measure/staff/rest_internal.hpp"):
        "待迁移：rest 标签 helper 移到 shared/公开值 helper；evidence 不 include 生产者内部头",
}

# 只读 sink：evidence 全层适用；measure 另有 audit（audit 晚于 symbols/merge）。
# 允许的入边 = sink 自身 + 同层 api 入口（src/<layer>/api/ 或 src/<layer>/api.cpp）
# + measure 的 evidence→audit。
READ_ONLY_SINKS: dict[str, tuple[str, ...]] = {
    "recognition": ("evidence",),
    "purify": ("evidence",),
    "measure": ("audit", "evidence"),
}


@dataclass
class SubmoduleScan:
    errors: list[str] = field(default_factory=list)
    legacy_rows: list[str] = field(default_factory=list)
    stale_legacy: list[str] = field(default_factory=list)
    hit_legacy: set[tuple[str, str]] = field(default_factory=set)
    edge_count: int = 0


def measure_submodule(rel: str) -> str | None:
    """src/measure 下相对仓库路径 -> 二级模块名；未登记返回 None（fail-closed）。"""
    if rel == "src/measure/config.cpp":
        return "config"
    if rel.startswith("src/measure/api/"):
        return "api"
    if rel == "src/measure/internal.hpp" or rel.startswith("src/measure/internal/"):
        return "shared"
    if rel.startswith("src/measure/tab/"):
        return "tab"
    for name in ("head", "rest", "beam", "marks", "symbols"):
        if rel.startswith(f"src/measure/staff/{name}/"):
            return f"staff.{name}"
    if rel == "src/measure/staff/rest_internal.hpp":
        return "staff.rest"
    if rel == "src/measure/staff/cross_measure.cpp":
        return "staff.symbols"
    if rel.startswith("src/measure/staff/"):
        return "shared"
    if rel.startswith("src/measure/audit/"):
        return "audit"
    if rel.startswith("src/measure/evidence/"):
        return "evidence"
    return None


def _norm_rel(path: Path, root: Path) -> str | None:
    try:
        return path.resolve().relative_to(root.resolve()).as_posix()
    except (ValueError, OSError):
        return None


def _resolve_same_layer_include(
    source: Path, raw: str, is_angle: bool, layer: str, root: Path
) -> str | None:
    """把同层内部 include 归一到 src/<layer>/... 相对路径；public 头/系统头返回 None。"""
    raw = raw.replace("\\", "/")
    if raw.startswith(("aiaomr/", "include/")):
        return None
    if raw.startswith("src/"):
        rel = _norm_rel(root / raw, root)
        return rel if rel and rel.startswith(f"src/{layer}/") else None
    if is_angle:
        return None  # 尖括号：只认 src/... 形式；系统头不参与子模块检查
    first = source.parent / raw
    for candidate in (first, root / "include" / raw):
        if candidate.exists():
            rel = _norm_rel(candidate, root)
            if rel and rel.startswith(f"src/{layer}/"):
                return rel
            return None  # 命中的是 include/ public 头或层外文件（层 include 检查负责）
    if "/" not in raw:
        return None
    rel = _norm_rel(first, root)
    if rel and rel.startswith(f"src/{layer}/"):
        return rel
    return None


def _sink_inbound_allowed(layer: str, sink: str, source_rel: str) -> bool:
    prefix = f"src/{layer}/"
    if source_rel.startswith(prefix + sink + "/"):
        return True
    if source_rel.startswith(prefix + "api/") or source_rel == prefix + "api.cpp":
        return True
    return layer == "measure" and sink == "audit" and source_rel.startswith("src/measure/evidence/")


def check_submodule_boundaries(
    root: Path = ROOT,
    legacy: dict[tuple[str, str], str] | None = None,
    strict: bool = False,
) -> SubmoduleScan:
    """measure 子模块 include 白名单 + 全层 evidence/audit 只读方向。

    strict=False（当前迁移模式）：legacy 命中的已知边记为 legacy_rows，不失败；其余违规失败。
    strict=True（目标模式）：legacy 不放行，全部违规进 errors；不计算 stale。
    """
    scan = SubmoduleScan()
    if legacy is None:
        legacy = MEASURE_SUBMODULE_LEGACY_ALLOWLIST
    src_root = root / "src"
    if not src_root.is_dir():
        return scan
    for path in sorted(src_root.rglob("*")):
        if not path.is_file() or path.suffix not in {".cpp", ".hpp"} or _in_tests(path, root):
            continue
        layer = layer_of(path, root)
        if layer is None:
            continue
        rel = _rel(path, root)
        smod = measure_submodule(rel) if layer == "measure" else None
        if layer == "measure" and smod is None:
            scan.errors.append(
                f"{rel}: measure 源文件未登记二级模块（先更新 module_contracts.md 与 "
                "MEASURE_SUBMODULE_ALLOWED，再写代码）"
            )
        text = _read_text(path)
        for match in INCLUDE_RE.finditer(text):
            raw = (match.group(1) or match.group(2) or "").strip()
            if not raw:
                continue
            target_rel = _resolve_same_layer_include(
                path, raw, match.group(1) is not None, layer, root
            )
            if target_rel is None:
                continue
            line = text.count("\n", 0, match.start()) + 1
            reasons: list[str] = []
            tmod: str | None = None
            if layer == "measure" and smod is not None:
                scan.edge_count += 1
                tmod = measure_submodule(target_rel)
                if tmod is None:
                    reasons.append(
                        f"目标未登记二级模块（{target_rel}；先更新 module_contracts.md 与白名单）"
                    )
                elif tmod not in MEASURE_SUBMODULE_ALLOWED.get(smod, frozenset({smod})):
                    allowed = ", ".join(sorted(MEASURE_SUBMODULE_ALLOWED.get(smod, set())))
                    reasons.append(
                        f"目标白名单不允许 {smod} -> {tmod}（{smod} 可依赖：{allowed}）"
                    )
            for sink in READ_ONLY_SINKS.get(layer, ()):
                if target_rel.startswith(f"src/{layer}/{sink}/") and not _sink_inbound_allowed(
                    layer, sink, rel
                ):
                    src_label = smod or layer
                    downstream = "/evidence" if sink == "audit" else ""
                    reasons.append(
                        f"{sink} 只读 sink 不得被 {src_label} include"
                        f"（仅 {sink} 自身、同层 api 入口{downstream} 可读）"
                    )
            if not reasons:
                continue
            key = (rel, target_rel)
            if not strict and key in legacy:
                scan.hit_legacy.add(key)
                tgt_label = tmod or (
                    next((s for s in READ_ONLY_SINKS.get(layer, ()) if target_rel.startswith(
                        f"src/{layer}/{s}/")), layer)
                )
                scan.legacy_rows.append(
                    f"{rel}:{line}: {smod or layer} -> {tgt_label}（{target_rel}；{legacy[key]}）"
                )
            else:
                extra = (
                    f"；legacy 白名单项（--strict-submodules 不放行）：{legacy[key]}"
                    if key in legacy
                    else ""
                )
                label = "子模块越界" if layer == "measure" and smod is not None else "只读方向违规"
                scan.errors.append(f"{rel}:{line}: {label}：" + "；".join(reasons) + extra)
    if not strict:
        for key in sorted(legacy):
            if key not in scan.hit_legacy:
                scan.stale_legacy.append(
                    f"{key[0]} -> {key[1]}（{legacy[key]}；未命中：已迁移或文件改名，"
                    "请从子模块 legacy allowlist 删除）"
                )
    return scan


# ---- 公共头预算 ----


def check_public_header_budgets(root: Path = ROOT) -> tuple[list[str], list[str]]:
    """返回 (errors, rows)。预算表是写死的；未登记或缺失的 api.hpp 也报错。"""
    errors: list[str] = []
    rows: list[str] = []
    for rel in sorted(PUBLIC_HEADER_BUDGETS):
        path = root / rel
        budget = PUBLIC_HEADER_BUDGETS[rel]
        if not path.is_file():
            errors.append(
                f"{rel}: 公共头预算表中的文件不存在（改名/移动前先更新 PUBLIC_HEADER_BUDGETS）"
            )
            continue
        lines = sum(1 for line in _read_text(path).splitlines() if line.strip())
        rows.append(f"{rel}: {lines}/{budget} 行（非空行，余量 {budget - lines}）")
        if lines > budget:
            errors.append(
                f"{rel}: {lines} 非空行 > 公共头预算 {budget}（D3 不拆头：先评审/迁移新增类型，"
                "再带说明调整 PUBLIC_HEADER_BUDGETS）"
            )
    include_root = root / "include" / "aiaomr"
    if include_root.is_dir():
        for path in sorted(include_root.glob("*/api.hpp")):
            rel = _rel(path, root)
            if rel not in PUBLIC_HEADER_BUDGETS:
                errors.append(f"{rel}: 未登记公共头预算（请在 PUBLIC_HEADER_BUDGETS 登记行数上限）")
    return errors, rows


# ---- MeasureCrop 契约扫描：变量/别名表 + 正则链路 ----

_STRIP_RE = re.compile(
    r'"(?:\\.|[^"\\\n])*"|\'(?:\\.|[^\'\\\n])*\'|//[^\n]*|/\*.*?\*/',
    re.DOTALL,
)
# 类型声明：`const skeleton::MeasureCrop& crop`、`skeleton::MeasureRow* row` 等。
_DECL_RE = re.compile(
    r"\b(?:const\s+)?(?:[A-Za-z_]\w*::)*(?P<type>MeasureCrop|MeasureRow)"
    r"\s*(?P<ptr>[*&]+)?\s*(?P<name>[A-Za-z_]\w*)"
)
# 简单别名：`const auto& c = crop;`、`auto* p = &crop;`、`auto& row = crop.rows[0];`。
_AUTO_RE = re.compile(
    r"\b(?:const\s+)?auto\s*(?P<decl>[*&]{0,2})\s*(?P<name>[A-Za-z_]\w*)"
    r"\s*=\s*(?P<rhs>[^;{}]+);"
)
# 字段链路：`.field`、`->field`、`.at(0)`、`[0]`。
_CHAIN_RE = re.compile(
    r"\s*(?:(?P<bracket>\[[^\]]*\])|(?P<op>\.|->)\s*(?P<field>[A-Za-z_]\w*)"
    r"(?P<call>\s*\([^()]*\))?)"
)
_POINTERIZE = {"crop": "crop_ptr", "row": "row_ptr"}
_DEREF = {"crop_ptr": "crop", "row_ptr": "row"}
_CROP_KINDS = frozenset({"crop", "crop_ptr"})
_ROW_KINDS = frozenset({"row", "row_ptr"})
_OWNERS = {kind: {"rows": "row_seq"} for kind in _CROP_KINDS} | {
    kind: {} for kind in _ROW_KINDS
}


@dataclass
class ContractScan:
    errors: list[str] = field(default_factory=list)
    exemption_rows: list[str] = field(default_factory=list)
    write_only_rows: list[str] = field(default_factory=list)
    hit_exemptions: set[tuple[str, str]] = field(default_factory=set)


def _strip_noise(text: str) -> str:
    """去注释/字符串并抹掉预处理行，保留换行以便报行号。"""
    code = _STRIP_RE.sub(lambda m: re.sub(r"[^\n]", " ", m.group(0)), text)
    lines: list[str] = []
    continued = False
    for line in code.splitlines(keepends=True):
        if continued or line.lstrip().startswith("#"):
            continued = line.rstrip("\r\n").endswith("\\")
            line = "".join(c if c in "\r\n" else " " for c in line)
        lines.append(line)
    return "".join(lines)


def _expr_kind(expr: str, kinds: dict[str, str]) -> str | None:
    expr = expr.strip()
    while expr.startswith("(") and expr.endswith(")"):
        expr = expr[1:-1].strip()
    if expr.startswith("&"):
        return _POINTERIZE.get(_expr_kind(expr[1:], kinds))
    if expr.startswith("*"):
        return _DEREF.get(_expr_kind(expr[1:], kinds))
    match = re.fullmatch(r"([A-Za-z_]\w*)", expr)
    if match:
        return kinds.get(match.group(1))
    match = re.match(r"([A-Za-z_]\w*)\s*(?:\.|->)\s*rows\b\s*(.*)", expr)
    if match and kinds.get(match.group(1)) in _CROP_KINDS:
        rest = match.group(2).strip()
        if not rest:
            return "row_seq"
        if re.fullmatch(r"\[[^\]]*\]", rest) or re.fullmatch(
            r"\.(?:at|front|back)\([^()]*\)", rest
        ):
            return "row"
    return None


def _collect_owners(code: str) -> tuple[dict[str, str], dict[str, int]]:
    """返回 (name -> kind, name -> 首次声明位置)。声明前出现同名标识符必是别的变量。"""
    kinds: dict[str, str] = {}
    decl_pos: dict[str, int] = {}
    for match in _DECL_RE.finditer(code):
        base = "crop" if match.group("type") == "MeasureCrop" else "row"
        ptr = "*" in (match.group("ptr") or "")
        name = match.group("name")
        kinds.setdefault(name, base + ("_ptr" if ptr else ""))
        decl_pos.setdefault(name, match.start("name"))
    for _ in range(2):  # 允许一层别名套一层别名
        for match in _AUTO_RE.finditer(code):
            name = match.group("name")
            if name in kinds:
                continue
            kind = _expr_kind(match.group("rhs"), kinds)
            if kind is None:
                continue
            if "*" in match.group("decl"):
                kind = _POINTERIZE.get(kind, kind)
            kinds[name] = kind
            decl_pos[name] = match.start("name")
    return kinds, decl_pos


def _walk_chain(
    code: str, pos: int, kind: str, accesses: list[tuple[str, str, int, bool]]
) -> None:
    while True:
        match = _CHAIN_RE.match(code, pos)
        if match is None:
            return
        pos = match.end()
        bracket = match.group("bracket")
        if bracket is not None:
            if kind == "row_seq":
                kind = "row"
            elif kind in _DEREF:
                kind = _DEREF[kind]
            else:
                return
            continue
        field_name = match.group("field")
        called = match.group("call") is not None
        if kind in _OWNERS:
            owner = "MeasureCrop" if kind in _CROP_KINDS else "MeasureRow"
            line = code.count("\n", 0, match.start("field")) + 1
            is_write = bool(re.match(r"\s*=(?!=)", code[match.end("field") :])) and not called
            accesses.append((owner, field_name, line, is_write))
            kind = _OWNERS[kind].get(field_name, "")
            if not kind:
                return
        elif kind == "row_seq":
            if called and field_name in {"at", "front", "back"}:
                kind = "row"
            else:
                return
        else:
            return


def _scan_accesses(
    code: str, kinds: dict[str, str], decl_pos: dict[str, int]
) -> list[tuple[str, str, int, bool]]:
    accesses: list[tuple[str, str, int, bool]] = []
    for name in sorted(kinds, key=len, reverse=True):
        kind = kinds[name]
        for match in re.finditer(rf"\b{re.escape(name)}\b", code):
            pos = match.start()
            if pos < decl_pos[name] or (pos and code[pos - 1] in ".:>"):
                continue  # 声明前同名变量，或成员名/限定名，不是本绑定引用
            start = match.end()
            scan_kind = kind
            if re.search(r"\(\s*\*\s*$", code[:pos]):
                close = re.match(r"\s*\)", code[start:])
                if close is None:
                    continue
                scan_kind = _DEREF.get(kind, kind)  # (*ptr) 解引用；对值类型容错
                start += close.end()
            _walk_chain(code, start, scan_kind, accesses)
    accesses.sort(key=lambda item: (item[2], item[0], item[1]))
    return accesses


def analyze_measure_contract(
    path: Path,
    root: Path = ROOT,
    exemptions: dict[tuple[str, str], str] | None = None,
) -> ContractScan:
    scan = ContractScan()
    if _in_tests(path, root):
        return scan
    if exemptions is None:
        exemptions = CONTRACT_EXEMPTIONS
    rel = _rel(path, root)
    code = _strip_noise(_read_text(path))
    accesses = _scan_accesses(code, *_collect_owners(code))
    seen_errors: set[tuple[str, int, str, str]] = set()
    seen_exempt: set[tuple[str, int, str, str]] = set()
    seen_writes: set[tuple[str, int, str, str]] = set()
    for owner, field_name, line, is_write in accesses:
        if owner == "MeasureCrop":
            allowed = field_name in MEASURE_ALLOWED_FIELDS
            error_tail = (
                f"measure 读取了契约外 MeasureCrop 字段 '{field_name}'"
                "（新增输入必须先登记到 measure/api.hpp 与 MEASURE_ALLOWED_FIELDS；"
                "A4 待迁移的已知越界登记在 CONTRACT_EXEMPTIONS）"
            )
        else:
            allowed = field_name in MEASURE_ROW_ALLOWED_FIELDS
            error_tail = (
                f"measure 读取了契约外 MeasureRow 字段 '{field_name}'"
                "（rows[] 元素只允许 MEASURE_ROW_ALLOWED_FIELDS；"
                "不得经 rows[] 读取页面/全局字段）"
            )
        if allowed:
            continue
        key = (rel, line, owner, field_name)
        if is_write:
            if key not in seen_writes:
                seen_writes.add(key)
                scan.write_only_rows.append(
                    f"{rel}:{line}: {owner}.{field_name}（纯赋值写入局部副本，不计为读取）"
                )
            continue
        exempt_key = (rel, field_name)
        if exempt_key in exemptions:
            scan.hit_exemptions.add(exempt_key)
            if key not in seen_exempt:
                seen_exempt.add(key)
                scan.exemption_rows.append(
                    f"{rel}:{line}: {owner}.{field_name}（{exemptions[exempt_key]}）"
                )
            continue
        if key not in seen_errors:
            seen_errors.add(key)
            scan.errors.append(f"{rel}:{line}: {error_tail}")
    return scan


# ---- 行数、目录结构与 Python 包 ----


def check_line_limit(path: Path, root: Path = ROOT) -> list[str]:
    rel = _rel(path, root)
    if rel in LINE_EXEMPTIONS:
        return []
    lines = len(_read_text(path).splitlines())
    if lines > MAX_LINES:
        return [f"{rel}: {lines} 行 > 上限 {MAX_LINES}（请拆分模块；白名单只放 M2 遗留）"]
    return []


def check_directory_layout(root: Path = ROOT) -> list[str]:
    errors: list[str] = []
    src_root = root / "src"
    if not src_root.is_dir():
        return errors
    for directory in sorted(src_root.rglob("*")):
        if not directory.is_dir() or _in_tests(directory, root):
            continue
        sources = [
            item
            for item in directory.iterdir()
            if item.is_file() and item.suffix in {".cpp", ".hpp"}
        ]
        if len(sources) > MAX_FLAT_SOURCES:
            errors.append(
                f"{_rel(directory, root)}: 直接平铺 {len(sources)} 个源文件 > "
                f"{MAX_FLAT_SOURCES}；请按子域建子目录"
            )
        subdirs = [
            item for item in directory.iterdir() if item.is_dir() and item.name != "tests"
        ]
        if len(sources) == 1 and not subdirs:
            errors.append(
                f"{_rel(directory, root)}: 只有 1 个源文件且没有子目录；请并回父目录（避免空壳子域）"
            )
    return errors


def check_python_layout(root: Path = ROOT) -> list[str]:
    py_pkg = root / "python" / "aiaomr_assess"
    if not py_pkg.is_dir():
        return []
    modules = sorted(
        item.name for item in py_pkg.iterdir() if item.is_file() and item.suffix == ".py"
    )
    if len(modules) > MAX_FLAT_PY_MODULES:
        msg = f"{_rel(py_pkg, root)}: 直接平铺 {len(modules)} 个模块 > {MAX_FLAT_PY_MODULES}"
        return [msg + "；请按子域建子包"]
    return []


# ---- 汇总与入口 ----


@dataclass
class CheckReport:
    errors: list[str] = field(default_factory=list)
    budget_rows: list[str] = field(default_factory=list)
    exemption_rows: list[str] = field(default_factory=list)
    write_only_rows: list[str] = field(default_factory=list)
    stale_exemptions: list[str] = field(default_factory=list)
    submodule_legacy_rows: list[str] = field(default_factory=list)
    submodule_stale: list[str] = field(default_factory=list)
    submodule_hit_keys: set[tuple[str, str]] = field(default_factory=set)
    submodule_stale_keys: set[tuple[str, str]] = field(default_factory=set)
    submodule_edge_count: int = 0
    submodule_legacy_count: int = 0
    source_count: int = 0
    header_count: int = 0


def collect_checks(
    root: Path = ROOT,
    exemptions: dict[tuple[str, str], str] | None = None,
    submodule_legacy: dict[tuple[str, str], str] | None = None,
    strict_submodules: bool = False,
) -> CheckReport:
    if exemptions is None:
        exemptions = CONTRACT_EXEMPTIONS
    if submodule_legacy is None:
        submodule_legacy = MEASURE_SUBMODULE_LEGACY_ALLOWLIST
    report = CheckReport()
    report.errors.extend(check_directory_layout(root))
    report.errors.extend(check_python_layout(root))
    budget_errors, report.budget_rows = check_public_header_budgets(root)
    report.errors.extend(budget_errors)
    sub_scan = check_submodule_boundaries(root, submodule_legacy, strict=strict_submodules)
    report.errors.extend(sub_scan.errors)
    report.submodule_legacy_rows = sub_scan.legacy_rows
    report.submodule_stale = sub_scan.stale_legacy
    report.submodule_hit_keys = sub_scan.hit_legacy
    report.submodule_edge_count = sub_scan.edge_count
    report.submodule_legacy_count = len(sub_scan.legacy_rows)
    if not strict_submodules:
        report.submodule_stale_keys = set(submodule_legacy) - sub_scan.hit_legacy

    hit_exemptions: set[tuple[str, str]] = set()
    src_root = root / "src"
    if src_root.is_dir():
        for path in sorted(src_root.rglob("*")):
            if not path.is_file() or path.suffix not in {".cpp", ".hpp"}:
                continue
            layer = layer_of(path, root)
            if layer is None:
                continue
            report.source_count += 1
            report.errors.extend(check_line_limit(path, root))
            # 测试可以用上游层 public API 构造真实输入，测的是被测层契约。
            if not _in_tests(path, root):
                report.errors.extend(check_includes(path, layer, root))
            if layer == "measure":
                scan = analyze_measure_contract(path, root, exemptions)
                report.errors.extend(scan.errors)
                report.exemption_rows.extend(scan.exemption_rows)
                report.write_only_rows.extend(scan.write_only_rows)
                hit_exemptions |= scan.hit_exemptions

    include_root = root / "include"
    if include_root.is_dir():
        # 公共头也要检查 include 方向（A7）：public 头不得反向依赖。
        for path in sorted(include_root.rglob("*.hpp")):
            layer = public_layer_of(path, root)
            if layer is None:
                continue
            report.header_count += 1
            report.errors.extend(check_includes(path, layer, root))

    for rel, field_name in sorted(exemptions):
        if (rel, field_name) not in hit_exemptions:
            report.stale_exemptions.append(
                f"{rel}: {field_name}（未命中；A4 迁移后请从 CONTRACT_EXEMPTIONS 移除）"
            )
    return report


def _print_verbose(report: CheckReport, strict_submodules: bool = False) -> None:
    mode = (
        "目标模式（--strict-submodules：legacy allowlist 不放行）"
        if strict_submodules
        else "当前迁移模式（legacy allowlist 放行并在下方逐条列出；--strict-submodules 不放行）"
    )
    print(f"measure 子模块边界 / evidence·audit 只读方向〔{mode}〕：")
    print(
        f"  measure 内部 include 边 {report.submodule_edge_count} 条；"
        f"已知待迁移 legacy {report.submodule_legacy_count} 条"
    )
    for row in report.submodule_legacy_rows:
        print(f"    待迁移 {row}")
    if report.submodule_stale:
        print("  未命中 legacy（已迁移/文件改名，请从 MEASURE_SUBMODULE_LEGACY_ALLOWLIST 删除）：")
        for row in report.submodule_stale:
            print(f"    stale {row}")
    print("公共头预算（非空行 / 预算）：")
    for row in report.budget_rows:
        print(f"  {row}")
    if report.exemption_rows:
        print("MeasureCrop 越界豁免（A4 待迁移；见 CONTRACT_EXEMPTIONS）：")
        for row in report.exemption_rows:
            print(f"  越界豁免 {row}")
    if report.write_only_rows:
        print("仅写入、不计为读取（提示项，不导致失败）：")
        for row in report.write_only_rows:
            print(f"  {row}")
    if report.stale_exemptions:
        print("未命中豁免（A4 已迁移？请移除 CONTRACT_EXEMPTIONS 条目）：")
        for row in report.stale_exemptions:
            print(f"  {row}")


def main(argv: list[str]) -> int:
    parser = argparse.ArgumentParser(
        description="层间契约、MeasureCrop 白名单、二级模块边界、公共头预算与代码健康静态检查（只读）"
    )
    parser.add_argument("--verbose", action="store_true")
    parser.add_argument(
        "--strict-submodules",
        action="store_true",
        help="目标模式：measure 子模块 legacy allowlist 不放行，任一越界/只读违规即失败",
    )
    args = parser.parse_args(argv)
    report = collect_checks(ROOT, strict_submodules=args.strict_submodules)
    if args.verbose:
        _print_verbose(report, strict_submodules=args.strict_submodules)
    if report.errors:
        print("层契约/代码健康检查失败：", file=sys.stderr)
        for error in report.errors:
            print(f"  - {error}", file=sys.stderr)
        return 1
    if args.verbose:
        print(
            f"ok: {report.source_count} 个源文件、{report.header_count} 个公共头；"
            f"层契约、子模块边界（legacy 待迁移 {report.submodule_legacy_count} 条）、"
            "行数、目录结构、公共头预算均通过"
        )
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
