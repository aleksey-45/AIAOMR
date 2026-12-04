"""run_assessment CLI 的参数/退出码契约测试（不跑真实流水线）。"""
from __future__ import annotations

import json
import sys
from pathlib import Path
from types import SimpleNamespace
from typing import ClassVar

import pytest
from aiaomr_assess.cli import cli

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



def test_review_root_is_flat(tmp_path: Path) -> None:
    # review 目录固定为 assessment/review：不再按 run 建时间戳子目录。
    root = cli.review_root_for(None)
    assert root.name == "review"
    assert root.parent.name == "assessment"
    assert cli.review_root_for(str(tmp_path / "custom")) == Path(
        str((tmp_path / "custom").resolve()))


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


def _unit_with_manifest(manifest: dict) -> SimpleNamespace:
    return SimpleNamespace(unit_id="da_shi_sui_xiong_kou", cls="V",
                           images=[], manifest=manifest)


def test_manifest_stitch_domain_valid_and_invalid() -> None:
    assert cli.manifest_stitch_domain(_unit_with_manifest({})) is None
    assert cli.manifest_stitch_domain(
        _unit_with_manifest({"stitch_domain": "video_row"})) == "video_row"
    assert cli.manifest_stitch_domain(
        _unit_with_manifest({"stitch_domain": "bogus"})) is None
    assert cli.validate_stitch_domains([_unit_with_manifest({})]) == []
    errors = cli.validate_stitch_domains(
        [_unit_with_manifest({"stitch_domain": "bogus"}),
         _unit_with_manifest({"stitch_domain": 3})])
    assert len(errors) == 2 and all("stitch_domain" in line for line in errors)


def test_stitch_domain_has_expected_units() -> None:
    """V manifest 必须显式 stitch_domain；P 可省略（这里只校验 V）。"""
    expected = {"da_shi_sui_xiong_kou": "ordered_sequence", "hanabi": "ordered_sequence",
                "stay_with_me": "ordered_sequence", "yuai": "ordered_sequence"}
    for unit, domain in expected.items():
        path = ROOT / "assessment" / "V" / unit / "manifest.json"
        manifest = json.loads(path.read_text(encoding="utf-8"))
        assert manifest.get("stitch_domain") == domain, unit


def test_run_cli_passes_stitch_domain_first_and_second_run(
        tmp_path: Path, monkeypatch) -> None:
    exe = tmp_path / "aiaomr.exe"
    exe.write_bytes(b"x")
    monkeypatch.setitem(cli._CLI_HELP_CACHE, str(exe), "--dump\n--review")
    captured: dict = {}

    def fake_run(command, **kwargs):
        return _fake_process(captured, command)

    monkeypatch.setattr(cli.subprocess, "run", fake_run)
    unit = _unit_with_manifest({"stitch_domain": "video_row"})
    cli.run_cli(exe, unit, tmp_path / "out", tmp_path / "review", 10, "measure")
    first_command = captured["command"]
    cli.run_cli(exe, unit, tmp_path / "out2", tmp_path / "review", 10, "measure",
                dump_level="json", review=False)
    second_command = captured["command"]
    for command in (first_command, second_command):
        assert "--stitch-domain" in command
        assert command[command.index("--stitch-domain") + 1] == "video_row"
    # 无 manifest 值：不传 flag（旧行为）
    cli.run_cli(exe, _unit_with_manifest({}), tmp_path / "out3",
                tmp_path / "review", 10, "measure")
    assert "--stitch-domain" not in captured["command"]


def test_main_rejects_unknown_stitch_domain(tmp_path: Path, monkeypatch) -> None:
    exe = tmp_path / "aiaomr.exe"
    exe.write_bytes(b"x")
    bad_unit = SimpleNamespace(
        cls="V", unit_id="bad_unit", manifest={"stitch_domain": "unknown_domain"},
        images=[], path=tmp_path)
    monkeypatch.setattr(cli, "discover",
                        lambda selected, include_dev_only: [bad_unit])
    code = cli.main(["--until", "measure", "--exe", str(exe),
                     "--report", str(tmp_path / "report.json"),
                     "--review-root", str(tmp_path / "review")])
    assert code == cli.EXIT_TOOL_ERROR

# --------------------------- task-69：页语义硬门 / frame_order 语义 ---------------------------


def _page(unit, report):
    return cli.page_semantics_checks(unit, report)


def _gate_unit(manifest: dict, cls: str = "V", names: tuple[str, ...] = ("page_001.png",)):
    return SimpleNamespace(cls=cls, unit_id="u", manifest=manifest,
                           images=[Path(name) for name in names])


def test_parse_page_source_frames() -> None:
    assert cli.parse_page_source_frames("frame_003") == [3]
    assert cli.parse_page_source_frames("frame_000..frame_003") == [0, 1, 2, 3]
    assert cli.parse_page_source_frames("frame_002+frame_001") == [2, 1]
    assert cli.parse_page_source_frames("page_001") is None
    assert cli.parse_page_source_frames("") is None


