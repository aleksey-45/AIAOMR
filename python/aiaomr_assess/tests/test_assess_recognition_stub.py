"""P0-12b：assessment 离线 auto+stub 回放与 class_match 真实比对。

不跑真实流水线/网络：run_cli 用假 subprocess；check_purify / main 用临时 dump 目录。
覆盖：
- 设置 AIAOMR_ASSESS_STUB_DIR 时 run_cli 传 `--class auto --provider stub --stub-path <root>/<cls>`；
- 未设置 env 时保持 class-hint（`--class <cls> --provider deepseek`，不传裸 stub）；
- check_purify 在 auto+stub 下同时要求 class 匹配且 provider=stub；class-hint 未设置时旧语义 +
  recognition_auto_checked=false；
- recognition_auto_checked 是 informational check，不参与 purify pass 判定，也不进 formal 失败门。
"""
from __future__ import annotations

import json
from pathlib import Path
from types import SimpleNamespace
from typing import Any

from aiaomr_assess.cli import cli

STUB_ENV = "AIAOMR_ASSESS_STUB_DIR"


class FakeUnit:
    def __init__(self, cls: str = "P", images: tuple[str, ...] = ("page_001.png",),
                 manifest: dict | None = None) -> None:
        self.unit_id = "unit"
        self.cls = cls
        self.display_name = "unit"
        self.images = [Path(name) for name in images]
        self.manifest = dict(manifest or {})
        self.is_dev_only = False
        self.path = Path("assessment") / cls / "unit"


def _install_fake_run(monkeypatch, captured: dict) -> None:
    class _Process:
        returncode = 0
        stdout = ""
        stderr = ""

    def fake_run(command, **kwargs):
        captured["command"] = command
        return _Process()

    monkeypatch.setattr(cli.subprocess, "run", fake_run)


# --------------------------- CLI 参数契约 ---------------------------


def test_run_cli_auto_stub_command(tmp_path: Path, monkeypatch) -> None:
    cls = "P"
    stub_root = tmp_path / "fixtures" / "stub"
    (stub_root / cls).mkdir(parents=True)
    monkeypatch.setenv(STUB_ENV, str(stub_root))
    exe = tmp_path / "aiaomr.exe"
    exe.write_bytes(b"x")
    captured: dict[str, Any] = {}
    _install_fake_run(monkeypatch, captured)
    result = cli.run_cli(exe, FakeUnit(cls=cls), tmp_path / "out", tmp_path / "review",
                         10, "measure")
    command = captured["command"]
    assert command[command.index("--class") + 1] == "auto"
    assert command[command.index("--provider") + 1] == "stub"
    assert command[command.index("--stub-path") + 1] == str((stub_root / cls).resolve())
    assert result["status"] == "done"


def test_run_cli_class_hint_uses_deepseek_without_stub(tmp_path: Path, monkeypatch) -> None:
    monkeypatch.delenv(STUB_ENV, raising=False)
    exe = tmp_path / "aiaomr.exe"
    exe.write_bytes(b"x")
    captured: dict[str, Any] = {}
    _install_fake_run(monkeypatch, captured)
    cli.run_cli(exe, FakeUnit(cls="P"), tmp_path / "out", tmp_path / "review", 10, "measure")
    command = captured["command"]
    assert command[command.index("--class") + 1] == "P"
    assert command[command.index("--provider") + 1] == "deepseek"
    assert "--stub-path" not in command
    assert "auto" not in command


# --------------------------- check_purify class_match ---------------------------


def _unit(cls: str = "P", pages: int = 1) -> SimpleNamespace:
    return SimpleNamespace(unit_id="unit", cls=cls, display_name="unit",
                           images=[Path(f"page_{i + 1:03d}.png") for i in range(pages)],
                           manifest={})


def _write_recognition_dump(out_dir: Path, profiles: list[dict[str, Any]]) -> None:
    rec = out_dir / "dump" / "recognition"
    rec.mkdir(parents=True, exist_ok=True)
    for index, profile in enumerate(profiles, start=1):
        path = rec / f"page_{index:03d}.profile.json"
        path.write_text(json.dumps(profile), encoding="utf-8")


