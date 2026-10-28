"""代码预算体检：行长、函数长、注释占比、跨模块私有 import。

这份脚本是 `tests/test_code_budget.py` 的唯一口径来源，也可以单独跑：

    .venv/Scripts/python.exe tools/code_health.py

有违规时退出码为 1，终端上按"违规类型 + 文件 + 实测值"逐条列出。预算是硬门槛，
不是建议值：

- 源文件 ≤ 400 行：一个文件只承担一个关注点；超了就拆成 facade + 实现模块。
- 单函数 ≤ 100 行：函数是耦合的最小单位，超过 100 行通常说明它混了多件事。
- 注释 + docstring 行 / 非空行 ≤ 25%：知识该进 docs，代码里只留"为什么"。
- 源码里不许跨模块 import 私有名（下划线开头）：私有名就是模块内部约定，
  跨模块用说明边界没切干净，应该抽成公共模块。
"""

from __future__ import annotations

import ast
import io
import sys
import tokenize
from dataclasses import dataclass, field
from pathlib import Path

#: 单个源文件的行数上限（物理行，含空行）。
MAX_FILE_LINES = 400
#: 单个函数的行数上限（从 def 行到最后一个语句行，含 docstring）。
MAX_FUNCTION_LINES = 100
#: 注释 + docstring 行占非空行的比例上限。
MAX_COMMENT_RATIO = 0.25
#: 非空行少于这个数的文件不查注释比例：几行的 `__init__` 全是 docstring 也算 100%，
#: 拿比例卡它没有意义；这类文件只查行长。
MIN_NONBLANK_FOR_RATIO = 20
#: 规格 §5.2 的固化入口（facade）标记：这些模块只做 re-export，允许出现 `_X = impl._X`
#: 这种跨模块私有访问（spec 的路径锚点钉在 facade 上）。标记必须写进文件源码。
FACADE_MARKER = "code-health: facade-reexports"

#: 只对源码树查行长、函数长与私有 import（产品代码的边界要求）。
SOURCE_ROOT = "src/aiaomr"
#: 注释比例查全部项目 Python：测试和工具也是要人读的代码。
RATIO_ROOTS = ("src/aiaomr", "tests", "tools", "scripts")

#: 历史归档目录不进预算：`legacy/` 是废弃代码，只作参考。
SKIP_DIRS = {"__pycache__", "node_modules", ".venv", "legacy", ".git", "build", "dist"}

REPO_ROOT = Path(__file__).resolve().parents[1]


@dataclass
class FileStats:
    """一个 Python 文件的体检结果。"""

    path: Path
    total_lines: int
    nonblank_lines: int
    comment_lines: int
    docstring_lines: int
    functions: list[tuple[str, int, int]] = field(default_factory=list)
    private_imports: list[tuple[int, str, str]] = field(default_factory=list)
    private_attributes: list[tuple[int, str, str]] = field(default_factory=list)

    @property
    def annotation_lines(self) -> int:
        """注释行 + docstring 行的总数（同一条物理行最多算一次）。"""
        return self.comment_lines + self.docstring_lines

    @property
    def comment_ratio(self) -> float:
        if self.nonblank_lines == 0:
            return 0.0
        return self.annotation_lines / self.nonblank_lines


def _iter_python_files(root: Path) -> list[Path]:
    files: list[Path] = []
    for path in sorted(root.rglob("*.py")):
        if any(part in SKIP_DIRS for part in path.parts):
            continue
        files.append(path)
    return files


def _module_name(path: Path, root: Path) -> str | None:
    """文件对应的绝对模块名（`src/` 不作为包名的一部分）；不在源码树下返回 None。

    必须相对仓库根算：传绝对路径进来时，`path.parts` 的开头是盘符，不能靠"剥离开头的 src"。
    """
    try:
        parts = list(path.resolve().relative_to(Path(root).resolve()).with_suffix("").parts)
    except ValueError:
        return None
    if parts and parts[0] == "src":
        parts = parts[1:]
    if parts and parts[-1] == "__init__":
        parts.pop()
    return ".".join(parts) if parts else None


