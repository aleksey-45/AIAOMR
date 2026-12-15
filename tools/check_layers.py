#!/usr/bin/env python3
"""层间契约与代码健康静态检查（独立脚本；未接入 ctest `health`，接入归 P2-4）。

检查六类问题：
1) 跨层 include：同时解析 `#include "..."` 与 `<...>`，归一化 `\\`/`/`；支持
   `aiaomr/<layer>/...`、`src/<layer>/...`、`include/...` 与相对路径。每层只能 include
   自己的 public/internal 头 + ALLOWED_LAYER_INCLUDES 允许依赖层的 public 头；禁止
   include 其它层 src/ 内部头；public 头不得 include 内部头。
2) measure 输入契约：measure 源码只能读 MeasureCrop 白名单字段（MEASURE_ALLOWED_FIELDS）
   与 MeasureRow 结构字段（MEASURE_ROW_ALLOWED_FIELDS）。沿参数、别名（`const auto& c =
   crop;`）、指针/引用、`rows[]` 元素与 `for (auto& row : crop.rows)` 数据流追踪；越界读取
   必须显式登记到 CONTRACT_EXEMPTIONS（文件+字段+TODO A4），`--verbose` 逐条报出。纯赋值
   写入（如局部副本 `temp.box = ...`）不算读取，`--verbose` 单独提示。
3) 公共头预算：`include/aiaomr/*/api.hpp` 非空行数 ≤ PUBLIC_HEADER_BUDGETS（D3 不拆头）；
   超预算失败，`--verbose` 输出每头行数/预算。
4) 单文件行数：src/**/*.cpp|hpp 默认 ≤500 行；白名单为空（不允许新增超限文件）。
5) 目录结构：非 tests 目录直接平铺的源文件 ≤MAX_FLAT_SOURCES；禁止只放 1 个源文件且没有
   子目录的“空壳子域”，这类目录应并回父目录。
6) Python 包：python/aiaomr_assess 根目录直接平铺的模块 ≤MAX_FLAT_PY_MODULES；按子域建子包。

现状说明：本工具是只读的 standalone 检查脚本，不构建、不访问网络；health label 与
check_format/check_tidy 的 fail-closed 接入属于 P2-4，当前并未接 ctest。

用法：python tools/check_layers.py [--verbose]；失败 exit 1，成功 exit 0。
"""
from __future__ import annotations

import argparse
import re
import sys
from dataclasses import dataclass, field
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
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

# measure 允许读取的 MeasureCrop 字段（见 include/aiaomr/skeleton/api.hpp 契约注释）。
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
# rows[] 元素（MeasureRow）允许读取的结构字段；页面/全局字段不得经 rows[] 读取。
MEASURE_ROW_ALLOWED_FIELDS = frozenset({"kind", "box", "local_box", "image", "lines"})

# 当前已知的 A4 待迁移越界读取：key=(仓库相对路径, 字段)，value=原因（必须带 TODO A4）。
# 迁移完成后删条目；--verbose 会报「未命中豁免」提示同步清理。
CONTRACT_EXEMPTIONS: dict[tuple[str, str], str] = {
    (
        "src/measure/staff/cross_measure.cpp",
        "page",
    ): "TODO A4：相邻格判定仍读页面编号，待 A4 改投影后删除",
    (
        "src/measure/staff/cross_measure.cpp",
        "system",
    ): "TODO A4：相邻格判定仍读系统编号，待 A4 改投影后删除",
    (
        "src/measure/staff/cross_measure.cpp",
        "box",
    ): "TODO A4：相邻格判定仍读页面坐标框，待 A4 改投影后删除",
}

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

_CONTAINERS = frozenset({"vector", "span", "array", "deque"})
_CROP_KINDS = frozenset({"crop", "crop_ptr"})
_ROW_KINDS = frozenset({"row", "row_ptr"})
_OWNER_KINDS = _CROP_KINDS | _ROW_KINDS
_SEQ_KINDS = frozenset({"crop_seq", "crop_seq_ptr", "row_seq", "row_seq_ptr"})
_SEQ_ELEMENT = {
    "crop_seq": "crop",
    "crop_seq_ptr": "crop_ptr",
    "row_seq": "row",
    "row_seq_ptr": "row_ptr",
}