def _write_purify_report(out_dir: Path, pages: int = 1) -> None:
    dump = out_dir / "dump" / "purify"
    dump.mkdir(parents=True, exist_ok=True)
    payload = {"pages": [
        {"source_id": f"page_{index + 1:03d}.png", "width": 100, "height": 100,
         "mask": {"width": 100, "height": 100}} for index in range(pages)]}
    (dump / "report.json").write_text(json.dumps(payload), encoding="utf-8")


def _purify_checks(tmp_path: Path, monkeypatch, profiles: list[dict[str, Any]],
                   **kwargs) -> dict[str, Any]:
    env = kwargs.get("env")
    if env is None:
        monkeypatch.delenv(STUB_ENV, raising=False)
    else:
        monkeypatch.setenv(STUB_ENV, str(env))
    out_dir = tmp_path / "out"
    pages = max(1, len(profiles))
    _write_recognition_dump(out_dir, profiles)
    _write_purify_report(out_dir, pages)
    return cli.check_purify(_unit(pages=pages), out_dir, tmp_path / "review")["checks"]


def test_check_purify_auto_stub_requires_stub_provider_and_class(tmp_path: Path,
                                                                  monkeypatch) -> None:
    checks = _purify_checks(tmp_path, monkeypatch,
                            [{"class": "P", "provider": "stub"}],
                            env=tmp_path / "stub")
    assert checks["recognition_auto_checked"] is True
    assert checks["class_match"] is True
    assert checks["recognition_providers"] == [{"provider": "stub", "count": 1}]


def test_check_purify_auto_stub_all_pages_must_pass(tmp_path: Path, monkeypatch) -> None:
    checks = _purify_checks(tmp_path, monkeypatch,
                            [{"class": "P", "provider": "stub"},
                             {"class": "P", "provider": "class-hint"}],
                            env=tmp_path / "stub")
    assert checks["class_match"] is False
    assert checks["recognition_providers"] == [
        {"provider": "class-hint", "count": 1}, {"provider": "stub", "count": 1}]


def test_check_purify_unset_env_keeps_class_hint_semantics(tmp_path: Path, monkeypatch) -> None:
    checks = _purify_checks(tmp_path, monkeypatch,
                            [{"class": "P", "provider": "class-hint"}])
    assert checks["recognition_auto_checked"] is False
    assert checks["class_match"] is True
    assert checks["recognition_providers"] == [{"provider": "class-hint", "count": 1}]


def test_check_purify_unset_env_wrong_class_still_fails(tmp_path: Path, monkeypatch) -> None:
    checks = _purify_checks(tmp_path, monkeypatch,
                            [{"class": "V", "provider": "class-hint"}])
    assert checks["recognition_auto_checked"] is False
    assert checks["class_match"] is False


# --------------------------- purify 单元聚合/报告 ---------------------------


def test_class_match_false_fails_page_gate(tmp_path: Path, monkeypatch) -> None:
    """class_match 是硬门：auto+stub class 错 → _page_checks_failed；旧 class-hint 路径仍通过。"""
    ok = _purify_checks(tmp_path / "ok", monkeypatch,
                        [{"class": "P", "provider": "stub"}], env=tmp_path / "stub")
    assert ok["class_match"] is True
    assert cli._page_checks_failed(ok) is False

    wrong = _purify_checks(tmp_path / "wrong", monkeypatch,
                           [{"class": "V", "provider": "stub"}], env=tmp_path / "stub")
    assert wrong["class_match"] is False
    assert cli._page_checks_failed(wrong) is True

    hint = _purify_checks(tmp_path / "hint", monkeypatch,
                          [{"class": "P", "provider": "class-hint"}])
    assert hint["recognition_auto_checked"] is False
    assert cli._page_checks_failed(hint) is False

    # 老调用方/未产 class_match 时不误判；page/frame_order 门语义保持。
    assert cli._page_checks_failed({"page_gate_ok": True, "frame_order_gate_ok": True}) is False
    assert cli._page_checks_failed({"page_gate_ok": False}) is True


# --------------------------- formal 降级不误报 informational ---------------------------


