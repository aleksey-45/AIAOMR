#!/usr/bin/env python3
"""检查 configs/*.toml 默认值、api.hpp 字段默认值、docs/spec 默认值三方一致（只读）。

只读工具：不改 configs/src/spec，不构建，不跑流水线，不访问网络。

三方来源（每层）：
1. configs/*.toml：优先 tomllib（Python 3.11+）；3.10 回退 tomli；两者都没有时用本文件的
   极简 fallback（只支持本仓库现有的“表头 + 标量键值”子集，遇到数组/内联表/多行值会报限制）。
2. include/aiaomr/<layer>/api.hpp：正则 + 花括号配平解析 struct 字段 `type name{value};`
   （含嵌套 struct，如 SkeletonThresholds::Printed）。
3. docs/spec/*.md：
   - 带“默认/默认值/缺省”列的 markdown 表格（第一列键/字段 → 默认列），这是任务要求的
     “spec 默认值表”；两种注册方式：
     * spec_tables：表格紧邻上文的非空行须含上下文 token（适合单张参数表）；
     * spec_sections：表格所在章节（最近的 `##` 级标题及期间子标题）含上下文 token 即可，
       适合一章内按子段拆成多张表的逐键默认值表（skeleton/measure）；
   - 注册的 ```cpp 代码块里 Options struct 的 `= value` / `{value}` 默认值（spec 的另一种
     默认值表形态，可补 recognition/skeleton 的 options 键）。
   TOML 键→API 字段的映射不手写：从 src/<layer>[/...]/config.cpp 的
   `json_value<T>(..., "key", 目标字段)` / `Reader.get<T>("key", 目标字段)` 调用提取，
   避免引入第四份真相（手写映射表本身就是新的漂移源）。

输出（stdout）：
  ok <config> <key>=<value>
  MISMATCH <config>:<key>: api=... toml=... spec=...
  skip <config> <key>=<value> (原因)
  summary <config>: checked=N ok=N drift=N skip=N spec_covered=N/N
  summary total: configs=N checked=N ok=N drift=N skip=N spec_covered=N/N
退出码：0 三方一致；1 有漂移/孤儿键；2 工具环境或解析错误（无法完成审计）。

已知局限（报告里需一并说明）：
- 只覆盖标量默认值（bool/int/double/float/string/enum）；数组、optional、运行期字段不检查。
- 只有 config.cpp 里确实读取的键才能定位到 API 字段；配置里有、config.cpp 没读的键会被
  报为漂移（孤儿键，值实际未生效）。
- spec 表格只认表头含“默认”的列；没有默认值表的 spec 只能做 api↔toml 两方检查，
  spec_covered 反映覆盖率。spec_sections 是章节级匹配：同一 `##` 章节里的多张“默认”表
  共用上下文 token，便于逐键默认值表按 TOML 子段分组（键名重复时全部来源都参与比较）。
- spec 代码块解析只认注册的 Options struct，且假定代码块与实现同步；spec 内部若两处默认值
  互相矛盾也会报 MISMATCH（spec 列会列出不同来源）。
- 数值用 float 值比较（7 == 7.0），不检查 C++/TOML 类型严格性。
"""

from __future__ import annotations

import argparse
import functools
import math
import re
import sys
from dataclasses import dataclass, field
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]

# ---------------------------------------------------------------------------
# 注册表：每个 config 文件 → 映射来源（config.cpp）+ spec 默认值来源。
# 新增 config 时必须在这里注册；未注册的 configs/*.toml 会让工具报错而不是静默跳过。
# ---------------------------------------------------------------------------


@dataclass
class MappingSource:
    """一个 config.cpp：从 TOML 键到 API 字段的映射来源。"""

    path: str  # 仓库相对路径（正斜杠）
    section: tuple[str, ...]  # TOML 段前缀；键在该前缀下才用本文件的映射
    roots: dict[str, str]  # config.cpp 局部变量名 → api.hpp struct 名
    # key → ("field", root_var, path) 或 ("skip", reason)；用于覆盖非字段 fallback。
    overrides: dict[str, tuple] = field(default_factory=dict)