_KEYWORDS = frozenset(
    {
        "alignas",
        "alignof",
        "and",
        "auto",
        "bool",
        "break",
        "case",
        "catch",
        "char",
        "class",
        "const",
        "constexpr",
        "continue",
        "default",
        "delete",
        "do",
        "double",
        "else",
        "enum",
        "explicit",
        "extern",
        "false",
        "final",
        "float",
        "for",
        "friend",
        "goto",
        "if",
        "inline",
        "int",
        "long",
        "mutable",
        "namespace",
        "new",
        "noexcept",
        "nullptr",
        "operator",
        "override",
        "private",
        "protected",
        "public",
        "register",
        "return",
        "short",
        "signed",
        "sizeof",
        "static",
        "static_assert",
        "struct",
        "switch",
        "template",
        "this",
        "throw",
        "true",
        "try",
        "typedef",
        "typeid",
        "typename",
        "union",
        "unsigned",
        "using",
        "virtual",
        "void",
        "volatile",
        "wchar_t",
        "while",
    }
)
_CONTROL_KEYWORDS = frozenset(
    {"if", "for", "while", "switch", "catch", "return", "sizeof", "decltype", "alignof", "do"}
)

_TOKEN_RE = re.compile(
    r"[A-Za-z_]\w*|::|->|==|!=|<=|>=|&&|\|\||\+=|-=|\*=|/=|%=|&=|\|=|\^=|"
    r"<<=|>>=|<<|>>|\+\+|--|[^\s]"
)
_PAIRS = {"(": ")", "[": "]", "{": "}"}


# ---------------------------------------------------------------------------
# 路径与通用工具
# ---------------------------------------------------------------------------


def _read_text(path: Path) -> str:
    return path.read_text(encoding="utf-8", errors="replace")


def _relative_parts(path: Path, root: Path) -> tuple[str, ...] | None:
    try:
        return path.resolve().relative_to(root.resolve()).parts
    except (ValueError, OSError):
        return None


def _rel(path: Path, root: Path = ROOT) -> str:
    parts = _relative_parts(path, root)
    if parts is None:
        return path.as_posix()
    return "/".join(parts)


def layer_of(path: Path, root: Path = ROOT) -> str | None:
    """src/<layer>/... -> layer；其它路径返回 None。"""
    parts = _relative_parts(path, root)
    if parts is None or len(parts) < 3 or parts[0] != "src":
        return None
    return parts[1]


def public_layer_of(path: Path, root: Path = ROOT) -> str | None:
    """include/aiaomr/<layer>/... -> layer；其它路径返回 None。"""
    parts = _relative_parts(path, root)
    if parts is None or len(parts) < 4:
        return None
    if parts[0] != "include" or parts[1] != "aiaomr":
        return None
    return parts[2]


def _has_tests_part(path: Path, root: Path) -> bool:
    parts = _relative_parts(path, root)
    if parts is None:
        return "tests" in path.parts
    return "tests" in parts


def _allowed_layers(layer: str) -> set[str]:
    return ALLOWED_LAYER_INCLUDES.get(layer, {layer})


# ---------------------------------------------------------------------------
# include 检查
# ---------------------------------------------------------------------------


def _check_internal_include(
    layer: str, source_is_public: bool, target: str, raw: str
) -> str | None:
    if source_is_public:
        return f"public 头 include 了内部头：{raw}"
    if target != layer:
        return f"跨层 include 了其它层内部头：{raw}"
    return None


def _check_include_target(
    path: Path, layer: str, source_is_public: bool, raw: str, root: Path
) -> str | None:
    allowed = _allowed_layers(layer)
    match = AIAOMR_INCLUDE_RE.match(raw)
    if match:
        if match.group(1) not in allowed:
            return f"include 了非允许层 public 头：{raw}"
        return None
    match = SRC_INCLUDE_RE.match(raw)
    if match:
        return _check_internal_include(layer, source_is_public, match.group(1), raw)
    match = PUBLIC_INCLUDE_RE.match(raw)
    if match:
        if match.group(1) not in allowed:
            return f"include 了非允许层 public 头：{raw}"
        return None

    target = Path(raw)
    resolved = target if target.is_absolute() else (path.parent / target)
    try:
        resolved = resolved.resolve()
    except OSError:
        resolved = resolved.absolute()
    try:
        rel = resolved.relative_to(root.resolve())
    except ValueError:
        return f"include 越出仓库：{raw}"
    parts = rel.parts
    if len(parts) >= 3 and parts[0] == "src":
        return _check_internal_include(layer, source_is_public, parts[1], raw)
    if len(parts) >= 4 and parts[0] == "include" and parts[1] == "aiaomr":
        if parts[2] not in allowed:
            return f"include 了非允许层 public 头：{raw}"
        return None
    # 其它：系统头（<vector> 等）、include/ 下非分层头、third_party 等，不检查。
    return None


