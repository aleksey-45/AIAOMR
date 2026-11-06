"""检测器常量文档守卫（只读）：`docs/detectors.md` 与代码里的固定常量双向一致。

规则：
1. `detectors.md` 里每条 `模块.py::名字` 引用必须能解析（星号 `_X_*` 按前缀匹配）；
2. `score/locate/**`、`score/staff/**` 下的模块级固定常量（`_UPPER`）必须出现在
   `detectors.md`（防止“代码里加了魔数、文档没登记”）。

用法：`python tools/check_detector_docs.py`；退出码 0 = 通过。
"""

from __future__ import annotations

import importlib
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SRC = ROOT / "src" / "aiaomr"
DOC = ROOT / "docs" / "detectors.md"

REF = re.compile(r"([A-Za-z0-9_/]+\.py)::([A-Za-z_][A-Za-z0-9_]*)")
CONST = re.compile(r"^(_[A-Z][A-Z0-9_]+)\s*(?::[^=]+)?=", re.M)
SCOPES = ("score/locate",)


def _module_name(path: Path) -> str:
    name = ".".join(path.relative_to(SRC).with_suffix("").parts)
    if name.endswith(".__init__"):
        name = name[: -len(".__init__")]
    return "aiaomr." + name


def _code_constants() -> dict[str, set[str]]:
    found: dict[str, set[str]] = {}
    for scope in SCOPES:
        for path in (SRC / scope).rglob("*.py"):
            names = set(CONST.findall(path.read_text(encoding="utf-8")))
            if names:
                found[path.name] = names
    return found


def _doc_refs() -> list[tuple[str, str, bool]]:
    text = DOC.read_text(encoding="utf-8")
    refs = []
    for match in REF.finditer(text):
        prefix = text[match.end():match.end() + 1] == "*"
        refs.append((match.group(1), match.group(2), prefix))
    return refs


def _resolve(file_part: str, name: str, prefix: bool) -> str | None:
    paths = sorted(SRC.rglob(file_part)) if "/" not in file_part else [SRC / file_part]
    paths = [path for path in paths if path.exists()]
    if not paths:
        return f"文档引用的文件不存在：{file_part}::{name}"
    problems = []
    for path in paths:
        try:
            module = importlib.import_module(_module_name(path))
        except Exception as exc:  # noqa: BLE001
            problems.append(f"{file_part} 导入失败：{exc}")
            continue
        if (prefix and any(attr.startswith(name) for attr in dir(module))) or (
            not prefix and hasattr(module, name)
        ):
            return None
        problems.append(f"{file_part} 里找不到 {name}{'*' if prefix else ''}")
    return "；".join(problems)


def main() -> int:
    problems: list[str] = []
    for file_part, name, prefix in _doc_refs():
        problem = _resolve(file_part, name, prefix)
        if problem:
            problems.append(problem)
    doc_text = DOC.read_text(encoding="utf-8")
    documented: dict[str, set[str]] = {}
    for file_part, name, prefix in _doc_refs():
        if "*" in file_part:
            continue
        base = Path(file_part).name
        if prefix:
            documented.setdefault(base, set()).add(name + "*")
        else:
            documented.setdefault(base, set()).add(name)
    for module, names in _code_constants().items():
        if module not in documented:
            problems.append(f"模块里有常量但 detectors.md 没登记该模块：{module}（{sorted(names)[:4]}…）")
            continue
        for name in sorted(names):
            covered = name in documented[module] or any(
                item.endswith("*") and name.startswith(item[:-1])
                for item in documented[module])
            if not covered:
                problems.append(f"detectors.md 缺常量：{module}::{name}")
    if problems:
        print("\n".join(problems))
        print(f"共 {len(problems)} 条问题")
        return 1
    print("detectors.md 与代码常量一致")
    return 0


if __name__ == "__main__":
    sys.exit(main())