@dataclass
class ConfigCheck:
    name: str
    sections: list[MappingSource]  # 具体段在前（最长前缀优先）
    spec_tables: list[tuple[str, str]] = field(
        default_factory=list
    )  # (spec 文件, 上下文 token)：表格紧邻上文的非空行须含 token
    spec_sections: list[tuple[str, str]] = field(
        default_factory=list
    )  # (spec 文件, 章节 token)：整章（## 标题及子标题）含 token 的“默认”表都算
    spec_code: list[tuple[str, str]] = field(
        default_factory=list
    )  # (spec 文件, struct 名)
    skip_keys: dict[str, str] = field(default_factory=dict)  # 键 → 跳过原因


CONFIGS: list[ConfigCheck] = [
    ConfigCheck(
        name="default.toml",
        sections=[],
        # [app] version 是占位项：CLI --version 用 src/cli/options.cpp 的 kVersion 常量，
        # 目前没有 config 消费者，也没有对应 API 字段/spec 默认值，因此显式跳过。
        skip_keys={
            "version": "app.version 暂无 config 消费者/API 字段（CLI 版本常量为准）"
        },
    ),
    ConfigCheck(
        name="recognition.toml",
        sections=[
            MappingSource(
                path="src/recognition/config.cpp",
                section=("recognition",),
                roots={"options": "RecognizeOptions"},
                overrides={
                    # 可选 hint：TOML 的 string_count 映射到 string_count_hint，无 struct 默认值。
                    "string_count": (
                        "skip",
                        "映射到 optional string_count_hint（无 struct 默认值）",
                    ),
                },
            ),
        ],
        spec_code=[("docs/spec/recognition_spec.md", "RecognizeOptions")],
    ),
    ConfigCheck(
        name="purify.toml",
        sections=[
            MappingSource(
                path="src/purify/config.cpp",
                section=("purify",),
                roots={"options": "PurifyOptions"},
                overrides={
                    # 字符串形式配置：局部变量 domain 解析后赋给 options.stitch_domain。
                    "stitch_domain": ("field", "options", ("stitch_domain",)),
                },
            ),
        ],
        spec_tables=[
            ("docs/spec/purify_spec.md", "purify"),
            ("docs/spec/purify_system_contract_spec.md", "PurifyOptions"),
        ],
        spec_code=[("docs/spec/purify_spec.md", "PurifyOptions")],
    ),
    ConfigCheck(
        name="skeleton.toml",
        sections=[
            MappingSource(
                path="src/skeleton/config.cpp",
                section=("skeleton",),
                roots={"t": "SkeletonThresholds", "options": "SkeletonOptions"},
            ),
        ],
        spec_tables=[("docs/spec/purify_system_contract_spec.md", "SkeletonOptions")],
        spec_code=[("docs/spec/skeleton_spec.md", "SkeletonOptions")],
        # skeleton_spec.md §4.1：按 [skeleton.<module>] 子段分组的逐键默认值表。
        spec_sections=[("docs/spec/skeleton_spec.md", "SkeletonOptions")],
    ),
    ConfigCheck(
        name="measure.toml",
        sections=[
            MappingSource(
                path="src/measure/staff/rest_config.cpp",
                section=("measure", "rests"),
                roots={"global": "Global"},
            ),
            MappingSource(
                path="src/measure/config.cpp",
                section=("measure",),
                roots={"t": "MeasureThresholds", "options": "ReadOptions"},
            ),
        ],
        # measure_spec.md 末尾“配置默认值”章：逐键默认值表（[measure]/[measure.rests] 分组）。
        spec_sections=[("docs/spec/measure_spec.md", "ReadOptions")],
    ),
]

# ---------------------------------------------------------------------------
# TOML 读取
# ---------------------------------------------------------------------------

try:  # Python 3.11+
    import tomllib as _toml  # type: ignore[import-not-found]

    TOML_BACKEND = "tomllib"
except ModuleNotFoundError:  # pragma: no cover - 取决于解释器版本
    try:
        import tomli as _toml  # type: ignore[import-not-found,no-redef]

        TOML_BACKEND = "tomli"
    except ModuleNotFoundError:
        _toml = None
        TOML_BACKEND = ""


class SimpleTomlError(RuntimeError):
    pass


def _strip_comment(text: str) -> str:
    in_string = False
    for index, char in enumerate(text):
        if char == '"':
            in_string = not in_string
        elif char == "#" and not in_string:
            return text[:index]
    return text