def check_includes(path: Path, layer: str, root: Path = ROOT) -> list[str]:
    errors: list[str] = []
    rel = _rel(path, root)
    source_is_public = public_layer_of(path, root) is not None
    text = _read_text(path)
    for match in INCLUDE_RE.finditer(text):
        raw = (match.group(1) or match.group(2) or "").strip().replace("\\", "/")
        if not raw:
            continue
        line = text.count("\n", 0, match.start()) + 1
        error = _check_include_target(path, layer, source_is_public, raw, root)
        if error:
            errors.append(f"{rel}:{line}: {error}")
    return errors


# ---------------------------------------------------------------------------
# 公共头预算
# ---------------------------------------------------------------------------


def count_nonblank_lines(path: Path) -> int:
    return sum(1 for line in _read_text(path).splitlines() if line.strip())


def check_public_header_budgets(root: Path = ROOT) -> tuple[list[str], list[str]]:
    """返回 (errors, rows)。预算表是写死的；未登记或缺失的 api.hpp 也报错。"""
    errors: list[str] = []
    rows: list[str] = []
    budgets = PUBLIC_HEADER_BUDGETS
    for rel in sorted(budgets):
        path = root / rel
        budget = budgets[rel]
        if not path.is_file():
            errors.append(f"{rel}: 公共头预算表中的文件不存在（改名/移动前先更新 PUBLIC_HEADER_BUDGETS）")
            continue
        lines = count_nonblank_lines(path)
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
            if rel not in budgets:
                errors.append(f"{rel}: 未登记公共头预算（请在 PUBLIC_HEADER_BUDGETS 登记行数上限）")
    return errors, rows


# ---------------------------------------------------------------------------
# MeasureCrop 契约扫描：轻量 token/作用域分析
# ---------------------------------------------------------------------------


@dataclass
class _Token:
    text: str
    pos: int
    line: int


@dataclass
class _Binding:
    name: str
    kind: str | None  # crop/crop_ptr/row/row_ptr/*_seq/*_seq_ptr，或 None（遮蔽/非目标类型）
    decl_pos: int


@dataclass
class _Scope:
    parent: int | None
    start: int
    end: int
    bindings: list[_Binding] = field(default_factory=list)


@dataclass
class _Access:
    owner: str  # "MeasureCrop" 或 "MeasureRow"
    field: str
    line: int
    is_write: bool


@dataclass
class ContractScan:
    errors: list[str] = field(default_factory=list)
    exemption_rows: list[str] = field(default_factory=list)
    write_only_rows: list[str] = field(default_factory=list)
    hit_exemptions: set[tuple[str, str]] = field(default_factory=set)


def _strip_comments_and_strings(text: str) -> str:
    out: list[str] = []
    i = 0
    n = len(text)
    while i < n:
        ch = text[i]
        nxt = text[i + 1] if i + 1 < n else ""
        if ch == "/" and nxt == "/":
            while i < n and text[i] != "\n":
                out.append(" ")
                i += 1
            continue
        if ch == "/" and nxt == "*":
            out.append("  ")
            i += 2
            while i < n and not (text[i] == "*" and i + 1 < n and text[i + 1] == "/"):
                out.append("\n" if text[i] == "\n" else " ")
                i += 1
            if i < n:
                out.append("  ")
                i += 2
            continue
        if ch in ('"', "'"):
            quote = ch
            out.append(" ")
            i += 1
            while i < n:
                c = text[i]
                if c == "\\" and i + 1 < n:
                    out.append("  ")
                    i += 2
                    continue
                if c == quote:
                    out.append(" ")
                    i += 1
                    break
                out.append("\n" if c == "\n" else " ")
                i += 1
            continue
        out.append(ch)
        i += 1
    return "".join(out)


def _blank_preprocessor_lines(code: str) -> str:
    lines = code.splitlines(keepends=True)
    out: list[str] = []
    in_macro = False
    for line in lines:
        if in_macro or line.lstrip().startswith("#"):
            in_macro = line.rstrip("\r\n").endswith("\\")
            out.append("".join(c if c in "\r\n" else " " for c in line))
        else:
            out.append(line)
    return "".join(out)


def _tokenize(code: str) -> list[_Token]:
    tokens: list[_Token] = []
    line = 1
    last = 0
    for match in _TOKEN_RE.finditer(code):
        line += code.count("\n", last, match.start())
        tokens.append(_Token(match.group(0), match.start(), line))
        last = match.start()
    return tokens


def _is_name_token(text: str) -> bool:
    return text not in _KEYWORDS and bool(re.match(r"^[A-Za-z_]\w*$", text))


