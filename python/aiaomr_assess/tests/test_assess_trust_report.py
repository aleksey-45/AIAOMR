"""C5：--formal 不隐藏 gate 失败 + runner 异常产 error report + index 以本次 report 为准。"""
from __future__ import annotations

import json
from pathlib import Path
from typing import Any

from aiaomr_assess.cli import cli


class _Unit:
    def __init__(self, cls: str = "P", unit_id: str = "kletka") -> None:
        self.unit_id = unit_id
        self.cls = cls
        self.instrument = "bass"
        self.display_name = unit_id
        self.images = [Path("page_001.png")]
        self.manifest: dict[str, Any] = {}
        self.is_dev_only = False
        self.path = Path("assessment") / cls / self.instrument / unit_id


def _run_main(tmp_path: Path, monkeypatch, runner, *, formal: bool = False,
              unit: _Unit | None = None, until: str = "measure") -> tuple[int, dict, Path]:
    unit = unit or _Unit()
    monkeypatch.setattr(cli, "discover", lambda selected, include_dev_only: [unit])
    monkeypatch.setattr(cli, "_prepare_measure",
                        lambda units: [(unit, {"unit": unit.unit_id}, None)])
    if until == "measure":
        monkeypatch.setattr(cli, "run_measure_unit", runner)
    else:
        monkeypatch.setattr(cli, "run_purify_unit", runner)
    monkeypatch.setattr(cli, "ROOT", tmp_path)
    exe = tmp_path / "aiaomr.exe"
    exe.write_bytes(b"fake")
    report_path = tmp_path / "report.json"
    argv = ["--until", until, "--exe", str(exe),
            "--out", str(tmp_path / "out"),
            "--review-root", str(tmp_path / "assessment" / "review"),
            "--report", str(report_path)]
    if formal:
        argv.append("--formal")
    code = cli.main(argv)
    report = json.loads(report_path.read_text(encoding="utf-8"))
    return code, report, report_path


def _failing_measure_result() -> dict[str, Any]:
    return {
        "id": "kletka", "class": "P", "display_name": "kletka", "mode": "measure",
        "dev_only": False, "status": "fail", "final_gp": "x.gp", "exit_code": 0,
        "checks": {"class_match": False, "page_gate_ok": True,
                   "recognition_auto_checked": False},
        "staff": {"status": "pass", "metrics": {}},
        "measure": {
            "status": "fail",
            "metrics": {
                "tab_note_f1": {"status": "pass", "gate": True, "value": 1.0},
                "fabrication": {"status": "fail", "gate": True, "actual": 1, "expected": 0},
                "deterministic": {"status": "pending", "gate": True},
            },
            "failures": ["fabrication: actual=1 expected=0"],
            "pending": [],
        },
        "metrics": {}, "failures": ["fabrication: actual=1 expected=0"],
        "pending": [], "warnings": [], "events": [],
        "review_dir": "r", "out_dir": "o", "truth": {},
    }


def test_formal_keeps_gate_status_and_degraded_in_report(tmp_path: Path,
                                                          monkeypatch) -> None:
    captured: dict[str, Any] = {}

    def fake_runner(*args, **kwargs):
        captured["expected"] = args[2]
        return _failing_measure_result()

    code, report, report_path = _run_main(tmp_path, monkeypatch, fake_runner, formal=True)
    assert code == 0
    assert captured["expected"] == {"unit": "kletka"}
    unit = report["units"][0]
    assert unit["status"] == "pass"  # formal 交付通过
    assert unit["instrument"] == "bass"
    assert unit["formal"] is True
    assert unit["gate_status"] == "fail"  # 原 gate 失败不消失
    assert unit["degraded"] == [
        "check:class_match", "measure:status=fail", "measure:fabrication",
        "measure:deterministic"]
    assert not any("recognition_auto_checked" in item for item in unit["degraded"])
    assert report["formal"] is True
    # formal 与 gate 分列：summary 为 formal，gate_summary 为降级前口径
    assert report["summary"]["pass"] == 1 and report["summary"]["fail"] == 0
    assert report["gate_summary"]["fail"] == 1 and report["gate_summary"]["pass"] == 0
    assert report["summary"]["by_instrument"] == {
        "bass": {"units": 1, "pass": 1, "fail": 0, "pending": 0, "error": 0}}
    assert report["gate_summary"]["by_instrument"] == {
        "bass": {"units": 1, "pass": 0, "fail": 1, "pending": 0, "error": 0}}
    assert report["degraded"] == [{
        "unit": "P/kletka", "gate_status": "fail", "formal_status": "pass",
        "degraded": ["check:class_match", "measure:status=fail",
                     "measure:fabrication", "measure:deterministic"],
    }]
    assert any("formal 与 gate 分列" in note for note in report["notes_detail"])
    assert any("降级单元 P/kletka" in note for note in report["notes_detail"])
    text = report_path.with_suffix(".md").read_text(encoding="utf-8")
    assert "formal 与 gate 分列" in text
    assert "check:class_match" in text
    # formal 不改 failures：原失败项仍在失败项节可见
    assert "fabrication: actual=1 expected=0" in text


