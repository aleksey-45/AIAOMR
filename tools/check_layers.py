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
4) 单文件行数：每个 src/**/*.cpp 与独立 src/**/*.hpp 必须且只能登记在
   file_size_tiers.FILE_TIERS 的 S/M/L/X 档之一（上限 300/500/1000/无上限）；
   未登记、重复、失效登记均失败。对应 cpp 的 .hpp（同目录 X.hpp 或 X_internal.hpp
   存在 X.cpp）不单独登记、不单独计行。
5) 目录结构：非 tests 目录平铺源文件 ≤15、禁止单文件空壳子域（READ_ONLY_SINKS 登记的
   只读 sink 目录除外：sink 是语义边界，目录存在本身即归属声明）；Python 根目录模块 ≤15。
6) 二级模块边界（A12，measure 试点；契约见 docs/architecture/module_contracts.md）：
   - measure 内部 include 按二级模块白名单（MEASURE_SUBMODULE_ALLOWED，目标 DAG）检查；
     白名单外一律报错（无 legacy allowlist/放行分支）。共享核心实现 TU 因 C4 registry 的
     源码行引用保留原路径，归属由 MEASURE_SHARED_SOURCES 显式映射为 shared。
   - 全层只读方向：`<layer>/evidence/` 与 measure 的 `audit/` 是只读 sink，只有其自身、
     同层 api 入口（与 measure 的 evidence→audit）可以 include；生产者反向 include 即失败。
     （recognition/purify/measure/assemble 有 evidence 目录。）
   - 未登记子模块目录/未登记目标报错（fail-closed）。

已知取舍：不做作用域/遮蔽、多声明符、容器迭代（span/vector、auto range-for）与 typedef
分析，非常规写法会漏报；同一文件里同名变量在首次 MeasureCrop/MeasureRow 声明之后被复用
为别的类型会误报。简单别名、指针/引用、`rows[]`、`row.field` 与带类型 range-for 仍覆盖。
只读、不构建、不访问网络。

