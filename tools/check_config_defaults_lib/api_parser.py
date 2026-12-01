"""api.hpp 解析：struct 字段默认值与字段路径解析。"""

from __future__ import annotations

import functools
import re
from dataclasses import dataclass, field
from pathlib import Path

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