def _parse_simple_scalar(raw: str) -> object:
    text = raw.strip()
    if text == "true":
        return True
    if text == "false":
        return False
    if len(text) >= 2 and text[0] == text[-1] == '"':
        return text[1:-1]
    if re.fullmatch(r"-?\d+", text):
        return int(text)
    if re.fullmatch(r"-?\d+\.\d+(?:[eE][+-]?\d+)?", text):
        return float(text)
    raise SimpleTomlError(f"极简 TOML 解析不支持的值: {raw!r}")


def _load_toml_simple(path: Path) -> dict:
    """fallback：只支持本仓库现有的 `[a.b]` 表头 + 标量键值子集。

    遇到数组/内联表/多行值直接报 SimpleTomlError，并把限制写进 stderr（不猜）。
    """
    table: dict = {}
    current = table
    for line_number, raw in enumerate(
        path.read_text(encoding="utf-8").splitlines(), start=1
    ):
        line = _strip_comment(raw).strip()
        if not line:
            continue
        if line.startswith("[") and line.endswith("]"):
            current = table
            for part in line[1:-1].strip().split("."):
                part = part.strip()
                if not part:
                    raise SimpleTomlError(f"{path}:{line_number}: 空表名")
                current = current.setdefault(part, {})
                if not isinstance(current, dict):
                    raise SimpleTomlError(f"{path}:{line_number}: 表名与键冲突 {part}")
            continue
        if "=" not in line:
            raise SimpleTomlError(f"{path}:{line_number}: 不是 key = value: {raw!r}")
        key, value = line.split("=", 1)
        key = key.strip()
        if not key or key in current:
            raise SimpleTomlError(f"{path}:{line_number}: 重复/非法键 {key!r}")
        current[key] = _parse_simple_scalar(value)
    return table


_FALLBACK_NOTED = False


def load_toml(path: Path) -> tuple[dict, str]:
    """返回 (表, 使用的解析后端说明)；解析失败转成 RuntimeError（exit 2）。"""
    global _FALLBACK_NOTED
    if _toml is not None:
        try:
            with path.open("rb") as stream:
                return _toml.load(stream), TOML_BACKEND
        except OSError as error:
            raise RuntimeError(f"读取 TOML 失败: {path}: {error}") from error
        except Exception as error:  # tomllib.TOMLDecodeError / tomli 的同类异常
            raise RuntimeError(f"TOML 解析失败: {path}: {error}") from error
    if not _FALLBACK_NOTED:
        print(
            "note: 无 tomllib/tomli → 使用极简 TOML fallback（仅支持标量键值）",
            file=sys.stderr,
        )
        _FALLBACK_NOTED = True
    return _load_toml_simple(path), "simple-fallback"


def flatten_toml(table: dict) -> list[tuple[tuple[str, ...], str, object]]:
    """展开成 (段路径, 键, 值)；保持 TOML 文档顺序。段键（dict）本身不产出。"""
    entries: list[tuple[tuple[str, ...], str, object]] = []

    def visit(section: tuple[str, ...], mapping: dict) -> None:
        for key, value in mapping.items():
            if isinstance(value, dict):
                visit(section + (key,), value)
            else:
                entries.append((section, key, value))

    visit((), table)
    return entries


# ---------------------------------------------------------------------------
# api.hpp 解析（struct 字段默认值）
# ---------------------------------------------------------------------------


@dataclass
class ApiMember:
    ctype: str
    is_struct: bool
    value: object = None
    has_default: bool = False


@dataclass
class ApiStruct:
    name: str
    members: dict[str, ApiMember] = field(default_factory=dict)


COMMENT_RE = re.compile(r"//.*$")


def _enum_default_to_string(raw: str) -> str | None:
    """`StitchDomain::kOrderedSequence` → "ordered_sequence"；`RowKind::kStaff` → "staff"。"""
    match = re.fullmatch(r"[A-Za-z_]\w*::(k[A-Z]\w*)", raw.strip())
    if not match:
        return None
    name = match.group(1)
    # kOrderedSequence -> ordered_sequence
    name = name.removeprefix("k")
    name = re.sub(r"(?<=[a-z0-9])([A-Z])", r"_\1", name)
    return name.lower()