def test_page_semantics_preserve_mode_pass_and_fail() -> None:
    unit = _gate_unit({"stitch_domain": "ordered_sequence",
                       "preserve_input_pages": True},
                      names=("page_001.png", "page_002.png"))
    ok = _page(unit, {"pages": [{"source_id": "frame_000"},
                                 {"source_id": "frame_001"}]})
    assert ok["page_semantics_mode"] == "preserve_input_pages"
    assert ok["page_gate_ok"] is True
    # 单帧超高切页：同帧两页允许（1 帧输入 -> 2 页）
    split_unit = _gate_unit({"stitch_domain": "ordered_sequence",
                             "preserve_input_pages": True}, names=("page_001.png",))
    split = _page(split_unit, {"pages": [{"source_id": "frame_000"},
                                          {"source_id": "frame_000"}]})
    assert split["page_gate_ok"] is True
    # 混合 sources：直接 fail
    mixed = _page(unit, {"pages": [{"source_id": "frame_000+frame_001"}]})
    assert mixed["page_gate_ok"] is False
    assert any("sources 不唯一" in line for line in mixed["page_gate_failures"])
    # page_001 不是 frame 0 / 页序错
    bad_first = _page(unit, {"pages": [{"source_id": "frame_001"},
                                        {"source_id": "frame_000"}]})
    assert bad_first["page_gate_ok"] is False


def test_page_semantics_ordered_scroll_allows_mixed_sources() -> None:
    unit = _gate_unit({"stitch_domain": "ordered_sequence"},
                      names=("page_001.png", "page_002.png", "page_003.png"))
    report = {"pages": [{"source_id": "frame_000..frame_001"},
                         {"source_id": "frame_001+frame_002"}]}
    checks = _page(unit, report)
    assert checks["page_semantics_mode"] == "ordered_scroll"
    assert checks["page_gate_ok"] is True
    # 旧滚动允许拼接/去重重排页序，但 page_001 必须从 frame 0 开始
    reordered = _page(unit, {"pages": [{"source_id": "frame_000"},
                                       {"source_id": "frame_002"},
                                       {"source_id": "frame_001"}]})
    assert reordered["page_gate_ok"] is True
    assert reordered["page_order_monotonic"] is False
    bad = _page(unit, {"pages": [{"source_id": "frame_001"}]})
    assert bad["page_gate_ok"] is False
    # page_001 拼贴全部帧（整首视频）必须 fail
    collage = _page(unit, {"pages": [{"source_id": "frame_000+frame_001+frame_002"},
                                     {"source_id": "frame_000"}]})
    assert collage["page_gate_ok"] is False
    assert any("跨度过大" in line for line in collage["page_gate_failures"])


def test_page_semantics_scan_mode() -> None:
    unit = _gate_unit({}, cls="P", names=("a.png", "b.png"))
    checks = _page(unit, {"pages": [{"source_id": "page_001.png"},
                                     {"source_id": "page_002.png"}]})
    assert checks["page_semantics_mode"] == "scan_pages"
    assert checks["page_gate_ok"] is True
    bad = _page(unit, {"pages": [{"source_id": "page_001"}]})
    assert bad["page_gate_ok"] is False


def test_page_semantics_video_row_checks_frame_range() -> None:
    unit = _gate_unit({"stitch_domain": "video_row"},
                      names=("page_001.png", "page_002.png"))
    checks = _page(unit, {"pages": [{"source_id": "frame_001+frame_000"}]})
    assert checks["page_semantics_mode"] == "video_row"
    assert checks["page_gate_ok"] is True
    bad = _page(unit, {"pages": [{"source_id": "frame_009"}]})
    assert bad["page_gate_ok"] is False


def test_frame_order_semantics() -> None:
    unit = _gate_unit({"frame_order": "top_to_bottom"},
                      names=("page_001.png", "page_002.png"))
    checks = cli.frame_order_checks(unit)
    assert checks["frame_order_semantic"] is True
    assert checks["frame_order_gate_ok"] is True
    unsorted = _gate_unit({"frame_order": "top_to_bottom"},
                          names=("page_002.png", "page_001.png"))
    assert cli.frame_order_checks(unsorted)["frame_order_semantic"] is False
    declared = _gate_unit({"frame_order": "top_to_bottom",
                           "frame_order_source": "manifest"},
                          names=("page_002.png", "page_001.png"))
    assert cli.frame_order_checks(declared)["frame_order_semantic"] is True


def test_report_shows_page_gate_section() -> None:
    from aiaomr_assess.report import report as report_mod
    unit = {"class": "V", "id": "u", "status": "pass", "mode": "measure",
            "checks": {"page_gate_ok": True, "frame_order_gate_ok": True,
                        "page_semantics_mode": "ordered_scroll",
                        "page_count": 2, "page_count_expected": 2,
                        "page_gate_failures": [],
                        "page_sources": [{"page": 0, "source_id": "frame_000..frame_001",
                                           "frames": [0, 1]}]}}
    md = report_mod.render_markdown({"until": "measure", "units": [unit],
                                     "summary": {"pass": 1}})
    assert "## 页面语义（page gate：purify pages/sources）" in md
    assert "ok (ordered_scroll)" in md
