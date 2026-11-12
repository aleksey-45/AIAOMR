"""dev 门禁：装了 ruff 时 src/tests 必须 0 违规；没装（未装 dev extra）则跳过。"""

from __future__ import annotations

import os
import shutil
import sys
from pathlib import Path

import pytest


def _ruff() -> str | None:
    exe = "ruff.exe" if os.name == "nt" else "ruff"
    local = Path(sys.executable).parent / exe
    return str(local) if local.exists() else shutil.which("ruff")


RUFF = _ruff()
pytestmark = pytest.mark.skipif(RUFF is None, reason="ruff 未安装（dev extra 未装）")


def test_ruff_check_is_clean() -> None:
    """`ruff check src tests` 必须通过；失败时 stdout 里直接是违规清单。"""
    assert os.system(f'"{RUFF}" check src tests') == 0
