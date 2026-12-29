"""assessment class/instrument/unit 布局：发现校验、--set/--instrument 选择与分组摘要。"""
from __future__ import annotations

import json
import shutil
from pathlib import Path
from types import SimpleNamespace
from typing import Any

import pytest
from aiaomr_assess.cli import cli, cli_units
from aiaomr_assess.harness import harness_report
from aiaomr_assess.report import report as report_mod
from aiaomr_assess.report import report_c6
from conftest import report_envelope, write_json


def _write_unit(root: Path, cls: str, instrument: str, unit_id: str, *,
                truth: bool = True, manifest_instrument: str | None = None,
                declared_class: str | None = None) -> Path:
    directory = root / "assessment" / cls / instrument / unit_id
    (directory / "images").mkdir(parents=True, exist_ok=True)
    (directory / "images" / "page_001.png").write_bytes(b"png")
    manifest = {
        "schema_version": 1,
        "id": unit_id,
        "display_name": unit_id,
        "class": cls if declared_class is None else declared_class,
        "instrument": instrument if manifest_instrument is None else manifest_instrument,
        "source": {"kind": "scan", "origin_name": unit_id, "license": "internal-only"},
        "images": ["images/page_001.png"],
        "truth": {"type": "json", "path": f"truth/{unit_id}.json"} if truth else None,
    }
    (directory / "manifest.json").write_text(
        json.dumps(manifest, ensure_ascii=False), encoding="utf-8")
    return directory


@pytest.fixture
def nested_assessment(tmp_path: Path, monkeypatch: pytest.MonkeyPatch) -> Path:
    _write_unit(tmp_path, "P", "bass", "kletka")
    _write_unit(tmp_path, "P", "bass", "fire_bird", truth=False)
    _write_unit(tmp_path, "P", "guitar", "plan_b")
    _write_unit(tmp_path, "P", "piano", "parade")
    _write_unit(tmp_path, "V", "bass", "hanabi")
    monkeypatch.setattr(cli_units, "ASSESSMENT", tmp_path / "assessment")
    return tmp_path


def _args(*, case: str | None = None, set_arg: str | None = None,
          instrument: str | None = None, until: str = "measure") -> SimpleNamespace:
    return SimpleNamespace(case=case, set=set_arg, instrument=instrument, until=until)


def test_discover_reads_nested_layout_and_instrument(nested_assessment: Path) -> None:
    units = cli_units.discover(include_dev_only=True)
    assert [(unit.cls, unit.instrument, unit.unit_id) for unit in units] == [
        ("P", "bass", "fire_bird"),
        ("P", "bass", "kletka"),
        ("P", "guitar", "plan_b"),
        ("P", "piano", "parade"),
        ("V", "bass", "hanabi"),
    ]
    kletka = next(unit for unit in units if unit.unit_id == "kletka")
    assert kletka.path == nested_assessment / "assessment/P/bass/kletka"
    assert kletka.images == [kletka.path / "images" / "page_001.png"]
    # truth=null 的 dev-only 单元只在 include_dev_only（--until measure）下出现。
    assert [unit.unit_id for unit in cli_units.discover()] == [
        "kletka", "plan_b", "parade", "hanabi"]


def test_discover_rejects_instrument_mismatch_duplicate_and_flat_layout(
        tmp_path: Path, monkeypatch: pytest.MonkeyPatch) -> None:
    monkeypatch.setattr(cli_units, "ASSESSMENT", tmp_path / "assessment")
    _write_unit(tmp_path, "P", "bass", "mismatch", manifest_instrument="piano")
    with pytest.raises(cli_units.UnitError, match="manifest.instrument='piano' 与父目录 'bass'"):
        cli_units.discover()

    shutil.rmtree(tmp_path / "assessment/P/bass/mismatch")
    _write_unit(tmp_path, "P", "bass", "ok")
    _write_unit(tmp_path, "P", "piano", "ok")
    with pytest.raises(cli_units.UnitError, match="重复 unit id 'ok'"):
        cli_units.discover()

    shutil.rmtree(tmp_path / "assessment/P/bass/ok")
    shutil.rmtree(tmp_path / "assessment/P/piano/ok")
    flat = tmp_path / "assessment/P/legacy_flat"
    flat.mkdir(parents=True)
    (flat / "manifest.json").write_text("{}", encoding="utf-8")
    with pytest.raises(cli_units.UnitError, match="未知 instrument 目录"):
        cli_units.discover()


def test_set_and_instrument_filters(nested_assessment: Path) -> None:
    def ids(**kwargs: Any) -> list[str]:
        return [unit.unit_id for unit in cli._select_units(_args(**kwargs))]

    assert ids(set_arg="assessment/P") == ["fire_bird", "kletka", "plan_b", "parade"]
    assert ids(set_arg="assessment/P", until="purify") == ["kletka", "plan_b", "parade"]
    assert ids(set_arg="assessment/P/piano") == ["parade"]
    assert ids(set_arg="assessment/P/bass") == ["fire_bird", "kletka"]
    assert ids(set_arg="assessment/P", instrument="guitar") == ["plan_b"]
    assert ids(set_arg="P/bass") == ["fire_bird", "kletka"]
    assert ids(instrument="bass") == ["fire_bird", "kletka", "hanabi"]
    assert ids(instrument="bass,guitar") == ["fire_bird", "kletka", "plan_b", "hanabi"]
    assert ids(set_arg="assessment/P/piano", instrument="bass") == []
    assert ids(case="kletka") == ["kletka"]
    assert ids(case="kletka", instrument="bass") == ["kletka"]
    assert ids(case="kletka", instrument="piano") == []
    with pytest.raises(ValueError, match="缺少 class 目录"):
        ids(set_arg="assessment/foo")
    with pytest.raises(ValueError, match="--set 只接受 assessment"):
        ids(set_arg="assessment/P/drum")
    with pytest.raises(ValueError, match="--instrument 未知: drum"):
        ids(instrument="drum")


