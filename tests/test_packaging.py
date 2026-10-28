"""打包/入口约束（规格 §2.10：命令行工具叫 `aiaomr`）。"""

from __future__ import annotations

from pathlib import Path

from aiaomr import cli

try:  # Python 3.11+ 用标准库；3.10 用依赖里声明的 tomli
    import tomllib
except ModuleNotFoundError:  # pragma: no cover - 3.10 分支
    import tomli as tomllib

ROOT = Path(__file__).resolve().parents[1]


def test_console_script_points_at_cli_main():
    """`pip install -e .` 后必须能直接跑 `aiaomr`，而不是只能 `python -m aiaomr`。"""
    project = tomllib.loads((ROOT / "pyproject.toml").read_text(encoding="utf-8"))["project"]
    assert project["scripts"]["aiaomr"] == "aiaomr.cli:main"
    assert callable(cli.main)