def _match_pair(tokens: list[_Token], open_idx: int) -> int | None:
    open_text = tokens[open_idx].text
    close_text = _PAIRS.get(open_text)
    if close_text is None:
        return None
    depth = 0
    for i in range(open_idx, len(tokens)):
        if tokens[i].text == open_text:
            depth += 1
        elif tokens[i].text == close_text:
            depth -= 1
            if depth == 0:
                return i
    return None


def _match_pair_backward(tokens: list[_Token], close_idx: int) -> int | None:
    close_text = tokens[close_idx].text
    open_text = {v: k for k, v in _PAIRS.items()}.get(close_text)
    if open_text is None:
        return None
    depth = 0
    for i in range(close_idx, -1, -1):
        if tokens[i].text == close_text:
            depth += 1
        elif tokens[i].text == open_text:
            depth -= 1
            if depth == 0:
                return i
    return None


def _match_angle(tokens: list[_Token], open_idx: int) -> int | None:
    depth = 0
    for i in range(open_idx, len(tokens)):
        text = tokens[i].text
        if text == "<":
            depth += 1
        elif text == ">":
            depth -= 1
        elif text == ">>":
            depth -= 2
        if depth <= 0 and i > open_idx:
            return i
    return None


def _split_top_level(tokens: list[_Token], sep: str = ",") -> list[list[_Token]]:
    parts: list[list[_Token]] = []
    current: list[_Token] = []
    depth = 0
    angle = 0
    for tok in tokens:
        text = tok.text
        if text in {"(", "[", "{"}:
            depth += 1
        elif text in {")", "]", "}"}:
            depth = max(0, depth - 1)
        elif text == "<":
            angle += 1
        elif text == ">":
            angle = max(0, angle - 1)
        elif text == ">>":
            angle = max(0, angle - 2)
        if text == sep and depth == 0 and angle == 0:
            parts.append(current)
            current = []
        else:
            current.append(tok)
    if current:
        parts.append(current)
    return parts


def _top_level_index(
    tokens: list[_Token], target: str, start: int = 0, track_angle: bool = False
) -> int | None:
    depth = 0
    angle = 0
    for i in range(start, len(tokens)):
        text = tokens[i].text
        if text in {"(", "[", "{"}:
            depth += 1
        elif text in {")", "]", "}"}:
            depth = max(0, depth - 1)
        elif track_angle and text == "<":
            angle += 1
        elif track_angle and text == ">":
            angle = max(0, angle - 1)
        elif track_angle and text == ">>":
            angle = max(0, angle - 2)
        if text == target and depth == 0 and (not track_angle or angle == 0):
            return i
    return None


def _type_kind(type_tokens: list[_Token]) -> str | None:
    for idx, tok in enumerate(type_tokens):
        if tok.text not in {"MeasureCrop", "MeasureRow"}:
            continue
        base = "crop" if tok.text == "MeasureCrop" else "row"
        k = idx - 1
        while k >= 0 and type_tokens[k].text in {"const", "volatile", "::", "skeleton", "aiaomr"}:
            k -= 1
        if (
            k >= 0
            and type_tokens[k].text == "<"
            and k > 0
            and type_tokens[k - 1].text in _CONTAINERS
        ):
            close = _match_angle(type_tokens, k)
            end = close if close is not None else len(type_tokens)
            elem = type_tokens[idx + 1 : end]
            ptr = any(t.text == "*" for t in elem)
            return base + "_seq" + ("_ptr" if ptr else "")
        after = type_tokens[idx + 1 :]
        ptr = any(t.text == "*" for t in after)
        return base + "_ptr" if ptr else base
    return None


def _pointerize(kind: str | None) -> str | None:
    if kind == "crop":
        return "crop_ptr"
    if kind == "row":
        return "row_ptr"
    return None


def _deref(kind: str | None) -> str | None:
    if kind == "crop_ptr":
        return "crop"
    if kind == "row_ptr":
        return "row"
    return None


def _element_of(kind: str | None) -> str | None:
    return _SEQ_ELEMENT.get(kind) if kind is not None else None


def _transition(kind: str, field_name: str) -> str | None:
    if kind in _CROP_KINDS and field_name == "rows":
        return "row_seq"
    return None