def _docstring_lines(tree: ast.AST) -> int:
    """模块/类/函数 docstring 占的物理行数。"""
    total = 0
    for node in ast.walk(tree):
        if not isinstance(node, (ast.Module, ast.ClassDef, ast.FunctionDef, ast.AsyncFunctionDef)):
            continue
        body = getattr(node, "body", [])
        if not body:
            continue
        first = body[0]
        if not isinstance(first, ast.Expr):
            continue
        value = first.value
        if isinstance(value, ast.Constant) and isinstance(value.value, str):
            total += first.end_lineno - first.lineno + 1
    return total


def _comment_lines(source: str) -> int:
    try:
        tokens = tokenize.generate_tokens(io.StringIO(source).readline)
        return sum(1 for token in tokens if token.type == tokenize.COMMENT)
    except (tokenize.TokenError, IndentationError):
        return 0


def _private_imports(tree: ast.AST, path: Path, root: Path) -> list[tuple[int, str, str]]:
    """源码里跨模块 import 私有名的位置：`(行号, 被 import 的模块, 私有名)`。"""
    module = _module_name(path, root)
    if module is None or not module.startswith("aiaomr"):
        return []
    package = module if path.name == "__init__.py" else module.rsplit(".", 1)[0]
    found: list[tuple[int, str, str]] = []
    for node in ast.walk(tree):
        if not isinstance(node, ast.ImportFrom):
            continue
        if node.level:
            base = package.split(".")
            base = base[: len(base) - (node.level - 1)]
            target = ".".join(base + ([node.module] if node.module else []))
        else:
            target = node.module or ""
        if target == module or not target.startswith("aiaomr"):
            continue
        for alias in node.names:
            if alias.name.startswith("_") and alias.name != "__future__":
                found.append((node.lineno, target, alias.name))
    return found


def _private_attributes(
    tree: ast.AST, path: Path, root: Path
) -> list[tuple[int, str, str]]:
    """跨模块读私有属性（`mod._name`）的位置：属性访问绕过 ImportFrom 检查，同样算违规。"""
    module = _module_name(path, root)
    if module is None or not module.startswith("aiaomr"):
        return []
    package = module if path.name == "__init__.py" else module.rsplit(".", 1)[0]
    modules: dict[str, str] = {}
    for node in ast.walk(tree):
        if isinstance(node, ast.Import):
            for alias in node.names:
                bound = alias.asname or alias.name.split(".")[0]
                modules[bound] = alias.name if alias.asname else alias.name.split(".")[0]
        elif isinstance(node, ast.ImportFrom) and node.level and node.module is None:
            # `from . import align as _align`：绑定的是子模块。
            base = package.split(".")
            base = base[: len(base) - (node.level - 1)]
            for alias in node.names:
                if alias.name != "*":
                    modules[alias.asname or alias.name] = ".".join(base + [alias.name])
    found: list[tuple[int, str, str]] = []
    for node in ast.walk(tree):
        if not isinstance(node, ast.Attribute):
            continue
        attr = node.attr
        if not attr.startswith("_") or attr.startswith("__"):
            continue
        if not isinstance(node.value, ast.Name):
            continue
        target = modules.get(node.value.id)
        if target is None or target == module:
            continue
        found.append((node.lineno, target, attr))
    return found


def file_stats(path: Path, root: Path | None = None) -> FileStats:
    source = path.read_text(encoding="utf-8")
    lines = source.splitlines()
    nonblank = sum(1 for line in lines if line.strip())
    stats = FileStats(
        path=path,
        total_lines=len(lines),
        nonblank_lines=nonblank,
        comment_lines=_comment_lines(source),
        docstring_lines=0,
    )
    try:
        tree = ast.parse(source, filename=str(path))
    except SyntaxError:
        return stats
    stats.docstring_lines = _docstring_lines(tree)
    stats.functions = sorted(
        (
            (node.name, node.lineno, node.end_lineno - node.lineno + 1)
            for node in ast.walk(tree)
            if isinstance(node, (ast.FunctionDef, ast.AsyncFunctionDef))
        ),
        key=lambda item: item[2],
        reverse=True,
    )
    if root is not None:
        stats.private_imports = _private_imports(tree, path, root)
        if FACADE_MARKER not in source:
            stats.private_attributes = _private_attributes(tree, path, root)
    return stats


def _relative(path: Path, root: Path) -> str:
    try:
        return path.relative_to(root).as_posix()
    except ValueError:
        return path.as_posix()