def parse_cpp_scalar(raw: str) -> tuple[bool, object]:
    """解析 `{...}`/`= ...` 里的默认值；无法解析返回 (False, None)。"""
    text = raw.strip()
    if text in {"true", "false"}:
        return True, text == "true"
    enum_value = _enum_default_to_string(text)
    if enum_value is not None:
        return True, enum_value
    number = text.replace("'", "").replace("_", "")
    number = re.sub(r"[fFuUlL]+$", "", number)
    if re.fullmatch(r"-?\d+", number):
        return True, int(number)
    if re.fullmatch(r"-?\d+\.\d*(?:[eE][+-]?\d+)?|-?\.\d+(?:[eE][+-]?\d+)?", number):
        return True, float(number)
    if len(text) >= 2 and text[0] == text[-1] == '"':
        return True, text[1:-1]
    return False, None


FIELD_WITH_DEFAULT_RE = re.compile(r"^\s*([A-Za-z_]\w*)\s+(\w+)\s*\{([^{}]*)\}\s*;\s*$")
FIELD_PLAIN_RE = re.compile(r"^\s*(bool|int|double|float)\s+(\w+)\s*;\s*$")
PLAIN_MEMBER_RE = re.compile(r"^\s*([A-Za-z_]\w*)\s+(\w+)\s*;\s*$")
STRUCT_START_RE = re.compile(r"\bstruct\s+(\w+)\s*\{")


@functools.cache
def parse_api_header(path: Path) -> dict[str, ApiStruct]:
    """把 api.hpp 里所有 `struct X { ... }`（含嵌套）解析成 {struct 名: 字段表}。

    字段形式：`type name{默认值};`；嵌套 struct 以 `} member;` 收口，成员类型=嵌套 struct 名。
    用行级花括号深度判断 struct 作用域，数组初始化（`std::array<...> x{...};`）不会误闭合。
    """
    source_lines = [
        COMMENT_RE.sub("", line)
        for line in path.read_text(encoding="utf-8").splitlines()
    ]
    struct_names = {
        name for line in source_lines for name in STRUCT_START_RE.findall(line)
    }
    structs: dict[str, ApiStruct] = {}
    stack: list[tuple[ApiStruct, int]] = []  # (struct, struct 体所在的花括号深度)
    depth = 0

    for line in source_lines:
        stripped = line.strip()
        struct_match = STRUCT_START_RE.match(stripped)
        if struct_match:
            stack.append((ApiStruct(name=struct_match.group(1)), depth + 1))
        elif stack:
            current = stack[-1][0]
            match = FIELD_WITH_DEFAULT_RE.match(line)
            if match:
                parsed, value = parse_cpp_scalar(match.group(3))
                current.members[match.group(2)] = ApiMember(
                    ctype=match.group(1),
                    is_struct=False,
                    value=value,
                    has_default=parsed,
                )
            else:
                match = FIELD_PLAIN_RE.match(line)
                if match:
                    current.members[match.group(2)] = ApiMember(
                        ctype=match.group(1), is_struct=False
                    )
                else:
                    match = PLAIN_MEMBER_RE.match(line)
                    if match and match.group(1) in struct_names:
                        current.members[match.group(2)] = ApiMember(
                            ctype=match.group(1), is_struct=True
                        )
        depth += stripped.count("{") - stripped.count("}")
        # 本行闭合了若干层花括号：收口对应 struct，`} member;` 的成员名挂到父 struct。
        while stack and depth < stack[-1][1]:
            struct, _ = stack.pop()
            structs[struct.name] = struct
            member_match = re.search(r"\}\s*(\w+)\s*;\s*$", stripped)
            if member_match and stack:
                stack[-1][0].members[member_match.group(1)] = ApiMember(
                    ctype=struct.name, is_struct=True
                )
    return structs


def resolve_api_default(
    header: Path, struct_name: str, path: tuple[str, ...]
) -> tuple[bool, object, str]:
    structs = parse_api_header(header)
    current = structs.get(struct_name)
    if current is None:
        return False, None, f"api.hpp 无 struct {struct_name}"
    label = struct_name
    for segment in path:
        member = current.members.get(segment)
        if member is None:
            return False, None, f"{label} 无字段 {segment}"
        if member.is_struct:
            current = structs.get(member.ctype)
            if current is None:
                return (
                    False,
                    None,
                    f"api.hpp 无 struct {member.ctype}（{label}.{segment}）",
                )
            label = member.ctype
            continue
        if not member.has_default:
            return False, None, f"{label}.{segment} 无 struct 默认值"
        return True, member.value, ""
    return False, None, f"{struct_name}.{'.'.join(path)} 未解析"