def _param_parse(param_tokens: list[_Token]) -> tuple[str, str | None] | None:
    if not param_tokens:
        return None
    cut = _top_level_index(param_tokens, "=", track_angle=True)
    if cut is not None:
        param_tokens = param_tokens[:cut]
    while param_tokens and param_tokens[-1].text == "]":
        depth = 0
        matched = False
        for k in range(len(param_tokens) - 1, -1, -1):
            if param_tokens[k].text == "]":
                depth += 1
            elif param_tokens[k].text == "[":
                depth -= 1
                if depth == 0:
                    param_tokens = param_tokens[:k]
                    matched = True
                    break
        if not matched:
            break
    if not param_tokens:
        return None
    k = len(param_tokens) - 1
    while k >= 0 and param_tokens[k].text in {"&", "&&", "*", "const", "volatile"}:
        k -= 1
    if k < 0:
        return None
    if not _is_name_token(param_tokens[k].text):
        return None
    if k > 0 and param_tokens[k - 1].text == "::":
        return None
    name = param_tokens[k].text
    kind = _type_kind(param_tokens[:k])
    return name, kind


def _looks_like_function_body(tokens: list[_Token], brace_idx: int) -> bool:
    j = brace_idx - 1
    if j < 0:
        return False
    if tokens[j].text == "]":
        return True  # 无参数 lambda：[&] {
    while j >= 0 and tokens[j].text not in {")", ";", "{", "}"}:
        j -= 1
    if j < 0 or tokens[j].text != ")":
        return False
    close_idx = j
    open_idx = _match_pair_backward(tokens, close_idx)
    if open_idx is None or open_idx == 0:
        return False
    before = tokens[open_idx - 1].text
    if before in _CONTROL_KEYWORDS:
        return False
    if not (_is_name_token(before) or before in {"]", ">", "::"}):
        return False
    for k in range(close_idx + 1, brace_idx):
        if tokens[k].text in {";", "="}:
            return False
    return True


def _parse_function_params(tokens: list[_Token], brace_idx: int) -> list[tuple[str, str | None]]:
    if brace_idx <= 0 or tokens[brace_idx - 1].text == "]":
        return []
    j = brace_idx - 1
    while j >= 0 and tokens[j].text not in {")", ";", "{", "}"}:
        j -= 1
    if j < 0 or tokens[j].text != ")":
        return []
    close_idx = j
    open_idx = _match_pair_backward(tokens, close_idx)
    if open_idx is None:
        return []
    params: list[tuple[str, str | None]] = []
    for part in _split_top_level(tokens[open_idx + 1 : close_idx]):
        parsed = _param_parse(part)
        if parsed is not None:
            params.append(parsed)
    return params


def _range_for_name(decl_tokens: list[_Token]) -> str | None:
    if not decl_tokens or any(t.text == "[" for t in decl_tokens):
        return None
    k = len(decl_tokens) - 1
    while k >= 0 and decl_tokens[k].text in {"&", "&&", "*", "const", "volatile"}:
        k -= 1
    if k < 0 or not _is_name_token(decl_tokens[k].text):
        return None
    if k > 0 and decl_tokens[k - 1].text == "::":
        return None
    return decl_tokens[k].text


def _find_range_colon(tokens: list[_Token], open_idx: int, close_idx: int) -> int | None:
    depth = 0
    for i in range(open_idx + 1, close_idx):
        text = tokens[i].text
        if text in {"(", "[", "{"}:
            depth += 1
        elif text in {")", "]", "}"}:
            depth = max(0, depth - 1)
        elif text == ":" and depth == 0:
            return i
    return None