def test_formal_does_not_demote_without_final_gp(tmp_path: Path,
                                                  monkeypatch) -> None:
    result = _failing_measure_result()
    result["final_gp"] = None

    def fake_runner(*args, **kwargs):
        return result

    code, report, _ = _run_main(tmp_path, monkeypatch, fake_runner, formal=True)
    assert code == cli.EXIT_FAILED
    unit = report["units"][0]
    assert unit["status"] == "fail"
    assert unit["gate_status"] == "fail"
    assert unit["degraded"] == []
    assert report["summary"]["fail"] == 1
    assert report["gate_summary"]["fail"] == 1
    assert report["degraded"] == []
    assert "missing_final_gp" in unit["formal_failure"]


def test_formal_purify_gate_pass_without_final_gp_is_not_formal_pass(
        tmp_path: Path, monkeypatch) -> None:
    """无 .gp 的 purify-only 单元：gate pass 也不能算 formal pass；保留 gate_status。"""
    result = {
        "id": "kletka", "class": "P", "display_name": "kletka", "mode": "purify",
        "dev_only": False, "status": "pass", "exit_code": 0, "checks": {},
        "purify": {"pages": [], "warnings": []},
        "review_dir": "r", "out_dir": "o",
    }

    def fake_runner(*args, **kwargs):
        return dict(result)

    code, report, report_path = _run_main(
        tmp_path, monkeypatch, fake_runner, formal=True, until="purify")
    assert code == cli.EXIT_FAILED
    unit = report["units"][0]
    assert unit["status"] == "fail"  # 不计 formal pass
    assert unit["gate_status"] == "pass"  # 原 gate 状态保留
    assert unit["degraded"] == []
    assert "missing_final_gp" in unit["formal_failure"]
    assert report["summary"]["pass"] == 0 and report["summary"]["fail"] == 1
    assert report["gate_summary"]["pass"] == 1 and report["gate_summary"]["fail"] == 0
    assert report["degraded"] == []
    text = report_path.with_suffix(".md").read_text(encoding="utf-8")
    assert "missing_final_gp" in text
    assert "formal 失败原因" in text
    assert "purify 模式" in report["notes"]
    assert "measure 模式" not in report["notes"]
    assert "## 说明" in text


def test_formal_gate_pass_requires_cli_exit_zero(tmp_path: Path, monkeypatch) -> None:
    result = _failing_measure_result()
    result["status"] = "pass"
    result["measure"]["status"] = "pass"
    result["failures"] = []
    result["checks"] = {"page_gate_ok": True}
    result["exit_code"] = 2

    def fake_runner(*args, **kwargs):
        return dict(result)

    code, report, _ = _run_main(tmp_path, monkeypatch, fake_runner, formal=True)
    assert code == cli.EXIT_FAILED
    unit = report["units"][0]
    assert unit["status"] == "fail"
    assert unit["gate_status"] == "pass"
    assert unit["degraded"] == []
    assert "exit_code!=0" in unit["formal_failure"]


