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


def test_preprofile_constants_must_be_registered_with_value():
    """preprofile.py 的常量漏登记 / 值不一致都要报红（I4 后新增的守卫）。"""
    tool = _tool()
    constants = {"preprofile.py": {"_FAKE_NEW_THRESHOLD": 0.25}}

    missing = tool._value_problems("（docs 没有任何登记）", constants)
    assert missing and "_FAKE_NEW_THRESHOLD" in missing[0]

    wrong_value = tool._value_problems(
        "`score/preprofile.py::_FAKE_NEW_THRESHOLD`=0.30", constants)
    assert any("值" in problem for problem in wrong_value), wrong_value

    registered = tool._value_problems(
        "`score/preprofile.py::_FAKE_NEW_THRESHOLD`=0.25", constants)
    assert registered == ()


def test_wildcard_registration_still_needs_value_for_every_constant():
    """`_LINE_*` 这类前缀通配只能证明"有登记"，每个常量的值仍要写出来。"""
    tool = _tool()
    constants = {"preprofile.py": {"_LINE_MIN_POINTS": 30, "_LINE_MIN_WIDTH_RATIO": 0.02}}

    problems = tool._value_problems(
        "`score/preprofile.py::_LINE_*`（前缀登记，但没写值）", constants)
    assert len(problems) == 2
    assert all("值" in problem for problem in problems)