class _Analyzer:
    def __init__(self, tokens: list[_Token]) -> None:
        self.tokens = tokens
        self.scopes: list[_Scope] = [_Scope(parent=None, start=-1, end=len(tokens), bindings=[])]
        self.scope_at: list[int] = [0] * len(tokens)
        self._build_scopes()

    def _lookup(self, scope_id: int | None, name: str, pos: int) -> str | None:
        sid = scope_id
        while sid is not None:
            best: _Binding | None = None
            for binding in self.scopes[sid].bindings:
                if (
                    binding.name == name
                    and binding.decl_pos <= pos
                    and (best is None or binding.decl_pos >= best.decl_pos)
                ):
                    best = binding
            if best is not None:
                return best.kind
            sid = self.scopes[sid].parent
        return None

    def _bind(self, scope_id: int, name: str, kind: str | None, pos: int) -> None:
        self.scopes[scope_id].bindings.append(_Binding(name, kind, pos))

    def _build_scopes(self) -> None:
        tokens = self.tokens
        stack = [0]
        paren_depth = 0
        paren_stack: list[int] = []
        for i, tok in enumerate(tokens):
            text = tok.text
            if text == "(":
                paren_depth += 1
            elif text == ")":
                paren_depth = max(0, paren_depth - 1)
            if text == "{":
                parent = stack[-1]
                params = (
                    _parse_function_params(tokens, i)
                    if _looks_like_function_body(tokens, i)
                    else []
                )
                scope = _Scope(parent=parent, start=i, end=len(tokens))
                for name, kind in params:
                    scope.bindings.append(_Binding(name, kind, i))
                self.scopes.append(scope)
                stack.append(len(self.scopes) - 1)
                paren_stack.append(paren_depth)
                paren_depth = 0
                self.scope_at[i] = stack[-1]
                continue
            if text == "}":
                if len(stack) > 1:
                    sid = stack.pop()
                    self.scopes[sid].end = i
                    paren_depth = paren_stack.pop()
                self.scope_at[i] = stack[-1]
                continue
            self.scope_at[i] = stack[-1]
            scope_id = stack[-1]
            if text == "for":
                self._handle_for(i, scope_id)
            elif text == "auto":
                self._handle_auto(i, scope_id)
            elif text in {"MeasureCrop", "MeasureRow"} and paren_depth == 0:
                self._handle_typed_decl(i, scope_id)

    # -- declaration handlers -------------------------------------------------

    def _handle_typed_decl(self, i: int, scope_id: int) -> None:
        tokens = self.tokens
        base = "crop" if tokens[i].text == "MeasureCrop" else "row"
        k = i - 1
        while k >= 0 and tokens[k].text in {"const", "volatile", "::", "skeleton", "aiaomr"}:
            k -= 1
        if (
            k >= 0
            and tokens[k].text == "<"
            and k > 0
            and tokens[k - 1].text in _CONTAINERS
        ):
            close = _match_angle(tokens, k)
            if close is None:
                return
            elem_ptr = any(t.text == "*" for t in tokens[i + 1 : close])
            kind = base + "_seq" + ("_ptr" if elem_ptr else "")
            j = close + 1
            while j < len(tokens) and tokens[j].text in {"const", "&", "&&"}:
                j += 1
            if j >= len(tokens) or not _is_name_token(tokens[j].text):
                return
            if j + 1 < len(tokens) and tokens[j + 1].text == "(":
                return  # 函数返回类型
            self._bind(scope_id, tokens[j].text, kind, j)
            return
        ptr = False
        j = i + 1
        while j < len(tokens) and tokens[j].text in {"const", "volatile", "*", "&", "&&"}:
            if tokens[j].text == "*":
                ptr = True
            j += 1
        if j >= len(tokens) or not _is_name_token(tokens[j].text):
            return
        if j + 1 < len(tokens) and tokens[j + 1].text == "(":
            return  # 函数声明/定义的返回类型
        kind = base + "_ptr" if ptr else base
        self._bind(scope_id, tokens[j].text, kind, j)
        # 简单多声明符：MeasureCrop a, b;
        end = j
        while (
            end + 2 < len(tokens)
            and tokens[end + 1].text == ","
            and _is_name_token(tokens[end + 2].text)
        ):
            self._bind(scope_id, tokens[end + 2].text, kind, end + 2)
            end += 2

    def _handle_auto(self, i: int, scope_id: int) -> None:
        tokens = self.tokens
        j = i + 1
        while j < len(tokens) and tokens[j].text in {"const", "volatile", "*", "&", "&&"}:
            j += 1
        if j >= len(tokens) or not _is_name_token(tokens[j].text):
            return
        name_idx = j
        if j + 1 >= len(tokens) or tokens[j + 1].text != "=":
            return
        start = j + 2
        depth = 0
        end = start
        while end < len(tokens):
            text = tokens[end].text
            if text in {"(", "[", "{"}:
                depth += 1
            elif text in {")", "]", "}"}:
                if depth == 0:
                    break
                depth -= 1
            elif depth == 0 and text in {";", ","}:
                break
            end += 1
        kind = self._infer_expr(start, end, name_idx, scope_id)
        self._bind(scope_id, tokens[name_idx].text, kind, name_idx)

    def _handle_for(self, i: int, scope_id: int) -> None:
        tokens = self.tokens
        if i + 1 >= len(tokens) or tokens[i + 1].text != "(":
            return
        open_idx = i + 1
        close_idx = _match_pair(tokens, open_idx)
        if close_idx is None:
            return
        colon = _find_range_colon(tokens, open_idx, close_idx)
        if colon is None:
            return
        decl = tokens[open_idx + 1 : colon]
        name = _range_for_name(decl)
        if name is None:
            return
        seq_kind = self._infer_expr(colon + 1, close_idx, i, scope_id)
        explicit = _type_kind(decl)
        if explicit in _OWNER_KINDS:
            kind: str | None = explicit
        elif seq_kind in _SEQ_KINDS:
            kind = _element_of(seq_kind)
        else:
            kind = None
        self._bind(scope_id, name, kind, i)

    # -- expression type inference -------------------------------------------

    def _infer_expr(self, start: int, end: int, pos: int, scope_id: int) -> str | None:
        tokens = self.tokens
        while (
            end - start >= 2
            and tokens[start].text == "("
            and _match_pair(tokens, start) == end - 1
        ):
            start += 1
            end -= 1
        if start >= end:
            return None
        first = tokens[start].text
        if first == "&":
            return _pointerize(self._infer_expr(start + 1, end, pos, scope_id))
        if first == "*":
            return _deref(self._infer_expr(start + 1, end, pos, scope_id))
        if first == "(":
            close = _match_pair(tokens, start)
            if close is None or close >= end:
                return None
            inner_start = start + 1
            if inner_start < close and tokens[inner_start].text == "*":
                kind = _deref(self._infer_expr(inner_start + 1, close, pos, scope_id))
            else:
                kind = self._infer_expr(inner_start, close, pos, scope_id)
            if kind is None:
                return None
            return self._consume_postfix(close + 1, end, kind, pos, scope_id)
        if not _is_name_token(first):
            return None
        kind = self._lookup(scope_id, first, pos)
        if kind is None:
            return None
        return self._consume_postfix(start + 1, end, kind, pos, scope_id)

    def _consume_postfix(
        self, start: int, end: int, kind: str, pos: int, scope_id: int
    ) -> str | None:
        tokens = self.tokens
        i = start
        while i < end:
            text = tokens[i].text
            if text in {".", "->"} and i + 1 < end and _is_name_token(tokens[i + 1].text):
                field_name = tokens[i + 1].text
                if i + 2 < end and tokens[i + 2].text == "(":
                    if kind in _SEQ_KINDS and field_name in {"at", "front", "back", "data"}:
                        close = _match_pair(tokens, i + 2)
                        if close is None or close >= end:
                            return None
                        if field_name == "data":
                            kind = _pointerize(_element_of(kind))
                        else:
                            kind = _element_of(kind)
                        if kind is None:
                            return None
                        i = close + 1
                        continue
                    return None
                if kind in _CROP_KINDS and field_name == "rows":
                    kind = "row_seq"
                    i += 2
                    continue
                return None
            if text == "[":
                if kind in _SEQ_KINDS:
                    next_kind = _element_of(kind)
                else:
                    next_kind = _deref(kind)
                if next_kind is None:
                    return None
                close = _match_pair(tokens, i)
                if close is None or close >= end:
                    return None
                kind = next_kind
                i = close + 1
                continue
            return None
        return kind

    # -- field access scan ----------------------------------------------------

    def scan_accesses(self) -> list[_Access]:
        tokens = self.tokens
        accesses: list[_Access] = []
        for i, tok in enumerate(tokens):
            if not _is_name_token(tok.text):
                continue
            if i > 0 and tokens[i - 1].text in {".", "->", "::"}:
                continue  # 成员名/限定名，不是独立变量引用
            scope_id = self.scope_at[i] if i < len(self.scope_at) else 0
            kind = self._lookup(scope_id, tok.text, i)
            if kind not in _OWNER_KINDS and kind not in _SEQ_KINDS:
                continue
            if (
                i >= 2
                and tokens[i - 1].text == "*"
                and tokens[i - 2].text == "("
                and i + 1 < len(tokens)
                and tokens[i + 1].text == ")"
                and kind in _OWNER_KINDS
            ):
                start = i + 2
                # (*ptr) 解引用；对值/引用类型也按同类型处理（fixture 容错，实际代码不会这样写）。
                start_kind = _deref(kind) if kind in {"crop_ptr", "row_ptr"} else kind
                self._parse_chain(start, start_kind, accesses)
            else:
                self._parse_chain(i + 1, kind, accesses)
        return accesses

    def _parse_chain(self, start: int, kind: str | None, accesses: list[_Access]) -> None:
        tokens = self.tokens
        i = start
        while i < len(tokens) and kind is not None:
            text = tokens[i].text
            if text in {".", "->"} and i + 1 < len(tokens) and _is_name_token(tokens[i + 1].text):
                field_tok = tokens[i + 1]
                field_name = field_tok.text
                if i + 2 < len(tokens) and tokens[i + 2].text == "(":
                    if kind in _SEQ_KINDS and field_name in {"at", "front", "back", "data"}:
                        close = _match_pair(tokens, i + 2)
                        if close is None:
                            return
                        if field_name == "data":
                            kind = _pointerize(_element_of(kind))
                        else:
                            kind = _element_of(kind)
                        i = close + 1
                        continue
                    return
                if kind in _OWNER_KINDS:
                    is_write = i + 2 < len(tokens) and tokens[i + 2].text == "="
                    owner = "MeasureCrop" if kind in _CROP_KINDS else "MeasureRow"
                    accesses.append(_Access(owner, field_name, field_tok.line, is_write))
                    kind = _transition(kind, field_name)
                    i += 2
                    continue
                return
            if text == "[":
                if kind in _SEQ_KINDS:
                    next_kind = _element_of(kind)
                else:
                    next_kind = _deref(kind)
                if next_kind is None:
                    return
                close = _match_pair(tokens, i)
                if close is None:
                    return
                kind = next_kind
                i = close + 1
                continue
            return


