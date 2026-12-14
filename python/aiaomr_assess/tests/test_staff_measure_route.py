"""task-8：staff_truth 单元同时跑 measure 门（路由 / 状态合并 / report）测试。"""
from __future__ import annotations

import json
from pathlib import Path

from aiaomr_assess.cli import cli
from aiaomr_assess.report import report as report_mod
from conftest import (  # type: ignore[import-not-found]
    actual_slide_measures,
    column,
    expected_slide_cells,
    write_skeleton_dump,
    write_tab_dump,
)

STAFF_MANIFEST = {
    "truth": {"type": "gp5", "path": "truth/unit.gp5"},
    "staff_truth": {"truth": "truth/staff_symbols_truth.json"},
}


class FakeUnit:
    def __init__(self, unit_id: str, path: Path, manifest: dict, cls: str = "P") -> None:
        self.unit_id = unit_id
        self.cls = cls
        self.path = path
        self.manifest = manifest
        self.images: list[Path] = []

    @property
    def display_name(self) -> str:
        return str(self.manifest.get("display_name", self.unit_id))

    @property
    def is_dev_only(self) -> bool:
        return self.manifest.get("truth") is None


def _staff_evaluation(*, status: str = "pass", failures: list[str] | None = None) -> dict:
    return {"status": status, "checks": {}, "gated_counts": True, "metrics": {},
            "count_mismatch": [], "accidental_checks": [],
            "failures": list(failures or [])}


def _install_fake_pipeline(monkeypatch, measures, *, cell_count: int = 1,
                           measure_dump: bool = True, calls: list | None = None,
                           staff_status: str = "pass",
                           purify_checks: dict | None = None) -> None:
    """monkeypatch 掉 CLI/review/truth；dump 用真实 measure/skeleton 构造器写盘。"""

    def fake_run_cli(exe, unit, out_dir, review_root, timeout, until, **kwargs):
        out_dir = Path(out_dir)
        write_skeleton_dump(out_dir, cell_count)
        if measure_dump:
            write_tab_dump(out_dir, measures)
        staff_dir = out_dir / "dump" / "staff"
        staff_dir.mkdir(parents=True, exist_ok=True)
        (staff_dir / "staff.json").write_text("{}", encoding="utf-8")
        if calls is not None:
            calls.append(out_dir)
        return {"status": "ok", "exit_code": 0,
                "stdout": json.dumps({"event": "run.finished"}),
                "stderr": "", "duration_ms": 1, "command": ["fake"]}

    monkeypatch.setattr(cli, "run_cli", fake_run_cli)
    monkeypatch.setattr(cli, "check_purify",
                        lambda unit, out_dir, review_dir: {
                            "checks": dict(purify_checks or {})})
    monkeypatch.setattr(cli, "copy_skeleton_review", lambda out_dir, review_dir: [])
    monkeypatch.setattr(cli, "copy_measure_review", lambda out_dir, review_dir: [])
    monkeypatch.setattr(cli.staff_mod, "load_truth",
                        lambda unit_path, manifest: object())
    monkeypatch.setattr(cli.staff_mod, "evaluate",
                        lambda *args, **kwargs: _staff_evaluation(status=staff_status))


def _staff_unit(tmp_path: Path, unit_id: str = "old_man_and_sea") -> FakeUnit:
    return FakeUnit(unit_id, tmp_path / "unit" / unit_id, dict(STAFF_MANIFEST))


def _review_root(tmp_path: Path) -> Path:
    """受控 review 根（P0-1）：测试 fixture 以 tmp_path 为仓库基，登记后 _clean 才允许清理。"""
    return cli.review_root_for(str(tmp_path / "assessment" / "review"), root=tmp_path)


def test_staff_and_measure_pass_unit_passes(tmp_path: Path, monkeypatch) -> None:
    calls: list[Path] = []
    _install_fake_pipeline(monkeypatch, actual_slide_measures(), cell_count=1,
                           calls=calls)
    unit = _staff_unit(tmp_path)
    result = cli.run_staff_unit(
        tmp_path / "aiaomr.exe", unit, tmp_path / "out", _review_root(tmp_path), 10,
        expected=expected_slide_cells(), deterministic=True)
    assert result["status"] == "pass", result["failures"]
    assert result["mode"] == "staff"
    assert result["staff"]["status"] == "pass"
    assert result["measure"]["status"] == "pass"
    assert result["measure"]["metrics"]["tab_slide_notes"]["status"] == "pass"
    assert result["measure"]["metrics"]["tab_slide_notes"]["actual"] == 2
    assert result["measure"]["truth"]["scope_display_cells"] == 1
    assert len(calls) == 2  # deterministic 默认跑第二遍
    assert result["second_run"]["exit_code"] == 0