def test_summaries_group_by_instrument_and_gate_status() -> None:
    results = [
        {"instrument": "bass", "status": "pass", "gate_status": "pass"},
        {"instrument": "bass", "status": "fail", "gate_status": "fail"},
        {"instrument": "piano", "status": "pass", "gate_status": "fail"},
    ]
    summary = cli._summarize(results)
    assert summary["units"] == 3 and summary["pass"] == 2 and summary["fail"] == 1
    assert summary["by_instrument"] == {
        "bass": {"units": 2, "pass": 1, "fail": 1, "pending": 0, "error": 0},
        "piano": {"units": 1, "pass": 1, "fail": 0, "pending": 0, "error": 0},
    }
    gate = cli._gate_summary(results)
    assert gate["pass"] == 1 and gate["fail"] == 2
    assert gate["by_instrument"]["piano"] == {
        "units": 1, "pass": 0, "fail": 1, "pending": 0, "error": 0}


def test_summaries_split_truth_and_dev_only_smoke_without_changing_pass_total() -> None:
    results = [
        {"instrument": "bass", "status": "pass", "gate_status": "fail", "dev_only": False},
        {"instrument": "bass", "status": "fail", "gate_status": "fail", "dev_only": False},
        {"instrument": "piano", "status": "pass", "gate_status": "pass", "dev_only": True},
        {"instrument": "piano", "status": "error", "gate_status": "error", "dev_only": True},
    ]
    summary = cli._summarize(results)
    # pass 总数保留（2 = truth 1 + dev-only smoke 1），不因拆分改变口径。
    assert summary["units"] == 4 and summary["pass"] == 2
    assert summary["truth_units"] == 2 and summary["truth_pass"] == 1
    assert summary["dev_smoke_units"] == 2 and summary["dev_smoke_pass"] == 1
    gate = cli._gate_summary(results)
    # gate 用降级前 gate_status：formal 降级的 truth 单元在 summary 算 pass、gate 不算。
    assert gate["pass"] == 1 and gate["fail"] == 2 and gate["error"] == 1
    assert gate["truth_units"] == 2 and gate["truth_pass"] == 0
    assert gate["dev_smoke_units"] == 2 and gate["dev_smoke_pass"] == 1
    report = report_envelope([], summary={**summary, "informational_pending_units": 0})
    text = report_mod.render_markdown(report)
    assert "- 口径拆分：truth_units=2 truth_pass=1；dev_smoke_units=2 dev_smoke_pass=1" in text


def test_report_header_derives_truth_dev_split_for_legacy_summary() -> None:
    units = [
        {"id": "truth_unit", "class": "P", "status": "pass", "dev_only": False},
        {"id": "dev_unit", "class": "P", "status": "fail", "dev_only": True},
    ]
    report = report_envelope(units)
    text = report_mod.render_markdown(report)
    assert "- 口径拆分：truth_units=1 truth_pass=1；dev_smoke_units=1 dev_smoke_pass=0" in text


def test_harness_load_unit_inputs_finds_nested_unit(
        tmp_path: Path, monkeypatch: pytest.MonkeyPatch) -> None:
    root = tmp_path / "assessment"
    _write_unit(tmp_path, "V", "bass", "hanabi")
    monkeypatch.setattr(harness_report, "ASSESSMENT", root)
    manifest, unit_path, dump_dir = harness_report.load_unit_inputs(
        "hanabi", tmp_path / "dumps")
    assert manifest is not None and manifest["instrument"] == "bass"
    assert unit_path == root / "V" / "bass" / "hanabi"
    assert dump_dir == tmp_path / "dumps" / "hanabi" / "dump"
    assert harness_report.load_unit_inputs("missing", tmp_path / "dumps")[0] is None


def test_source_kind_reads_nested_manifest(tmp_path: Path) -> None:
    write_json(tmp_path / "assessment/P/piano/parade/manifest.json", {
        "class": "P", "instrument": "piano", "source": {"kind": "scan"}})
    assert report_c6._source_kind(
        {"class": "P", "id": "parade", "instrument": "piano"}, tmp_path) == "scan"
    assert report_c6._source_kind({"class": "P", "id": "parade"}, tmp_path) == "scan"
    assert report_c6._source_kind({"class": "P", "id": "absent"}, tmp_path) == "unknown"


def test_discover_accepts_unknown_and_clarinet_instruments(
        tmp_path: Path, monkeypatch: pytest.MonkeyPatch) -> None:
    # D8：schema 已允许 instrument=unknown/clarinet；发现与静态检查的 INSTRUMENTS 必须同步。
    monkeypatch.setattr(cli_units, "ASSESSMENT", tmp_path / "assessment")
    _write_unit(tmp_path, "P", "unknown", "mystery")
    _write_unit(tmp_path, "P", "clarinet", "viii_get_together")
    units = cli_units.discover(include_dev_only=True)
    assert sorted(unit.unit_id for unit in units) == ["mystery", "viii_get_together"]
    # 其它未知 instrument 目录仍被拒（退出码 2 的数据错误）。
    _write_unit(tmp_path, "P", "drums", "beat")
    with pytest.raises(cli_units.UnitError, match="未知 instrument"):
        cli_units.discover()