def analyze_measure_contract(
    path: Path,
    root: Path = ROOT,
    exemptions: dict[tuple[str, str], str] | None = None,
) -> ContractScan:
    scan = ContractScan()
    if _has_tests_part(path, root):
        return scan
    if exemptions is None:
        exemptions = CONTRACT_EXEMPTIONS
    rel = _rel(path, root)
    text = _read_text(path)
    code = _strip_comments_and_strings(text)
    code = _blank_preprocessor_lines(code)
    tokens = _tokenize(code)
    if not tokens:
        return scan
    accesses = _Analyzer(tokens).scan_accesses()
    seen_errors: set[tuple[str, int, str, str]] = set()
    seen_exemptions: set[tuple[str, int, str, str]] = set()
    seen_writes: set[tuple[str, int, str, str]] = set()
    for access in accesses:
        if access.owner == "MeasureCrop":
            allowed = access.field in MEASURE_ALLOWED_FIELDS
            error_tail = (
                f"measure 读取了契约外 MeasureCrop 字段 '{access.field}'"
                "（新增输入必须先登记到 measure/api.hpp 与 MEASURE_ALLOWED_FIELDS；"
                "A4 待迁移的已知越界登记在 CONTRACT_EXEMPTIONS）"
            )
        else:
            allowed = access.field in MEASURE_ROW_ALLOWED_FIELDS
            error_tail = (
                f"measure 读取了契约外 MeasureRow 字段 '{access.field}'"
                "（rows[] 元素只允许 MEASURE_ROW_ALLOWED_FIELDS；"
                "不得经 rows[] 读取页面/全局字段）"
            )
        if allowed:
            continue
        key = (rel, access.line, access.owner, access.field)
        if access.is_write:
            if key not in seen_writes:
                seen_writes.add(key)
                scan.write_only_rows.append(
                    f"{rel}:{access.line}: {access.owner}.{access.field}"
                    "（纯赋值写入局部副本，不计为读取）"
                )
            continue
        exempt_key = (rel, access.field)
        if exempt_key in exemptions:
            scan.hit_exemptions.add(exempt_key)
            if key not in seen_exemptions:
                seen_exemptions.add(key)
                scan.exemption_rows.append(
                    f"{rel}:{access.line}: {access.owner}.{access.field}"
                    f"（{exemptions[exempt_key]}）"
                )
            continue
        if key not in seen_errors:
            seen_errors.add(key)
            scan.errors.append(f"{rel}:{access.line}: {error_tail}")
    return scan