用法：python tools/check_layers.py [--verbose] [--strict-submodules]；失败 exit 1，成功 exit 0。
--strict-submodules = 兼容保留：已无 legacy allowlist，默认即严格模式。
"""
from __future__ import annotations

import argparse
import re
import sys
from dataclasses import dataclass, field
from pathlib import Path

from file_size_tiers import FILE_TIERS, TIER_LIMITS

ROOT = Path(__file__).resolve().parents[1]
MAX_FLAT_SOURCES = 15
MAX_FLAT_PY_MODULES = 15

# 层依赖：每个层目录允许直接 include 的层（都是 public 头）。
ALLOWED_LAYER_INCLUDES: dict[str, set[str]] = {
    "common": {"common"},
    "recognition": {"common", "recognition"},
    "purify": {"common", "recognition", "purify"},
    "skeleton": {"common", "purify", "skeleton"},
    "measure": {"common", "skeleton", "measure"},
    "assemble": {"common", "skeleton", "measure", "assemble"},
    "writers": {"common", "assemble", "writers"},
    "cli": {"common", "recognition", "purify", "skeleton", "measure", "assemble", "writers"},
}

# measure 允许读取的 MeasureCrop 字段（见 include/aiaomr/skeleton/api.hpp 契约注释）。
# 白名单而非黑名单：新增页面/全局字段读取必须显式登记，否则检查失败。
# 页窗口流式化（2026-12-27）：像素移到窗口的 skeleton::MeasureCropImages（与 MeasureCrop
# 一一对应），measure 不再从 MeasureCrop/MeasureRow 读任何图像字段。
MEASURE_ALLOWED_FIELDS = frozenset(
    {"rows", "staff_local_box", "tab_local_box", "staff_lines", "tab_lines", "deg", "index",
     "glyph_exclusions"}
)
# rows[] 元素（MeasureRow）允许读取的字段；页面/全局字段不得经 rows[] 读取。
# T16：多 staff/多轨按行读取需要结构字段 + T15 行身份/目标/初始 header 元数据（T23 前只作
# 透传；页面坐标/printed/header_clipped 等仍禁止）。
MEASURE_ROW_ALLOWED_FIELDS = frozenset(
    {
        "kind",
        "box",
        "local_box",
        "lines",
        "track",
        "staff",
        "instrument",
        "transpose_semitones",
        "target",
        "row_index",
        "clef",
        "clef_explicit",
        "key_fifths",
        "key_explicit",
    }
)

# A4 已迁移：`cross_measure` 相邻对改读 skeleton::measure_neighbor 显式投影，当前无已知越界
# 豁免。机制保留：新增豁免必须是评审过的 TODO 并在迁移后删除；--verbose 报未命中豁免。
CONTRACT_EXEMPTIONS: dict[tuple[str, str], str] = {}

# 公共头非空行预算：基线为 2026-12-15 非空行数（common 231 / recognition 59 / purify 200 /
# skeleton 395 / measure 670）；2026-12-21 提取 assemble 后，writers 基线降为 68（原 185，
# 只剩 Guitar Pro writer API），新增 assemble 基线 167。均 +约 15% 余量并向上取整到 10。
# D3 决定不拆公共头；调整预算属评审事项（先把新增类型迁出或说明必要性）。
PUBLIC_HEADER_BUDGETS: dict[str, int] = {
    # T18A (2026-12-23): canonical Track/TrackHeader/Staff/Pitch/Note/共享结构 + 写谱音高/
    # 移调/缺席语义/validate 选择/JSON v2；279 非空行，+约 15% 余量向上取整到 10。
    "include/aiaomr/assemble/api.hpp": 320,
    "include/aiaomr/common/api.hpp": 270,
    # T16 (2026-12-23): per-row StaffRowSymbols + StaffReadResult.rows/row_failures +
    # read_staff_rows（多 staff/多轨目标行读取）；805 非空行，+约 4% 余量取整到 10。
    # 训练候选只读导出（2026-12-30）：MeasureCellsOptions 增 1 个运行期路径字段 +
    # <filesystem> 头（导出 API 独立放 training_export.hpp，不占用本头类型预算）；841 非空行。
    "include/aiaomr/measure/api.hpp": 845,
    "include/aiaomr/measure/training_export.hpp": 40,
    # 2026-12-28 T1 系统直供：SystemImage/PurifiedSystem/PurifiedSet.systems/compose_pages，
    # 256 非空行，+约 5% 余量取整到 270（计划 docs/archive/plan/20261228_system_direct_handoff_plan.md）。
    "include/aiaomr/purify/api.hpp": 270,
    "include/aiaomr/recognition/api.hpp": 70,
    # T15/T16 (2026-12-23): per-row track/staff/instrument/transpose/clef/key for multi-staff.
    # T20 (2026-12-23): high clef band + gClef soft NCC gates（3 个 Header 阈值）；477 非空行取 490。
    # T23 (2026-12-23): meta.tracks（TrackMeta/StaffMeta + ScoreMeta.tracks)+逐行生效口径注释；
    # 498 非空行，+约 2% 余量取 510。纯 staff 无 TAB 弦数提示 string_count_hint 运行期字段
    # 为 T25 后多轨写出所需（1 字段 + 2 行 why 注释），512 非空行，+约 3% 余量取 525。
    # CP5-B (2026-12-24): 调号/拍号真实测量门 12 个 Header 字段（线位/紧贴符头/♯簇/拍号半片
    # 宽；每项带实测依据注释）+ T21 key_match 3 字段；542 非空行，+约 3% 余量取 560。
    # 页窗口流式化（2026-12-27）：MeasureCrop/MeasureRow 去像素（像素归 MeasureCropImages/
    # MeasureCropWindow）、SkeletonSession 公共会话、window_pages/input_class 运行期选项；
    # 607 非空行，+约 2% 余量取 620。
    "include/aiaomr/skeleton/api.hpp": 620,
    # GP7 迁移：删除旧二进制 writer 声明后 83 非空行。
    "include/aiaomr/writers/api.hpp": 83,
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

# 共享核心实现 TU：因 C4 calibration registry 的源码行引用锁定，文件保留原路径不搬移；
# 头文件在 src/measure/internal/，检查器按 shared 归属。不得借此放宽其它模块。
MEASURE_SHARED_SOURCES: frozenset[str] = frozenset(
    {
        "src/measure/staff/marks/dot_scan.cpp",
    }
)

# 只读 sink：evidence 全层适用；measure 另有 audit（audit 晚于 symbols/merge）。
# 允许的入边 = sink 自身 + 同层 api 入口（src/<layer>/api/ 或 src/<layer>/api.cpp）
# + measure 的 evidence→audit。
READ_ONLY_SINKS: dict[str, tuple[str, ...]] = {
    "recognition": ("evidence",),
    "purify": ("evidence",),
    "measure": ("audit", "evidence"),
    "assemble": ("evidence",),
}


@dataclass
class SubmoduleScan:
    errors: list[str] = field(default_factory=list)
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
    if rel in MEASURE_SHARED_SOURCES:
        return "shared"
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


def check_submodule_boundaries(root: Path = ROOT) -> SubmoduleScan:
    """measure 子模块 include 白名单 + 全层 evidence/audit 只读方向（一律严格，无 legacy 放行）。"""
    scan = SubmoduleScan()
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
            label = "子模块越界" if layer == "measure" and smod is not None else "只读方向违规"
            scan.errors.append(f"{rel}:{line}: {label}：" + "；".join(reasons))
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


def _header_companion_cpp(path: Path) -> Path | None:
    stem = path.with_suffix("")
    candidates = [stem]
    if stem.name.endswith("_internal"):
        candidates.append(stem.with_name(stem.name[: -len("_internal")]))
    for candidate in candidates:
        cpp = candidate.with_suffix(".cpp")
        if cpp.is_file():
            return cpp
    return None


def _line_tier_registrations(
    root: Path = ROOT,
) -> tuple[dict[str, str], set[str], list[str]]:
    registered: dict[str, str] = {}
    errors: list[str] = []
    for tier, paths in FILE_TIERS.items():
        if tier not in TIER_LIMITS:
            errors.append(f"file_size_tiers.FILE_TIERS: 未定义的档位 {tier!r}（只允许 S/M/L/X）")
            continue
        for rel in paths:
            if rel in registered:
                errors.append(f"{rel}: 行数档重复登记（{registered[rel]} 与 {tier}）")
                continue
            registered[rel] = tier
    src_root = root / "src"
    considered = (
        {_rel(path, root) for path in src_root.rglob("*.cpp") if path.is_file()}
        if src_root.is_dir()
        else set()
    )
    if src_root.is_dir():
        for path in src_root.rglob("*.hpp"):
            if path.is_file() and _header_companion_cpp(path) is None:
                considered.add(_rel(path, root))
    for rel in sorted(considered - registered.keys()):
        errors.append(f"{rel}: 未登记行数档（必须登记为 S/M/L/X 之一）")
    for rel in sorted(registered.keys() - considered):
        errors.append(f"{rel}: 行数档登记了不存在或已被归为配套头的 src 文件")
    return registered, considered, errors


def check_line_limit(path: Path, tier: str, root: Path = ROOT) -> list[str]:
    limit = TIER_LIMITS[tier]
    if limit is None:
        return []
    rel = _rel(path, root)
    lines = len(_read_text(path).splitlines())
    if lines > limit:
        return [f"{rel}: {lines} 行 > 已登记 {tier} 档上限 {limit}（请拆分/合并或评审后改档）"]
    return []


def check_directory_layout(root: Path = ROOT) -> list[str]:
    errors: list[str] = []
    src_root = root / "src"
    if not src_root.is_dir():
        return errors
    # 只读 sink 目录（evidence/audit）是语义边界，单文件也不算空壳子域。
    sink_dirs = {
        f"src/{layer}/{sink}"
        for layer, sinks in READ_ONLY_SINKS.items()
        for sink in sinks
    }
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
        if len(sources) == 1 and not subdirs and _rel(directory, root) not in sink_dirs:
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
    submodule_edge_count: int = 0
    source_count: int = 0
    header_count: int = 0


def collect_checks(
    root: Path = ROOT,
    exemptions: dict[tuple[str, str], str] | None = None,
) -> CheckReport:
    if exemptions is None:
        exemptions = CONTRACT_EXEMPTIONS
    report = CheckReport()
    report.errors.extend(check_directory_layout(root))
    report.errors.extend(check_python_layout(root))
    budget_errors, report.budget_rows = check_public_header_budgets(root)
    report.errors.extend(budget_errors)
    sub_scan = check_submodule_boundaries(root)
    report.errors.extend(sub_scan.errors)
    report.submodule_edge_count = sub_scan.edge_count

    hit_exemptions: set[tuple[str, str]] = set()
    registered_tiers, tier_files, tier_errors = _line_tier_registrations(root)
    report.errors.extend(tier_errors)
    src_root = root / "src"
    if src_root.is_dir():
        for path in sorted(src_root.rglob("*")):
            if not path.is_file() or path.suffix not in {".cpp", ".hpp"}:
                continue
            layer = layer_of(path, root)
            if layer is None:
                continue
            report.source_count += 1
            rel = _rel(path, root)
            if rel in tier_files:
                tier = registered_tiers.get(rel)
                if tier is not None:
                    report.errors.extend(check_line_limit(path, tier, root))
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


def _print_verbose(report: CheckReport) -> None:
    print("measure 子模块边界 / evidence·audit 只读方向（无 legacy 放行；--strict-submodules 兼容保留）：")
    print(
        f"  measure 内部 include 边 {report.submodule_edge_count} 条；"
        "全部按 MEASURE_SUBMODULE_ALLOWED 与只读 sink 规则检查"
    )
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
        help="兼容保留：已无 legacy allowlist，默认即严格模式（任一越界/只读违规即失败）",
    )
    args = parser.parse_args(argv)
    report = collect_checks(ROOT)
    if args.verbose:
        _print_verbose(report)
    if report.errors:
        print("层契约/代码健康检查失败：", file=sys.stderr)
        for error in report.errors:
            print(f"  - {error}", file=sys.stderr)
        return 1
    if args.verbose:
        print(
            f"ok: {report.source_count} 个源文件、{report.header_count} 个公共头；"
            "层契约、子模块边界（无 legacy 放行）、"
            "行数、目录结构、公共头预算均通过"
        )
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