def test_formal_gate_pass_with_final_gp_and_exit_zero_stays_pass(
        tmp_path: Path, monkeypatch) -> None:
    result = _failing_measure_result()
    result["status"] = "pass"
    result["measure"]["status"] = "pass"
    result["failures"] = []
    result["checks"] = {"page_gate_ok": True}
    result["exit_code"] = 0
    result["final_gp"] = "x.gp"

    def fake_runner(*args, **kwargs):
        return dict(result)

    code, report, _ = _run_main(tmp_path, monkeypatch, fake_runner, formal=True)
    assert code == 0
    unit = report["units"][0]
    assert unit["status"] == "pass"
    assert unit["gate_status"] == "pass"
    assert unit["degraded"] == []
    assert "formal_failure" not in unit


def _passing_measure_result(**overrides: Any) -> dict[str, Any]:
    result = _failing_measure_result()
    result["status"] = "pass"
    result["measure"]["status"] = "pass"
    result["measure"]["failures"] = []
    result["failures"] = []
    result["checks"] = {"page_gate_ok": True}
    result.update(overrides)
    return result


def test_informational_pending_does_not_affect_exit_or_summary(
        tmp_path: Path, monkeypatch) -> None:
    result = _passing_measure_result(
        pending=[],
        informational_pending=[
            "measure: tab_slide_notes: V truth 无 slide 记录（记录项，不影响 verdict）"],
    )

    def fake_runner(*args, **kwargs):
        return dict(result)

    code, report, report_path = _run_main(tmp_path, monkeypatch, fake_runner)
    assert code == cli.EXIT_OK
    assert report["summary"]["pending"] == 0
    assert report["summary"]["informational_pending_units"] == 1
    assert report["gate_summary"]["pending"] == 0
    assert report["pending_reasons"] == []
    assert report["informational_pending"] == [{
        "unit": "P/kletka",
        "lines": ["measure: tab_slide_notes: V truth 无 slide 记录（记录项，不影响 verdict）"],
    }]
    unit = report["units"][0]
    assert unit["status"] == "pass"
    assert unit["pending"] == []
    assert len(unit["informational_pending"]) == 1
    text = report_path.with_suffix(".md").read_text(encoding="utf-8")
    assert "informational_pending=1" in text
    assert "informational pending：1 个单元" in text
    assert "## informational pending（记录项/备注，不影响退出码）" in text
    assert "tab_slide_notes" in text
    assert "pending 原因" not in text
    assert "- 无（硬门所需字段都已接线）" in text
    assert "- 无（当前全部硬门通过）" in text


def test_gate_pending_reason_in_top_and_failure_wording_consistent(
        tmp_path: Path, monkeypatch) -> None:
    reason = "deterministic: --no-deterministic：跳过第二跑 hash 对比"
    result = _failing_measure_result()
    result.update({
        "status": "pending", "failures": [], "pending": [reason],
        "informational_pending": [], "checks": {"page_gate_ok": True},
    })
    result["measure"].update({
        "status": "pending", "failures": [], "pending": [reason],
        "informational_pending": [],
        "metrics": {"deterministic": {"status": "pending", "gate": True}},
    })

    def fake_runner(*args, **kwargs):
        return dict(result)

    code, report, report_path = _run_main(tmp_path, monkeypatch, fake_runner)
    assert code == cli.EXIT_FAILED
    assert report["summary"]["pending"] == 1
    assert report["pending_reasons"] == [{"unit": "P/kletka", "lines": [reason]}]
    text = report_path.with_suffix(".md").read_text(encoding="utf-8")
    assert "pending 原因（gate pending，会阻止通过）" in text
    assert reason in text
    assert "## gate pending（硬门待接线/待冻结，不算通过）" in text
    assert "无硬门失败；但存在 gate pending" in text
    assert "全部硬门通过" not in text
    assert "## informational pending（记录项/备注，不影响退出码）" in text