# ---------------------------------------------------------------------------
# config.cpp 映射提取
# ---------------------------------------------------------------------------

JSON_VALUE_CALL_RE = re.compile(
    r"json_value<[^>]*>\(\s*[^,;]+?,\s*\"([A-Za-z_]\w*)\"\s*,\s*(.+?)\)\s*;", re.DOTALL
)
READER_GET_CALL_RE = re.compile(
    r"\.get<[^>]*>\(\s*\"([A-Za-z_]\w*)\"\s*,\s*(.+?)\)\s*;", re.DOTALL
)
TARGET_EXPR_RE = re.compile(r"^([A-Za-z_]\w*)((?:\.\w+)+)$")


def classify_target(expr: str) -> tuple | None:
    match = TARGET_EXPR_RE.match(expr.strip())
    if not match:
        return None
    return ("field", match.group(1), tuple(match.group(2)[1:].split(".")))


def extract_mapping(source: MappingSource) -> dict[str, tuple | None]:
    path = ROOT / source.path
    if not path.is_file():
        raise RuntimeError(f"映射来源不存在: {source.path}")
    text = path.read_text(encoding="utf-8")
    mapping: dict[str, tuple | None] = {}
    for regex in (JSON_VALUE_CALL_RE, READER_GET_CALL_RE):
        for match in regex.finditer(text):
            key = match.group(1)
            if key in mapping:
                continue
            mapping[key] = classify_target(match.group(2))
    for key, override in source.overrides.items():
        mapping[key] = override
    return mapping


def layer_of_source(source: MappingSource) -> str:
    parts = Path(source.path).parts
    return parts[1] if len(parts) >= 3 and parts[0] == "src" else ""


def api_header_for(source: MappingSource) -> Path:
    header = ROOT / "include" / "aiaomr" / layer_of_source(source) / "api.hpp"
    if not header.is_file():
        raise RuntimeError(f"API 头不存在: {header}")
    return header


# ---------------------------------------------------------------------------
# spec 默认值解析（markdown 表格 + 注册 Options 代码块）
# ---------------------------------------------------------------------------


@dataclass
class SpecValue:
    value: object
    source: str  # 例如 "purify_spec.md:235" 或 "purify_spec.md:PurifyOptions"


def clean_cell(text: str) -> str:
    return text.strip().strip("`").strip()


def parse_spec_scalar(text: str) -> tuple[bool, object]:
    raw = clean_cell(text).replace("**", "").strip()
    if not raw or raw in {"—", "-", "N/A", "n/a", "无"}:
        return False, None
    # `0（=4096；P 8192/V 5120 由 CLI 类默认）` → 取括号前的值
    head = re.split(r"[（(]", raw)[0].strip()
    # 字符串默认值（含 enum 名）在去引号前解析：不能剥下划线，否则
    # `"ordered_sequence"` 会被写成 orderedsequence。数值仍允许 1_000 这类分隔符。
    if len(head) >= 2 and head[0] == head[-1] == '"':
        return True, head[1:-1]
    head = head.replace("'", "").replace("_", "").strip()
    if head in {"true", "false"}:
        return True, head == "true"
    if re.fullmatch(r"-?\d+", head):
        return True, int(head)
    if re.fullmatch(r"-?\d+\.\d*(?:[eE][+-]?\d+)?", head):
        return True, float(head)
    return False, None


def split_table_row(line: str) -> list[str]:
    body = line.strip()
    body = body.removeprefix("|")
    body = body.removesuffix("|")
    return [cell.strip() for cell in body.split("|")]


HEADING_RE = re.compile(r"^(#{1,6})\s+(.+?)\s*$")


def heading_scope_matches(lines: list[str], start: int, context_token: str) -> bool:
    """表格 start 所在的 `##` 章节（标题 + 其间子标题）是否含 context_token。

    从表格往上收集 markdown 标题，遇到最近的 `##`（或更高级）标题时停止并一并计入；
    这样 `## 4. SkeletonOptions ...` 章节里按子段拆开的 `#### [skeleton.lines]`
    等表格共享同一章节上下文。
    """
    headings: list[str] = []
    for probe in range(start - 1, -1, -1):
        match = HEADING_RE.match(lines[probe].strip())
        if not match:
            continue
        headings.append(match.group(2))
        if len(match.group(1)) <= 2:
            break
    return context_token.lower() in "\n".join(headings).lower()


