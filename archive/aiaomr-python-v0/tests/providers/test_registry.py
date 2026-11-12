"""provider 注册表的惰性加载（T23b）：启动链/几何路径不得 import HTTP 栈。"""

from __future__ import annotations

import os
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]


def _run(code: str) -> subprocess.CompletedProcess:
    env = dict(os.environ)
    env["PYTHONPATH"] = str(ROOT / "src") + os.pathsep + env.get("PYTHONPATH", "")
    return subprocess.run([sys.executable, "-c", code], cwd=str(ROOT),
                          capture_output=True, text=True, timeout=120, env=env)


def _absent(line: str) -> bool:
    return [value == "False" for value in line.split()] == [True] * len(line.split())


def test_import_cli_run_keeps_http_stack_out() -> None:
    """`import aiaomr.cli.run` / `cli.control` 不 import requests/urllib3/provider client。"""
    code = (
        "import sys\n"
        "import aiaomr.cli.run\n"
        "import aiaomr.cli.control\n"
        "names = ('requests', 'urllib3', 'aiaomr.providers.deepseek_flash.client',"
        " 'aiaomr.providers.deepseek_flash')\n"
        "print(' '.join(str(name in sys.modules) for name in names))\n"
    )
    done = _run(code)

    assert done.returncode == 0, done.stderr[-800:]
    assert _absent(done.stdout.strip()), done.stdout


def test_unknown_provider_fails_without_importing_client() -> None:
    """未注册名字仍报同一个 ConfigError，且检查阶段不 import client（惰性）。"""
    code = (
        "import sys\n"
        "from aiaomr.kernel.config import ConfigError\n"
        "from aiaomr.providers.registry import get_provider\n"
        "try:\n"
        "    get_provider('no_such_provider')\n"
        "except ConfigError as exc:\n"
        "    print('raised', 'client' in sys.modules or"
        " 'aiaomr.providers.deepseek_flash.client' in sys.modules)\n"
    )
    done = _run(code)

    assert done.returncode == 0, done.stderr[-800:]
    assert done.stdout.strip() == "raised False"


