"""manifest 路径必须落在单元目录内：绝对路径 / `..` / 软链接逃逸一律拒绝。"""
from __future__ import annotations

import importlib.util
import json
import sys
from pathlib import Path
from types import ModuleType

import pytest
from aiaomr_assess.cli import cli_units
from aiaomr_assess.core.unit_paths import UnitPathError, resolve_unit_path

ROOT = Path(__file__).resolve().parents[3]


def _load_check_units() -> ModuleType:
    spec = importlib.util.spec_from_file_location(
        "aiaomr_check_units", ROOT / "tools" / "assessment" / "check_units.py")
    assert spec is not None and spec.loader is not None
    module = importlib.util.module_from_spec(spec)
    sys.modules[spec.name] = module  # dataclass 需要能从 sys.modules 找到模块命名空间
    spec.loader.exec_module(module)
    return module


def _manifest(unit_id: str, **overrides: object) -> dict:
    manifest: dict = {
        "schema_version": 1,
        "id": unit_id,
        "display_name": unit_id,
        "class": "P",
        "instrument": "bass",
        "source": {"kind": "scan", "origin_name": unit_id, "license": "internal-only"},
        "images": ["images/page_001.png"],
        "truth": {"type": "json", "path": f"truth/{unit_id}.json"},
    }
    manifest.update(overrides)
    return manifest


def _write_unit(root: Path, unit_id: str, **overrides: object) -> Path:
    directory = root / "assessment" / "P" / "bass" / unit_id
    (directory / "images").mkdir(parents=True, exist_ok=True)
    (directory / "images" / "page_001.png").write_bytes(b"png")
    (directory / "truth").mkdir(exist_ok=True)
    (directory / "truth" / f"{unit_id}.json").write_text("{}", encoding="utf-8")
    (directory / "manifest.json").write_text(
        json.dumps(_manifest(unit_id, **overrides), ensure_ascii=False), encoding="utf-8")
    return directory


def test_resolve_unit_path_accepts_inner_paths_and_rejects_escapes(tmp_path: Path) -> None:
    unit = tmp_path / "unit"
    (unit / "images").mkdir(parents=True)
    assert resolve_unit_path(unit, "images/page_001.png") == unit / "images" / "page_001.png"
    for bad in ("../outside.png", "images/../../outside.png", "/etc/passwd",
                "C:/Windows/system32/drivers/etc/hosts", "", None, 3):
        with pytest.raises(UnitPathError):
            resolve_unit_path(unit, bad)


def test_resolve_unit_path_rejects_symlink_escape(tmp_path: Path) -> None:
    unit = tmp_path / "unit"
    unit.mkdir()
    outside = tmp_path / "outside.png"
    outside.write_bytes(b"png")
    link = unit / "link.png"
    try:
        link.symlink_to(outside)
    except (OSError, NotImplementedError):
        pytest.skip("当前环境不能创建符号链接")
    with pytest.raises(UnitPathError):
        resolve_unit_path(unit, "link.png")


@pytest.mark.parametrize("overrides", [
    {"images": ["../escape/images/page_001.png"]},
    {"truth": {"type": "json", "path": "../escape/truth.json"}},
    {"truth": {"type": "json", "path": str(Path("C:/Windows/win.ini"))}},
    {"staff_truth": {"truth": "../escape/staff.json"}},
])
def test_discover_rejects_paths_escaping_unit(
        tmp_path: Path, monkeypatch: pytest.MonkeyPatch, overrides: dict) -> None:
    monkeypatch.setattr(cli_units, "ASSESSMENT", tmp_path / "assessment")
    _write_unit(tmp_path, "escape", **overrides)
    with pytest.raises(cli_units.UnitError, match="路径越出单元目录"):
        cli_units.discover()


def test_check_units_marks_escaping_paths_invalid(
        tmp_path: Path, monkeypatch: pytest.MonkeyPatch) -> None:
    module = _load_check_units()
    monkeypatch.setattr(module, "ASSESSMENT", tmp_path / "assessment")
    good = _write_unit(tmp_path, "good")
    assert module.check_unit(good).status == "ready"
    for unit_id, overrides in (("bad_image", {"images": ["../good/images/page_001.png"]}),
                               ("bad_truth", {"truth": {"type": "json",
                                                        "path": "../good/truth/good.json"}})):
        unit = _write_unit(tmp_path, unit_id, **overrides)
        result = module.check_unit(unit)
        assert result.status == "invalid", result
        assert "path" in result.detail


def test_check_units_flags_duplicate_unit_ids(
        tmp_path: Path, monkeypatch: pytest.MonkeyPatch) -> None:
    module = _load_check_units()
    monkeypatch.setattr(module, "ASSESSMENT", tmp_path / "assessment")
    _write_unit(tmp_path, "twin")
    second = tmp_path / "assessment" / "P" / "piano" / "twin"
    (second / "images").mkdir(parents=True)
    (second / "images" / "page_001.png").write_bytes(b"png")
    (second / "truth").mkdir()
    (second / "truth" / "twin.json").write_text("{}", encoding="utf-8")
    (second / "manifest.json").write_text(
        json.dumps(_manifest("twin", instrument="piano"), ensure_ascii=False), encoding="utf-8")
    _units, errors = module.iter_units()
    duplicates = [result for result in errors if "duplicate unit id" in result.detail]
    assert len(duplicates) == 1
    assert duplicates[0].unit == "twin"
    assert duplicates[0].status == "invalid"
    assert "P/bass/twin" in duplicates[0].detail