def parse_markdown_tables(
    path: Path, context_token: str, section_scope: bool = False
) -> tuple[dict[str, list[SpecValue]], int]:
    """解析表头含“默认”列、且上下文匹配 context_token 的 markdown 表格。

    默认（section_scope=False）要求紧邻上文的非空行含 token（单表参数表口径）；
    section_scope=True 放宽到表格所在 `##` 章节标题/子标题含 token（逐键分组表口径）。
    """
    lines = path.read_text(encoding="utf-8").splitlines()
    found: dict[str, list[SpecValue]] = {}
    tables = 0
    index = 0
    while index < len(lines):
        if not lines[index].strip().startswith("|"):
            index += 1
            continue
        start = index
        rows: list[tuple[int, str]] = []
        while index < len(lines) and lines[index].strip().startswith("|"):
            rows.append((index + 1, lines[index]))
            index += 1
        context = ""
        probe = start - 1
        while probe >= 0 and not lines[probe].strip():
            probe -= 1
        if probe >= 0:
            context = lines[probe]
        matched = context_token.lower() in context.lower()
        if not matched and section_scope:
            matched = heading_scope_matches(lines, start, context_token)
        if not matched:
            continue
        header = split_table_row(rows[0][1])
        default_columns = [i for i, cell in enumerate(header) if "默认" in cell]
        if not default_columns:
            continue
        value_column = default_columns[0]
        tables += 1
        for line_number, row_line in rows[1:]:
            if re.fullmatch(r"\s*\|[-: |]+\|\s*", row_line):
                continue
            cells = split_table_row(row_line)
            if len(cells) <= value_column:
                continue
            key_match = re.search(r"`([^`]+)`", cells[0])
            key = key_match.group(1) if key_match else clean_cell(cells[0])
            if not re.fullmatch(r"[A-Za-z_]\w*", key):
                continue
            ok, value = parse_spec_scalar(cells[value_column])
            if not ok:
                continue
            source = f"{path.name}:{line_number}"
            found.setdefault(key, []).append(SpecValue(value=value, source=source))
    return found, tables


SPEC_FIELD_RE = re.compile(
    r"^\s*(bool|int|double|float)\s+(\w+)\s*(?:\{([^{}]*)\}|=\s*([^;]+?))\s*;\s*$"
)


def parse_spec_code_block(
    path: Path, struct_name: str
) -> tuple[dict[str, list[SpecValue]], int]:
    """解析 ```cpp 代码块里 `struct <struct_name> { ... }` 的标量默认值。"""
    text = path.read_text(encoding="utf-8")
    found: dict[str, list[SpecValue]] = {}
    blocks = 0
    for block_match in re.finditer(r"```(?:cpp|c\+\+)?\s*\n(.*?)```", text, re.DOTALL):
        body = block_match.group(1)
        body_start_line = text.count("\n", 0, block_match.start(1)) + 1
        for struct_match in re.finditer(
            rf"struct\s+{re.escape(struct_name)}\s*\{{", body
        ):
            blocks += 1
            depth = 1
            cursor = struct_match.end()
            while cursor < len(body) and depth > 0:
                if body[cursor] == "{":
                    depth += 1
                elif body[cursor] == "}":
                    depth -= 1
                cursor += 1
            struct_line = body_start_line + body.count("\n", 0, struct_match.start())
            block_body = body[struct_match.end() : cursor - 1]
            for offset, raw_line in enumerate(block_body.splitlines()):
                match = SPEC_FIELD_RE.match(COMMENT_RE.sub("", raw_line))
                if not match:
                    continue
                raw_value = (
                    match.group(3) if match.group(3) is not None else match.group(4)
                )
                ok, value = parse_spec_scalar(raw_value or "")
                if not ok:
                    continue
                source = f"{path.name}:{struct_line + offset}({struct_name})"
                found.setdefault(match.group(2), []).append(
                    SpecValue(value=value, source=source)
                )
    return found, blocks