def test_staff_pass_measure_slide_missing_fails(tmp_path: Path, monkeypatch) -> None:
    measures = actual_slide_measures()
    measures[0]["columns"] = [column(0.2, [{"string": 2, "fret": 12,
                                           "slide_in": "intoFromBelow"}]),
                              column(0.5, [{"string": 2, "fret": 8}])]
    _install_fake_pipeline(monkeypatch, measures, cell_count=1)
    unit = _staff_unit(tmp_path)
    result = cli.run_staff_unit(
        tmp_path / "aiaomr.exe", unit, tmp_path / "out", _review_root(tmp_path), 10,
        expected=expected_slide_cells(), deterministic=False)
    assert result["staff"]["status"] == "pass"
    assert result["measure"]["status"] == "fail"
    assert result["status"] == "fail"
    assert any("tab_slide_notes" in line for line in result["failures"])
    assert any(line.startswith("measure: ") for line in result["failures"])


def test_staff_fail_keeps_unit_fail_when_measure_passes(tmp_path: Path,
                                                        monkeypatch) -> None:
    _install_fake_pipeline(monkeypatch, actual_slide_measures(), cell_count=1,
                           staff_status="fail")
    unit = _staff_unit(tmp_path)
    result = cli.run_staff_unit(
        tmp_path / "aiaomr.exe", unit, tmp_path / "out", _review_root(tmp_path), 10,
        expected=expected_slide_cells(), deterministic=True)
    assert result["staff"]["status"] == "fail"
    assert result["measure"]["status"] == "pass"
    assert result["status"] == "fail"


def test_class_match_false_fails_staff_unit_even_when_staff_and_measure_pass(
        tmp_path: Path, monkeypatch) -> None:
    """P0-12：auto+stub 的 class_match 进入硬门；staff/measure 都 pass 仍须 fail。"""
    _install_fake_pipeline(monkeypatch, actual_slide_measures(), cell_count=1,
                           purify_checks={"class_match": False})
    unit = _staff_unit(tmp_path)
    result = cli.run_staff_unit(
        tmp_path / "aiaomr.exe", unit, tmp_path / "out", _review_root(tmp_path), 10,
        expected=expected_slide_cells(), deterministic=True)
    assert result["staff"]["status"] == "pass"
    assert result["measure"]["status"] == "pass"
    assert result["checks"]["class_match"] is False
    assert result["status"] == "fail"


def test_staff_unit_without_expected_measure_unchanged(tmp_path: Path,
                                                       monkeypatch) -> None:
    calls: list[Path] = []
    _install_fake_pipeline(monkeypatch, actual_slide_measures(), cell_count=1,
                           measure_dump=False, calls=calls)
    unit = _staff_unit(tmp_path, "staff_gallery")
    result = cli.run_staff_unit(
        tmp_path / "aiaomr.exe", unit, tmp_path / "out", _review_root(tmp_path), 10,
        deterministic=True)
    assert result["status"] == "pass", result["failures"]
    assert "measure" not in result
    assert "expected_pending" not in result
    assert len(calls) == 1  # 没有 measure 门，不需要第二遍 CLI


def test_staff_unit_measure_dump_missing_is_error(tmp_path: Path, monkeypatch) -> None:
    _install_fake_pipeline(monkeypatch, actual_slide_measures(), cell_count=1,
                           measure_dump=False)
    unit = _staff_unit(tmp_path)
    result = cli.run_staff_unit(
        tmp_path / "aiaomr.exe", unit, tmp_path / "out", _review_root(tmp_path), 10,
        expected=expected_slide_cells(), deterministic=False)
    assert result["status"] == "error"
    assert result["measure"]["status"] == "error"
    assert "measure dump" in result["error"]