def test_formalize_skips_informational_check_but_reports_real_failures() -> None:
    ok = {"status": "fail", "final_gp5": "x.gp5", "exit_code": 0, "warnings": [],
          "checks": {"class_match": True, "recognition_auto_checked": False,
                     "recognition_providers": [{"provider": "class-hint", "count": 1}]}}
    formal = cli._formalize_result(ok)
    assert formal["status"] == "pass"
    assert formal["gate_status"] == "fail"
    assert not any("recognition_auto_checked" in line for line in formal["warnings"])

    bad = {"status": "fail", "final_gp5": "x.gp5", "exit_code": 0, "warnings": [],
           "checks": {"class_match": False, "recognition_auto_checked": False}}
    formal_bad = cli._formalize_result(bad)
    assert any("check:class_match" in line for line in formal_bad["warnings"])
    assert not any("recognition_auto_checked" in line for line in formal_bad["warnings"])


# --------------------------- main 级回归：至少 1 个 auto+stub 单元真实比对 ---------------------------


def test_main_auto_stub_unit_reports_real_class_match(tmp_path: Path,
                                                       monkeypatch) -> None:
    """C5 回归：main 跑一个单元，env 开启 auto+stub，命令含 --class auto/--provider stub，
    报告里 class_match 真实比对为 True，provider=stub。"""
    stub_root = tmp_path / "stub"
    (stub_root / "P").mkdir(parents=True)
    monkeypatch.setenv(STUB_ENV, str(stub_root))
    captured: dict[str, Any] = {}

    class _Process:
        returncode = 0
        stdout = json.dumps({"event": "run.finished"}) + "\n"
        stderr = ""

    def fake_run(command, **kwargs):
        captured["command"] = command
        def value(flag: str) -> str:
            return command[command.index(flag) + 1]
        out_dir = Path(value("--out"))
        review_root = Path(value("--review-root"))
        group = value("--review-group")
        song = value("--song")
        rec = out_dir / "dump" / "recognition"
        rec.mkdir(parents=True, exist_ok=True)
        (rec / "page_001.profile.json").write_text(
            json.dumps({"class": "P", "provider": "stub"}), encoding="utf-8")
        pur = out_dir / "dump" / "purify"
        pur.mkdir(parents=True, exist_ok=True)
        (pur / "report.json").write_text(json.dumps({"pages": [{
            "source_id": "page_001.png", "width": 100, "height": 100,
            "mask": {"width": 100, "height": 100}}]}), encoding="utf-8")
        unit_dir = review_root / group / song
        json_dir = unit_dir / "json"
        json_dir.mkdir(parents=True, exist_ok=True)
        (json_dir / "page_001.profile.json").write_text("{}", encoding="utf-8")
        (json_dir / "annotations.purify.review.json").write_text("{}", encoding="utf-8")
        (unit_dir / "page_001.purify.review.png").write_bytes(b"png")
        return _Process()

    monkeypatch.setattr(cli.subprocess, "run", fake_run)
    monkeypatch.setattr(cli, "ROOT", tmp_path)
    unit = FakeUnit(cls="P")
    monkeypatch.setattr(cli, "discover", lambda selected, include_dev_only: [unit])
    exe = tmp_path / "aiaomr.exe"
    exe.write_bytes(b"fake")
    report_path = tmp_path / "report.json"
    code = cli.main([
        "--until", "purify", "--exe", str(exe),
        "--out", str(tmp_path / "out"),
        "--review-root", str(tmp_path / "assessment" / "review"),
        "--report", str(report_path),
    ])
    assert code == 0
    command = captured["command"]
    assert command[command.index("--class") + 1] == "auto"
    assert command[command.index("--provider") + 1] == "stub"
    assert command[command.index("--stub-path") + 1] == str((stub_root / "P").resolve())
    report = json.loads(report_path.read_text(encoding="utf-8"))
    result = report["units"][0]
    assert result["status"] == "pass"
    assert result["checks"]["recognition_auto_checked"] is True
    assert result["checks"]["class_match"] is True
    assert result["checks"]["recognition_providers"] == [{"provider": "stub", "count": 1}]
    assert result["recognition"]["auto_checked"] is True
    assert result["recognition"]["class_hint_mode"] is False
    assert report["formal"] is False
    assert report["gate_summary"]["pass"] == report["summary"]["pass"] == 1
    assert report["degraded"] == []