def collect_spec_defaults(check: ConfigCheck) -> dict[str, list[SpecValue]]:
    merged: dict[str, list[SpecValue]] = {}

    def add(key: str, values: list[SpecValue]) -> None:
        merged.setdefault(key, []).extend(values)

    for registrations, section_scope in (
        (check.spec_tables, False),
        (check.spec_sections, True),
    ):
        for spec_file, token in registrations:
            path = ROOT / spec_file
            if not path.is_file():
                raise RuntimeError(f"spec 文件不存在: {spec_file}")
            found, tables = parse_markdown_tables(path, token, section_scope)
            if tables == 0:
                print(
                    f"note: {spec_file} 中未找到匹配上下文 {token!r} 的“默认”表格"
                    "（覆盖率会降低）",
                    file=sys.stderr,
                )
            for key, values in found.items():
                add(key, values)
    for spec_file, struct_name in check.spec_code:
        path = ROOT / spec_file
        if not path.is_file():
            raise RuntimeError(f"spec 文件不存在: {spec_file}")
        found, blocks = parse_spec_code_block(path, struct_name)
        if blocks == 0:
            print(
                f"note: {spec_file} 中未找到 struct {struct_name} 代码块（覆盖率会降低）",
                file=sys.stderr,
            )
        for key, values in found.items():
            add(key, values)
    return merged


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


def audit_config(check: ConfigCheck, quiet: bool) -> tuple[Stats, list[str]]:
    """返回 (统计, 漂移行列表)；漂移行同时打印。"""
    stats = Stats()
    drift_lines: list[str] = []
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
            line = (
                f"MISMATCH {check.name}:{key}: api=<{api_reason}> "
                f"toml={format_value(toml_value)} spec={format_spec(spec_defaults.get(key, []))}"
            )
            drift_lines.append(line)
            print(line)
            stats.drift += 1
            continue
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
    return stats, drift_lines


def main(argv: list[str]) -> int:
    parser = argparse.ArgumentParser(
        description="检查 configs/*.toml 默认值 = api.hpp 字段默认值 = docs/spec 默认值（只读）"
    )
    parser.add_argument("--quiet", action="store_true", help="只打印 drift/skip 与汇总")
    args = parser.parse_args(argv)

    # configs/*.toml 动态发现：未注册的新 config 必须报错，否则三方检查会静默漏检。
    discovered = sorted(path.name for path in (ROOT / "configs").glob("*.toml"))
    registered = {check.name for check in CONFIGS}
    missing = [name for name in discovered if name not in registered]
    if missing:
        print(
            "ERROR: configs 下存在未注册的 config（请在 tools/check_config_defaults.py 的 "
            f"CONFIGS 中注册映射来源）: {missing}",
            file=sys.stderr,
        )
        return 2

    total = Stats()
    failed = False
    for check in CONFIGS:
        if not (ROOT / "configs" / check.name).is_file():
            print(f"note: configs/{check.name} 不存在，跳过", file=sys.stderr)
            continue
        stats, drift_lines = audit_config(check, args.quiet)
        total.checked += stats.checked
        total.ok += stats.ok
        total.drift += stats.drift
        total.skipped += stats.skipped
        total.spec_covered += stats.spec_covered
        failed = failed or bool(drift_lines)
        print(
            f"summary {check.name}: checked={stats.checked} ok={stats.ok} "
            f"drift={stats.drift} skip={stats.skipped} "
            f"spec_covered={stats.spec_covered}/{stats.checked}"
        )
    print(
        f"summary total: configs={len(CONFIGS)} checked={total.checked} ok={total.ok} "
        f"drift={total.drift} skip={total.skipped} "
        f"spec_covered={total.spec_covered}/{total.checked}"
    )
    if not discovered:
        print("ERROR: configs/*.toml 为空，无可审计对象", file=sys.stderr)
        return 2
    if failed:
        print(
            "FAIL: configs/api.hpp/spec 默认值存在漂移（见上方 MISMATCH）",
            file=sys.stderr,
        )
        return 1
    print("PASS: configs/api.hpp/spec 默认值三方一致")
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main(sys.argv[1:]))
    except (RuntimeError, SimpleTomlError) as error:
        print(f"ERROR: {error}", file=sys.stderr)
        sys.exit(2)