def check_measure_contract(
    path: Path,
    root: Path = ROOT,
    exemptions: dict[tuple[str, str], str] | None = None,
) -> list[str]:
    return analyze_measure_contract(path, root, exemptions).errors


# ---------------------------------------------------------------------------
# 行数、目录结构与 Python 包
# ---------------------------------------------------------------------------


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
        if not directory.is_dir():
            continue
        if _has_tests_part(directory, root):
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
        msg = (
            f"{_rel(py_pkg, root)}: 直接平铺 {len(modules)} 个模块 > "
            f"{MAX_FLAT_PY_MODULES}；请按子域建子包"
        )
        return [msg]
    return []


# ---------------------------------------------------------------------------
# 汇总与入口
# ---------------------------------------------------------------------------


@dataclass
class CheckReport:
    errors: list[str] = field(default_factory=list)
    budget_rows: list[str] = field(default_factory=list)
    exemption_rows: list[str] = field(default_factory=list)
    write_only_rows: list[str] = field(default_factory=list)
    stale_exemptions: list[str] = field(default_factory=list)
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
            # 测试可以用上游层 public API 构造真实输入（端到端诊断），测的是被测层契约。
            if not _has_tests_part(path, root):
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
        description="层间契约、MeasureCrop 白名单、公共头预算与代码健康静态检查（只读）"
    )
    parser.add_argument("--verbose", action="store_true")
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
            "层契约、行数、目录结构、公共头预算均通过"
        )
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
