"""staff_truth 单元同时跑 measure 门（路由 / 状态合并）测试。"""
from __future__ import annotations

import json
from pathlib import Path

from aiaomr_assess.cli import cli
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


def test_staff_unit_forwards_relation_only_and_pending(tmp_path: Path,
                                                      monkeypatch) -> None:
    _install_fake_pipeline(monkeypatch, actual_slide_measures(), cell_count=1)
    captured: dict = {}

    def fake_evaluate(*args, **kwargs):
        captured.update(kwargs)
        return {**_staff_evaluation(status="pending"),
                "pending": ["legato_slide_to pending explanation"]}

    monkeypatch.setattr(cli.staff_mod, "evaluate", fake_evaluate)
    unit = _staff_unit(tmp_path)
    unit.manifest["staff_truth"] = {**STAFF_MANIFEST["staff_truth"],
                                    "relation_only": True}
    result = cli.run_staff_unit(
        tmp_path / "aiaomr.exe", unit, tmp_path / "out", _review_root(tmp_path), 10,
        expected=expected_slide_cells(), deterministic=True)
    assert captured.get("relation_only") is True
    assert result["status"] == "pending"
    assert result["pending"] == ["staff: legato_slide_to pending explanation"]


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