def test_main_passes_measure_expected_only_to_staff_units_with_expected(
        tmp_path: Path, monkeypatch) -> None:
    old_man = _staff_unit(tmp_path, "old_man_and_sea")
    gallery = _staff_unit(tmp_path, "staff_gallery")
    seen: dict[str, dict] = {}

    monkeypatch.setattr(cli, "discover",
                        lambda selected, include_dev_only: [old_man, gallery])
    monkeypatch.setattr(cli, "_prepare_measure",
                        lambda units: [(old_man, expected_slide_cells(), object())])

    def fake_staff_unit(exe, unit, out_root, review_root, timeout, **kwargs):
        seen[unit.unit_id] = kwargs
        return {"id": unit.unit_id, "class": unit.cls, "status": "pass",
                "mode": "staff", "staff": {"status": "pass"}, "measure": {}}

    monkeypatch.setattr(cli, "run_staff_unit", fake_staff_unit)
    monkeypatch.setattr(cli.report_writer, "write_report",
                        lambda report, path: None)
    monkeypatch.setattr(cli, "_update_review_index_summary",
                        lambda review_root, report: None)
    # P0-1：review 根受控；以 tmp_path 为仓库基，避免触碰真实 assessment/review。
    monkeypatch.setattr(cli, "ROOT", tmp_path)
    exe = tmp_path / "aiaomr.exe"
    exe.write_bytes(b"fake")
    code = cli.main([
        "--until", "measure", "--exe", str(exe),
        "--report", str(tmp_path / "report.json"),
        "--review-root", str(tmp_path / "assessment" / "review"),
    ])
    assert code == 0
    assert seen["old_man_and_sea"]["expected"] is not None
    assert seen["staff_gallery"]["expected"] is None
    assert seen["old_man_and_sea"]["deterministic"] is True


def _staff_measure_report_unit() -> dict:
    return {
        "id": "old_man_and_sea", "class": "P", "status": "fail",
        "mode": "staff", "dev_only": False,
        "review_dir": "assessment/review/ts/P/old_man_and_sea",
        "truth": {"type": "staff_symbols", "path": "unit/truth/staff_symbols_truth.json"},
        "staff": {"status": "pass"},
        "metrics": {},
        "failures": ["measure: tab_slide_notes: actual=1 expected=2"],
        "measure": {
            "status": "fail", "schema": "tab_columns", "record_only": False,
            "metrics": {
                "tab_note_f1": {"status": "pass", "gate": True, "value": 1.0,
                                "actual": 111, "expected": 111},
                "tab_slide_notes": {"status": "fail", "gate": True, "value": 0.6667,
                                    "actual": 1, "expected": 2},
            },
            "failures": ["tab_slide_notes: actual=1 expected=2"],
            "pending": [], "diff_cells": [11],
            "readable_cells": 17, "expected_cells": 17,
            "actual_notes": 111, "expected_notes": 111,
            "abstained": 0, "abstain_reasons": {}, "truth_conflicts": {},
            "conflicts_detail": [], "rests": {}, "rest_ablation": None,
            "truth": {"gp5_measures": 17, "scope_display_cells": 17,
                      "scope_notes": 111, "tie_in_total": 0,
                      "scope_kind": "printed_range",
                      "scope_printed_from": 1, "scope_printed_to": 38},
        },
    }


def test_report_renders_staff_and_measure_rows_for_same_unit() -> None:
    report = {
        "schema_version": 1, "generated_at": "2026-11-27T00:00:00",
        "mode": "measure", "until": "measure", "exe": {}, "out_root": "out",
        "review_root": "assessment/review/ts", "notes": "", "notes_detail": [],
        "units": [_staff_measure_report_unit()],
        "summary": {"units": 1, "pass": 0, "fail": 1, "pending": 0, "error": 0},
        "exit_code": 1,
    }
    text = report_mod.render_markdown(report)
    measure_header = next(line for line in text.splitlines()
                          if line.startswith("| class | id | status | kind"))
    # measure 表：同一单元有 measure 行，且 tab_slide 列显示 act/exp + 门状态
    assert "tab_slide act/exp" in measure_header
    assert "| P | old_man_and_sea | fail | truth |" in text
    assert "1/2 fail" in text
    # staff 表照旧仍列出该单元（unit 级 status 是 staff+measure 合并后的 fail）
    assert "## staff truth" in text
    assert "| P/old_man_and_sea | fail |" in text
    # expected 计数表优先用 measure truth（gp5=17），不是 staff truth
    assert "| old_man_and_sea | truth | 17 | 17 | 111 | 0 |" in text
