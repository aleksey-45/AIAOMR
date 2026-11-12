"""`python -m aiaomr` 入口：spawn 子进程不应重导入整个 CLI。"""

from __future__ import annotations

import subprocess
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]


def test_module_entrypoint_runs():
    """`python -m aiaomr --help` 仍然可用，且输出带 usage。"""
    done = subprocess.run(
        [sys.executable, "-m", "aiaomr", "--help"], cwd=REPO,
        capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=120,
    )
    assert done.returncode == 0, done.stderr
    assert "usage" in done.stdout.lower()