def violations(root: Path = REPO_ROOT) -> list[str]:
    """扫一遍仓库，返回全部预算违规说明；合规时返回空列表。"""
    root = Path(root)
    problems: list[str] = []
    source_files = _iter_python_files(root / SOURCE_ROOT) if (root / SOURCE_ROOT).is_dir() else []
    for path in source_files:
        stats = file_stats(path, root)
        rel = _relative(path, root)
        if stats.total_lines > MAX_FILE_LINES:
            problems.append(
                f"{rel}: {stats.total_lines} 行，超过源文件上限 {MAX_FILE_LINES} 行"
            )
        for name, lineno, length in stats.functions:
            if length > MAX_FUNCTION_LINES:
                problems.append(
                    f"{rel}:{lineno}: 函数 {name} 有 {length} 行，"
                    f"超过单函数上限 {MAX_FUNCTION_LINES} 行"
                )
        for lineno, target, name in stats.private_imports:
            problems.append(
                f"{rel}:{lineno}: 跨模块 import 私有名 {name}（来自 {target}）；"
                "抽成公共模块或改成公共名"
            )
        for lineno, target, name in stats.private_attributes:
            problems.append(
                f"{rel}:{lineno}: 跨模块访问私有名 {name}（来自 {target}）；"
                "抽成公共模块或改成公共名"
            )

    ratio_files: list[Path] = []
    for relative_root in RATIO_ROOTS:
        candidate = root / relative_root
        if candidate.is_dir():
            ratio_files.extend(_iter_python_files(candidate))
    for path in ratio_files:
        stats = file_stats(path, root)
        if stats.nonblank_lines < MIN_NONBLANK_FOR_RATIO:
            continue
        if stats.comment_ratio > MAX_COMMENT_RATIO + 1e-9:
            rel = _relative(path, root)
            problems.append(
                f"{rel}: 注释+docstring {stats.annotation_lines} 行 / 非空 "
                f"{stats.nonblank_lines} 行 = {stats.comment_ratio:.1%}，"
                f"超过上限 {MAX_COMMENT_RATIO:.0%}"
            )
    return problems


def _print_report(root: Path = REPO_ROOT) -> int:
    root = Path(root)
    source_files = _iter_python_files(root / SOURCE_ROOT) if (root / SOURCE_ROOT).is_dir() else []
    stats = [file_stats(path, root) for path in source_files]
    by_lines = sorted(stats, key=lambda item: item.total_lines, reverse=True)[:8]
    by_ratio = sorted(
        (item for item in stats if item.nonblank_lines >= MIN_NONBLANK_FOR_RATIO),
        key=lambda item: item.comment_ratio,
        reverse=True,
    )[:8]
    print(f"== 源码文件行长 Top {len(by_lines)}（上限 {MAX_FILE_LINES}）==")
    for item in by_lines:
        print(f"  {item.total_lines:>4} 行  {_relative(item.path, root)}")
    print(f"== 源码注释占比 Top {len(by_ratio)}（上限 {MAX_COMMENT_RATIO:.0%}，"
          f"非空行 < {MIN_NONBLANK_FOR_RATIO} 不查）==")
    for item in by_ratio:
        print(f"  {item.comment_ratio:>6.1%}  {_relative(item.path, root)}")
    long_functions = [
        (name, length, item.path, lineno)
        for item in stats
        for name, lineno, length in item.functions
        if length > MAX_FUNCTION_LINES
    ]
    print(f"== 超长函数（上限 {MAX_FUNCTION_LINES} 行）==")
    for name, length, path, lineno in sorted(long_functions, key=lambda row: row[1], reverse=True):
        print(f"  {length:>4} 行  {_relative(path, root)}:{lineno}  {name}")
    problems = violations(root)
    print(f"== 违规 {len(problems)} 条 ==")
    for problem in problems:
        print(f"  - {problem}")
    return 1 if problems else 0


def main(argv: list[str] | None = None) -> int:
    args = list(sys.argv[1:] if argv is None else argv)
    for stream in (sys.stdout, sys.stderr):
        reconfigure = getattr(stream, "reconfigure", None)
        if reconfigure is not None:
            reconfigure(encoding="utf-8")
    root = Path(args[0]) if args else REPO_ROOT
    return _print_report(root)


if __name__ == "__main__":
    sys.exit(main())
