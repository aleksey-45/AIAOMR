"""规格交叉引用守卫：`docs/spec-v3.md` 里写成 `模块.py::名字` 的引用必须还能解析。

拆文件时最容易破的契约不是 import，而是规格 §5.2 的"判据/常量在哪个文件"的引用；
这个测试把规格当数据读一遍，机械核对每条引用（`_HEAD_*` 这种通配按前缀匹配）。
"""

from __future__ import annotations

import importlib
import re
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SPEC = ROOT / "docs" / "spec-v3.md"
SRC = ROOT / "src" / "aiaomr"

_REF = re.compile(r"([A-Za-z0-9_/]+\.py)::([A-Za-z_][A-Za-z0-9_]*)")


def _module_of(path: Path) -> str:
    name = ".".join(path.relative_to(ROOT / "src").with_suffix("").parts)
    return name[: -len(".__init__")] if name.endswith(".__init__") else name


def _candidates(file_part: str) -> list[Path]:
    if "/" in file_part:
        direct = SRC / file_part
        return [direct] if direct.exists() else []
    return sorted(SRC.rglob(file_part))


def _has_reference(module, name: str, prefix: bool) -> bool:
    if prefix:
        return any(attr.startswith(name) for attr in dir(module))
    return hasattr(module, name)


def _check(reference: re.Match, text: str) -> str | None:
    file_part, name = reference.group(1), reference.group(2)
    # 规格里 `_HEAD_*` 这种通配会被正则截成 `_HEAD_`；星号紧跟名字时按前缀匹配。
    prefix = text[reference.end() : reference.end() + 1] == "*"
    paths = _candidates(file_part)
    if not paths:
        return f"规格引用的文件不存在：{file_part}::{name}"
    problems = []
    for path in paths:
        try:
            module = importlib.import_module(_module_of(path))
        except Exception as exc:  # noqa: BLE001 - 收集成一条失败信息
            problems.append(f"{file_part} 导入失败：{exc}")
            continue
        if _has_reference(module, name, prefix):
            return None
        problems.append(f"{file_part} 里找不到 {name}{'*' if prefix else ''}")
    return "；".join(problems)


def test_spec_module_references_resolve():
    text = SPEC.read_text(encoding="utf-8")
    failures = [
        problem
        for reference in _REF.finditer(text)
        if (problem := _check(reference, text)) is not None
    ]
    assert failures == [], "\n".join(failures)