def test_runner_exception_produces_error_report_entry(tmp_path: Path,
                                                       monkeypatch) -> None:
    def exploding_runner(*args, **kwargs):
        raise RuntimeError("boom from runner")

    code, report, report_path = _run_main(tmp_path, monkeypatch, exploding_runner)
    assert code == cli.EXIT_TOOL_ERROR
    unit = report["units"][0]
    assert unit["status"] == "error"
    assert unit["id"] == "kletka" and unit["class"] == "P"
    assert unit["instrument"] == "bass"
    assert "RuntimeError: boom from runner" in unit["error"]
    assert report["summary"]["error"] == 1
    assert report["gate_summary"]["error"] == 1
    assert report_path.is_file()
    text = report_path.with_suffix(".md").read_text(encoding="utf-8")
    assert "## 错误" in text and "boom from runner" in text
    # 报告也写到 review 根，index 以本次 report 为准
    review_report = tmp_path / "assessment" / "review" / "report.json"
    index = json.loads((tmp_path / "assessment" / "review" / "index.json")
                       .read_text(encoding="utf-8"))
    assert json.loads(review_report.read_text(encoding="utf-8"))["units"][0]["status"] == "error"
    assert index["units"][0]["id"] == "kletka"
    assert index["units"][0]["status"] == "error"


def test_update_review_index_summary_merges_and_keeps_other_units(tmp_path: Path) -> None:
    review_root = tmp_path / "review"
    review_root.mkdir(parents=True)
    (review_root / "index.json").write_text(json.dumps({
        "schema_version": 1, "mode": "assessment", "run": "old",
        "cpp_only_top_level": {"keep": True},
        "units": [
            {"class": "V", "instrument": "bass", "id": "stale_unit", "status": "pass",
             "dev_only": True, "pending": [], "informational_pending": [],
             "stages": ["recognition", "purify"]},
            {"class": "P", "instrument": "bass", "id": "kletka", "cpp_extra": 7,
             "stages": ["recognition", "purify", "skeleton", "measure", "write"]},
        ],
    }, ensure_ascii=False), encoding="utf-8")
    report = {
        "until": "measure", "run_name": "new-run", "generated_at": "2026-12-15T00:00:00",
        "summary": {"units": 1, "pass": 1, "fail": 0, "pending": 0, "error": 0},
        "exit_code": 0, "formal": True,
        "gate_summary": {"units": 1, "pass": 0, "fail": 1, "pending": 0, "error": 0},
        "degraded": [],
        "units": [
            {"id": "night_dancer", "class": "P", "instrument": "bass",
             "status": "pass", "mode": "measure", "measure": {}},
            {"id": "kletka", "class": "P", "instrument": "bass",
             "status": "pass", "mode": "measure", "measure": {}},
        ],
    }
    path = cli._update_review_index_summary(review_root, report)
    index = json.loads(path.read_text(encoding="utf-8"))
    # 本次未跑的旧单元保留；匹配到的旧条目原位更新并保留 C++ 字段；新单元追加。
    assert [(unit["class"], unit["instrument"], unit["id"]) for unit in index["units"]] == [
        ("V", "bass", "stale_unit"), ("P", "bass", "kletka"),
        ("P", "bass", "night_dancer")]
    kletka = next(unit for unit in index["units"] if unit["id"] == "kletka")
    assert kletka["cpp_extra"] == 7
    assert kletka["instrument"] == "bass"
    assert kletka["stages"] == [
        "recognition", "purify", "skeleton", "measure", "write"]
    night = next(unit for unit in index["units"] if unit["id"] == "night_dancer")
    assert night["stages"] == ["recognition", "purify", "skeleton", "measure"]
    # 非 units 顶层字段/索引保留
    assert index["cpp_only_top_level"] == {"keep": True}
    assert index["run"] == "new-run"
    # summary/gate_summary/exit_code 按合并后的 3 个单元重算（非本次 report 的 1 个）
    assert index["formal"] is True
    assert index["summary"]["units"] == 3 and index["summary"]["pass"] == 3
    assert index["summary"]["truth_units"] == 2
    assert index["summary"]["dev_smoke_units"] == 1
    assert index["gate_summary"]["pass"] == 3
    assert index["exit_code"] == 0
    assert index["degraded"] == []
