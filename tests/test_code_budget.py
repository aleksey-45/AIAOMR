"""代码预算守卫（AGENTS.md「代码预算」）：机械检查，不靠人自觉。

口径的唯一来源是 `tools/code_health.py`；这里只做两件事：对真实仓库断言零违规，
以及用合成文件自检扫描器本身（防止口径写错后永远绿灯）。
"""

from __future__ import annotations

import importlib.util
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
TOOL = ROOT / "tools" / "code_health.py"


def _health():
    spec = importlib.util.spec_from_file_location("code_health", TOOL)
    module = importlib.util.module_from_spec(spec)
    sys.modules[spec.name] = module
    try:
        spec.loader.exec_module(module)
    finally:
        sys.modules.pop(spec.name, None)
    return module


def _write(root: Path, relative: str, source: str) -> Path:
    path = root / relative
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(source, encoding="utf-8")
    return path


def test_project_respects_code_budget():
    problems = _health().violations(ROOT)
    assert problems == [], "\n".join(problems)


def test_long_source_file_is_reported(tmp_path: Path) -> None:
    body = "".join(f"VALUE_{index} = {index}\n" for index in range(401))
    _write(tmp_path, "src/aiaomr/long_module.py", body)
    problems = _health().violations(tmp_path)
    assert any("超过源文件上限 400 行" in problem for problem in problems)


def test_long_function_is_reported(tmp_path: Path) -> None:
    body = "def long_function():\n" + "".join(f"    value_{i} = {i}\n" for i in range(101))
    _write(tmp_path, "src/aiaomr/long_function.py", body)
    problems = _health().violations(tmp_path)
    assert any("超过单函数上限 100 行" in problem for problem in problems)


def test_comment_ratio_is_reported(tmp_path: Path) -> None:
    lines = ["# 注释"] * 10 + [f"VALUE_{index} = {index}" for index in range(20)]
    _write(tmp_path, "tests/test_chatty.py", "\n".join(lines) + "\n")
    problems = _health().violations(tmp_path)
    assert any("超过上限 25%" in problem for problem in problems)


def test_comment_ratio_at_the_limit_is_allowed(tmp_path: Path) -> None:
    lines = ["# 注释"] * 10 + [f"VALUE_{index} = {index}" for index in range(30)]
    _write(tmp_path, "tests/test_ok.py", "\n".join(lines) + "\n")
    assert _health().violations(tmp_path) == []


def test_tiny_module_skips_comment_ratio(tmp_path: Path) -> None:
    _write(tmp_path, "src/aiaomr/tiny.py", '"""只有一行 docstring 的包初始化文件。"""\n')
    assert _health().violations(tmp_path) == []


def test_cross_module_private_import_is_reported(tmp_path: Path) -> None:
    _write(tmp_path, "src/aiaomr/a.py", "from aiaomr.b import _helper\n")
    _write(tmp_path, "src/aiaomr/b.py", "def _helper():\n    return 1\n")
    problems = _health().violations(tmp_path)
    assert any("跨模块 import 私有名 _helper" in problem for problem in problems)


def test_cross_module_private_attribute_access_is_reported(tmp_path: Path) -> None:
    """属性访问 `mod._name` 也要报：它和 `from mod import _name` 是同一类边界破坏。"""
    _write(tmp_path, "src/aiaomr/a.py", "from . import b as _b\n\n_ALIAS = _b._helper\n")
    _write(tmp_path, "src/aiaomr/b.py", "def _helper():\n    return 1\n")
    problems = _health().violations(tmp_path)
    assert any("跨模块访问私有名 _helper" in problem for problem in problems)



def test_relative_private_import_is_reported_under_absolute_root(tmp_path: Path) -> None:
    """回归：`violations()` 常被传绝对 root，相对 import 的私有名过去会漏报。"""
    _write(tmp_path, "src/aiaomr/a.py", "from .b import _helper\n")
    _write(tmp_path, "src/aiaomr/b.py", "def _helper():\n    return 1\n")
    problems = _health().violations(tmp_path)
    assert any("跨模块 import 私有名 _helper" in problem for problem in problems)


def test_comment_ratio_counts_docstrings(tmp_path: Path) -> None:
    docstring = "\n".join(['"""模块说明。'] + ["还要继续解释。"] * 15 + ['"""'])
    lines = [docstring] + [f"VALUE_{index} = {index}" for index in range(20)]
    _write(tmp_path, "tests/test_docstring.py", "\n".join(lines) + "\n")
    problems = _health().violations(tmp_path)
    assert any("超过上限 25%" in problem for problem in problems)
