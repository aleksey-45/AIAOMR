"""spec 默认值解析：markdown “默认”表格 + 注册的 Options 代码块。"""

from __future__ import annotations

import re
import sys
from dataclasses import dataclass
from pathlib import Path

from . import ROOT
from .api_parser import COMMENT_RE
from .registry import ConfigCheck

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
