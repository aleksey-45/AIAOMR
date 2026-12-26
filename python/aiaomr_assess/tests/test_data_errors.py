"""评估数据错误必须落到约定口径：坏 expected/manifest → 数据错误（退出码 2），缺图不记 pass。"""
from __future__ import annotations

import json
from pathlib import Path

import pytest
from aiaomr_assess.cli import cli_measure, cli_prepare, cli_run, cli_units


def _unit(unit_dir: Path, images: list[Path] | None = None) -> cli_units.Unit:
    return cli_units.Unit(cls="P", instrument="bass", unit_id="x", path=unit_dir,
                          manifest={"display_name": "x"}, images=images or [])


def test_dev_only_missing_images_is_error(tmp_path: Path) -> None:
    out_root = tmp_path / "out"
    review_root = tmp_path / "review"
    cli_run.allow_clean_root(out_root)
    cli_run.register_review_root(review_root)
    unit = _unit(tmp_path, [tmp_path / "missing.png"])
    result = cli_measure.run_measure_smoke_unit(Path("no-such-exe"), unit, out_root,
                                                review_root, 1)
    assert result["status"] == "error"
    assert result["smoke"]["ok"] is False
    assert any("缺图" in problem for problem in result["smoke"]["problems"])


def test_prepare_skeleton_wraps_undecodable_expected(tmp_path: Path) -> None:
    expected_dir = tmp_path / "expected"
    expected_dir.mkdir()
    (expected_dir / "skeleton.json").write_bytes(b"\xff\xfe\x00")
    with pytest.raises(cli_prepare._DataError):
        cli_prepare._prepare_skeleton([_unit(tmp_path)])


def test_prepare_skeleton_wraps_schema_error(tmp_path: Path) -> None:
    expected_dir = tmp_path / "expected"
    expected_dir.mkdir()
    (expected_dir / "skeleton.json").write_text(json.dumps({"schema_version": 99}),
                                                encoding="utf-8")
    with pytest.raises(cli_prepare._DataError):
        cli_prepare._prepare_skeleton([_unit(tmp_path)])


def test_discover_wraps_undecodable_manifest(tmp_path: Path,
                                             monkeypatch: pytest.MonkeyPatch) -> None:
    monkeypatch.setattr(cli_units, "ASSESSMENT", tmp_path / "assessment")
    unit_dir = tmp_path / "assessment" / "P" / "bass" / "x"
    unit_dir.mkdir(parents=True)
    (unit_dir / "manifest.json").write_bytes(b"\xff\xfe\x00")
    with pytest.raises(cli_units.UnitError):
        cli_units.discover()
