"""`python -m aiaomr` 入口：spawn 子进程不应重导入整个 CLI。"""

from __future__ import annotations

import subprocess
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]


def _run(code: str) -> subprocess.CompletedProcess:
    return subprocess.run(
        [sys.executable, "-c", code], cwd=REPO, capture_output=True, text=True,
        encoding="utf-8", errors="replace", timeout=120,
    )


def test_import_does_not_load_cli():
    """P0-1：`aiaomr.__main__` 顶层不许导入 `aiaomr.cli`（spawn 子进程会重执行它）。"""
    done = _run("import aiaomr.__main__, sys; print('aiaomr.cli' in sys.modules)")
    assert done.returncode == 0, done.stderr
    assert done.stdout.strip() == "False", done.stdout


def test_module_entrypoint_runs():
    """`python -m aiaomr --help` 仍然可用，且输出带 usage。"""
    done = subprocess.run(
        [sys.executable, "-m", "aiaomr", "--help"], cwd=REPO,
        capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=120,
    )
    assert done.returncode == 0, done.stderr
    assert "usage" in done.stdout.lower()
