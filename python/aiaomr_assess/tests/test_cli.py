"""run_assessment CLI 的参数/退出码契约测试（不跑真实流水线）。"""
from __future__ import annotations

import sys
from pathlib import Path

import pytest
from aiaomr_assess import cli

ROOT = Path(__file__).resolve().parents[3]


def test_bad_until_is_arg_error() -> None:
    with pytest.raises(SystemExit) as excinfo:
        cli.main(["--until", "bogus"])
    assert excinfo.value.code == cli.EXIT_BAD_ARGS


def test_missing_exe_is_tool_error(tmp_path: Path) -> None:
    code = cli.main(["--exe", str(tmp_path / "nope.exe")])
    assert code == cli.EXIT_TOOL_ERROR


def test_unknown_case_is_arg_error() -> None:
    code = cli.main(["--set", str(ROOT / "assessment" / "P"), "--case", "no_such_unit"])
    assert code == cli.EXIT_BAD_ARGS


def test_non_positive_timeout_is_arg_error() -> None:
    code = cli.main(["--timeout", "0"])
    assert code == cli.EXIT_BAD_ARGS


def test_default_until_is_purify_compatible() -> None:
    parser = cli.build_parser()
    args = parser.parse_args(["--set", "assessment/P"])
    assert args.until == "purify"
    assert args.no_deterministic is False


def test_until_measure_is_accepted() -> None:
    parser = cli.build_parser()
    args = parser.parse_args(["--until", "measure", "--set", "assessment/P"])
    assert args.until == "measure"


def test_module_entrypoint_importable() -> None:
    assert "aiaomr_assess.cli" in sys.modules
