"""C5：--formal 不隐藏 gate 失败 + runner 异常产 error report + index 以本次 report 为准。"""
from __future__ import annotations

import json
from pathlib import Path
from typing import Any

from aiaomr_assess.cli import cli, cli_notes, cli_run
from aiaomr_assess.measure import measure as measure_mod


class _Unit:
    def __init__(self, cls: str = "P", unit_id: str = "kletka") -> None:
        self.unit_id = unit_id
        self.cls = cls
        self.display_name = unit_id
        self.images = [Path("page_001.png")]
        self.manifest: dict[str, Any] = {}
        self.is_dev_only = False
        self.path = Path("assessment") / cls / unit_id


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
        "dev_only": False, "status": "fail", "final_gp5": "x.gp5", "exit_code": 0,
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


def test_formal_does_not_demote_without_final_gp5(tmp_path: Path,
                                                  monkeypatch) -> None:
    result = _failing_measure_result()
    result["final_gp5"] = None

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


def test_write_notes_show_lossy_and_strict() -> None:
    notes = cli_notes.build_write_notes([{
        "class": "P", "id": "kletka",
        "write": {"lossy": True, "strict": False,
                  "lossy_reasons": [{"code": "repeat_count_defaulted", "message": "x"}]},
    }])
    assert len(notes) == 1
    assert "lossy=True" in notes[0]
    assert "strict=False" in notes[0]
    assert "repeat_count_defaulted" in notes[0]
    assert notes[0].startswith("write 口径 `P/kletka`")


def test_events_review_errors_extracted_for_report() -> None:
    errors = [{"stage": "measure", "operation": "copy", "message": "denied"}]
    events = [
        {"event": "run.finished", "data": {"review_errors": []}},
        {"event": "run.finished", "data": {"review_errors": errors}},
    ]
    assert cli_run.events_review_errors(events) == errors
    assert cli_run.events_review_errors([{"event": "run.finished", "data": {}}]) == []


def test_runner_exception_produces_error_report_entry(tmp_path: Path,
                                                       monkeypatch) -> None:
    def exploding_runner(*args, **kwargs):
        raise RuntimeError("boom from runner")

    code, report, report_path = _run_main(tmp_path, monkeypatch, exploding_runner)
    assert code == cli.EXIT_TOOL_ERROR
    unit = report["units"][0]
    assert unit["status"] == "error"
    assert unit["id"] == "kletka" and unit["class"] == "P"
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


def test_missing_thresholds_in_runner_produces_error_report(tmp_path: Path,
                                                             monkeypatch) -> None:
    """坏/缺阈值文件不静默回退：ThresholdError 进 error 条目 + exit 2。"""
    def runner(*args, **kwargs):
        return measure_mod.load_measure_thresholds(tmp_path)  # tmp 无 thresholds.toml

    code, report, _ = _run_main(tmp_path, monkeypatch, runner)
    assert code == cli.EXIT_TOOL_ERROR
    unit = report["units"][0]
    assert unit["status"] == "error"
    assert "ThresholdError" in unit["error"]
    assert "拒绝静默回退" in unit["error"]
    assert report["summary"]["error"] == 1


def test_formal_does_not_demote_runner_error(tmp_path: Path, monkeypatch) -> None:
    def exploding_runner(*args, **kwargs):
        raise RuntimeError("boom")

    code, report, _ = _run_main(tmp_path, monkeypatch, exploding_runner, formal=True)
    assert code == cli.EXIT_TOOL_ERROR
    unit = report["units"][0]
    assert unit["status"] == "error"
    assert unit["formal"] is True and unit["gate_status"] == "error"
    assert unit["degraded"] == []
    assert report["summary"]["error"] == 1
    assert report["gate_summary"]["error"] == 1
    assert report["degraded"] == []


def test_update_review_index_summary_uses_current_report_units(tmp_path: Path) -> None:
    review_root = tmp_path / "review"
    review_root.mkdir(parents=True)
    (review_root / "index.json").write_text(json.dumps({
        "schema_version": 1, "mode": "assessment", "run": "old",
        "cpp_only_top_level": {"keep": True},
        "units": [
            {"class": "V", "id": "stale_unit", "stages": ["recognition", "purify"]},
            {"class": "P", "id": "kletka", "cpp_extra": 7,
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
            {"id": "night_dancer", "class": "P", "status": "pass", "mode": "measure",
             "measure": {}},
            {"id": "kletka", "class": "P", "status": "pass", "mode": "measure",
             "measure": {}},
        ],
    }
    path = cli._update_review_index_summary(review_root, report)
    index = json.loads(path.read_text(encoding="utf-8"))
    # 旧单元不残留；单位顺序 = 本次 report；匹配到的旧条目保留 C++ 字段
    assert [(unit["class"], unit["id"]) for unit in index["units"]] == [
        ("P", "night_dancer"), ("P", "kletka")]
    assert all(unit["id"] != "stale_unit" for unit in index["units"])
    kletka = next(unit for unit in index["units"] if unit["id"] == "kletka")
    assert kletka["cpp_extra"] == 7
    assert kletka["stages"] == [
        "recognition", "purify", "skeleton", "measure", "write"]
    night = next(unit for unit in index["units"] if unit["id"] == "night_dancer")
    assert night["stages"] == ["recognition", "purify", "skeleton", "measure"]
    # 非 units 顶层字段/索引保留
    assert index["cpp_only_top_level"] == {"keep": True}
    assert index["run"] == "new-run"
    assert index["summary"]["pass"] == 1
    assert index["exit_code"] == 0
    # formal/gate 与 report 一致
    assert index["formal"] is True
    assert index["gate_summary"] == report["gate_summary"]
    assert index["degraded"] == []


def test_update_review_index_summary_failure_is_visible(tmp_path: Path,
                                                        monkeypatch) -> None:
    """A9：index 写失败不再只 stderr exit 0；写入 report.index_error 并返回工具错误。"""
    def fake_runner(*args, **kwargs):
        return {
            "id": "kletka", "class": "P", "display_name": "kletka",
            "mode": "measure", "dev_only": False, "status": "pass",
            "exit_code": 0, "checks": {"page_gate_ok": True},
            "measure": {}, "metrics": {}, "failures": [], "pending": [],
        }

    def broken_index(review_root, report):
        raise OSError("index disk full")

    monkeypatch.setattr(cli, "_update_review_index_summary", broken_index)
    code, report, report_path = _run_main(tmp_path, monkeypatch, fake_runner)
    assert code == cli.EXIT_TOOL_ERROR
    assert "index disk full" in report["index_error"]
    assert any("review index 写失败" in note for note in report["notes_detail"])
    assert "review index 写失败" in report_path.with_suffix(".md").read_text(
        encoding="utf-8")
    # report 里的 exit_code 同步为当前退出码
    assert report["exit_code"] == cli.EXIT_TOOL_ERROR
