"""`docs/detectors.md` 与代码固定常量双向一致（spec §5.2 明细表守卫）。"""

from __future__ import annotations

import importlib.util
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
TOOL = ROOT / "tools" / "check_detector_docs.py"


def _tool():
    spec = importlib.util.spec_from_file_location("check_detector_docs", TOOL)
    module = importlib.util.module_from_spec(spec)
    sys.modules[spec.name] = module
    try:
        spec.loader.exec_module(module)
    finally:
        sys.modules.pop(spec.name, None)
    return module


def test_detector_docs_cover_locate_constants():
    """locate 层每个模块级常量都要在 detectors.md 登记；文档里的引用要能解析。"""
    assert _tool().main() == 0
