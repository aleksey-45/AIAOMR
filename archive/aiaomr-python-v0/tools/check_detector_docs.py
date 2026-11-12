"""检测器常量文档守卫（只读）：`docs/detectors.md` 与代码里的固定常量双向一致。

规则：
1. `detectors.md` 里每条 `模块.py::名字` 引用必须能解析（星号 `_X_*` 按前缀匹配）；
2. `score/locate/**` 下的模块级固定常量（`_UPPER`）必须出现在 `detectors.md`；
3. `score/preprofile.py` 的模块级常量（全大写）必须登记且**值一致**：文档里要写
   `` `模块.py::名字`=值 ``，值按代码字面量比较（I4 新增；防止阈值改了文档没改）。

用法：`python tools/check_detector_docs.py`；退出码 0 = 通过。
"""

from __future__ import annotations

import ast
import importlib
import re
import sys
from pathlib import Path
from typing import Any

ROOT = Path(__file__).resolve().parents[1]
SRC = ROOT / "src" / "aiaomr"
DOC = ROOT / "docs" / "detectors.md"

REF = re.compile(r"([A-Za-z0-9_/]+\.py)::([A-Za-z_][A-Za-z0-9_]*)")
CONST = re.compile(r"^(_[A-Z][A-Z0-9_]+)\s*(?::[^=]+)?=", re.M)
SCOPES = ("score/locate",)
#: 需要"值一致"校验的模块（相对 src/aiaomr）：常量取全大写、必须是模块级字面量。
VALUE_SCOPES = ("score/preprofile.py",)
VALUE_NAME = re.compile(r"^[A-Z][A-Z0-9_]*$")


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


def _ast_constants(path: Path) -> dict[str, Any]:
    """模块级全大写、值为字面量的常量 → `{名字: 值}`。"""
    tree = ast.parse(path.read_text(encoding="utf-8"), filename=str(path))
    values: dict[str, Any] = {}
    for node in tree.body:
        targets: list[ast.expr] = []
        if isinstance(node, ast.Assign):
            targets = list(node.targets)
            value_node = node.value
        elif isinstance(node, ast.AnnAssign) and node.value is not None:
            targets = [node.target]
            value_node = node.value
        else:
            continue
        try:
            value = ast.literal_eval(value_node)
        except (ValueError, SyntaxError):
            continue
        for target in targets:
            if isinstance(target, ast.Name) and VALUE_NAME.fullmatch(target.id):
                values[target.id] = value
    return values


def _value_constants() -> dict[str, dict[str, Any]]:
    found: dict[str, dict[str, Any]] = {}
    for scope in VALUE_SCOPES:
        path = SRC / scope
        if path.is_file():
            found[path.name] = _ast_constants(path)
    return found


def _doc_refs(doc_text: str) -> list[tuple[str, str, bool]]:
    refs = []
    for match in REF.finditer(doc_text):
        prefix = doc_text[match.end():match.end() + 1] == "*"
        refs.append((match.group(1), match.group(2), prefix))
    return refs


def _documented(refs: list[tuple[str, str, bool]]) -> dict[str, set[str]]:
    """`{模块文件名: {登记的名字或前缀*}}`。"""
    documented: dict[str, set[str]] = {}
    for file_part, name, prefix in refs:
        if "*" in file_part:
            continue
        base = Path(file_part).name
        documented.setdefault(base, set()).add(name + "*" if prefix else name)
    return documented


def _covered(name: str, documented: set[str]) -> bool:
    return name in documented or any(
        item.endswith("*") and name.startswith(item[:-1]) for item in documented
    )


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


def _literal_values(value: Any) -> tuple[str, ...]:
    """文档里可以写的字面量写法（数字/字符串都认常见写法）。"""
    if isinstance(value, str):
        return (value, repr(value), f'"{value}"')
    return (str(value), repr(value))


def _doc_has_value(doc_text: str, name: str, value: Any) -> bool:
    """文档里是否写了 `` 名字`=值 ``（名字与值之间允许反引号/空白）。"""
    for literal in _literal_values(value):
        pattern = rf"{re.escape(name)}`?\s*=\s*`?{re.escape(literal)}`?"
        if re.search(pattern, doc_text):
            return True
    return False


def _value_problems(doc_text: str, constants: dict[str, dict[str, Any]]) -> tuple[str, ...]:
    """值一致守卫：每个常量的名字要在文档登记，且文档写出的值与代码一致。"""
    documented = _documented(_doc_refs(doc_text))
    problems: list[str] = []
    for module, values in sorted(constants.items()):
        covered = documented.get(module, set())
        for name, value in sorted(values.items()):
            if not _covered(name, covered):
                problems.append(f"detectors.md 缺常量：{module}::{name}")
            elif not _doc_has_value(doc_text, name, value):
                problems.append(
                    f"detectors.md 缺常量值或值不一致：{module}::{name} 代码={value!r}"
                )
    return tuple(problems)


def main() -> int:
    problems: list[str] = []
    doc_text = DOC.read_text(encoding="utf-8")
    refs = _doc_refs(doc_text)
    for file_part, name, prefix in refs:
        problem = _resolve(file_part, name, prefix)
        if problem:
            problems.append(problem)
    documented = _documented(refs)
    for module, names in _code_constants().items():
        if module not in documented:
            problems.append(f"模块里有常量但 detectors.md 没登记该模块：{module}（{sorted(names)[:4]}…）")
            continue
        for name in sorted(names):
            if not _covered(name, documented[module]):
                problems.append(f"detectors.md 缺常量：{module}::{name}")
    problems.extend(_value_problems(doc_text, _value_constants()))
    if problems:
        print("\n".join(problems))
        print(f"共 {len(problems)} 条问题")
        return 1
    print("detectors.md 与代码常量一致")
    return 0


if __name__ == "__main__":
    sys.exit(main())
