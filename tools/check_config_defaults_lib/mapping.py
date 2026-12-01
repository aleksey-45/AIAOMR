"""config.cpp 映射提取：TOML 键 -> config.cpp 读取的 API 字段。"""

from __future__ import annotations

import re
from pathlib import Path

from . import ROOT
from .registry import MappingSource

# ---------------------------------------------------------------------------
# config.cpp 映射提取
# ---------------------------------------------------------------------------

JSON_VALUE_CALL_RE = re.compile(
    r"json_value<[^>]*>\(\s*[^,;]+?,\s*\"([A-Za-z_]\w*)\"\s*,\s*(.+?)\)\s*;", re.DOTALL
)
READER_GET_CALL_RE = re.compile(
    r"\.get<[^>]*>\(\s*\"([A-Za-z_]\w*)\"\s*,\s*(.+?)\)\s*;", re.DOTALL
)
# purify/config.cpp 的写法：value<T>(*table, "section", "key", options.field)。
SECTION_VALUE_CALL_RE = re.compile(
    r"value<[^>]*>\(\s*[^,;]+?,\s*\"[A-Za-z_]\w*\"\s*,\s*\"([A-Za-z_]\w*)\"\s*,\s*(.+?)\)\s*;",
    re.DOTALL,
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
    for regex in (JSON_VALUE_CALL_RE, READER_GET_CALL_RE, SECTION_VALUE_CALL_RE):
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
