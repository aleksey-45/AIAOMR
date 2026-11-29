"""run_assessment CLI 的参数/退出码契约测试（不跑真实流水线）。"""
from __future__ import annotations

import sys
from pathlib import Path
from typing import ClassVar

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


class _FakeUnit:
    unit_id = "kletka"
    cls = "P"
    images: ClassVar[list[Path]] = []
    manifest: ClassVar[dict] = {}


def _fake_process(captured: dict, command: list[str]):
    class _Process:
        returncode = 0
        stdout = ""
        stderr = ""

    captured["command"] = command
    return _Process()


def test_run_cli_fast_path_levels_and_second_run_without_review(
        tmp_path: Path, monkeypatch) -> None:
    exe = tmp_path / "aiaomr.exe"
    exe.write_bytes(b"x")
    monkeypatch.setitem(cli._CLI_HELP_CACHE, str(exe),
                        "--dump-level TEXT\n--review-level TEXT\n--review")
    captured: dict = {}

    def fake_run(command, **kwargs):
        return _fake_process(captured, command)

    monkeypatch.setattr(cli.subprocess, "run", fake_run)
    first = cli.run_cli(exe, _FakeUnit(), tmp_path / "out", tmp_path / "review",
                        10, "measure", dump_level="core", review_level="minimal")
    command = captured["command"]
    assert "--dump-level" in command and command[command.index("--dump-level") + 1] == "core"
    assert "--review-level" in command
    assert command[command.index("--review-level") + 1] == "minimal"
    assert "--review" in command
    assert first["status"] == "done" and first["exit_code"] == 0

    cli.run_cli(exe, _FakeUnit(), tmp_path / "out2", tmp_path / "review",
                10, "measure", dump_level="json", review=False)
    second_command = captured["command"]
    assert "--review" not in second_command
    assert "--review-root" not in second_command
    assert second_command[second_command.index("--dump-level") + 1] == "json"


def test_run_cli_falls_back_to_full_for_old_exe(tmp_path: Path,
                                                monkeypatch) -> None:
    exe = tmp_path / "aiaomr.exe"
    exe.write_bytes(b"x")
    monkeypatch.setitem(cli._CLI_HELP_CACHE, str(exe), "--dump\n--review")
    captured: dict = {}

    def fake_run(command, **kwargs):
        return _fake_process(captured, command)

    monkeypatch.setattr(cli.subprocess, "run", fake_run)
    cli.run_cli(exe, _FakeUnit(), tmp_path / "out", tmp_path / "review", 10,
                "measure", dump_level="core", review_level="minimal")
    command = captured["command"]
    assert "--dump-level" not in command
    assert "--review-level" not in command
    assert "--review" in command


def test_run_cli_full_env_forces_legacy_path(tmp_path: Path, monkeypatch) -> None:
    """AIAOMR_ASSESS_FULL=1：A/B 基线复现用，强制全量 dump/review（不带分级参数）。"""
    exe = tmp_path / "aiaomr.exe"
    exe.write_bytes(b"x")
    monkeypatch.setitem(cli._CLI_HELP_CACHE, str(exe),
                        "--dump-level TEXT\n--review-level TEXT\n--review")
    monkeypatch.setenv("AIAOMR_ASSESS_FULL", "1")
    captured: dict = {}

    def fake_run(command, **kwargs):
        return _fake_process(captured, command)

    monkeypatch.setattr(cli.subprocess, "run", fake_run)
    cli.run_cli(exe, _FakeUnit(), tmp_path / "out", tmp_path / "review", 10,
                "measure", dump_level="core", review_level="minimal")
    command = captured["command"]
    assert "--dump-level" not in command
    assert "--review-level" not in command
