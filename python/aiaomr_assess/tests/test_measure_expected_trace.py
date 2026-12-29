"""measure expected 溯源：truth_sha256/expected_version/frozen_at/change_reason 冻结与回填。"""
from __future__ import annotations

import copy
import hashlib
import importlib.util
import json
import shutil
from datetime import datetime
from pathlib import Path
from types import ModuleType
from typing import Any

import pytest
from aiaomr_assess.measure import measure_expected as measure_expected_loader
from aiaomr_assess.measure import measure_truth as measure_truth_loader

ROOT = Path(__file__).resolve().parents[3]


def _sha256(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def _load_make_expected(monkeypatch: pytest.MonkeyPatch, root: Path) -> ModuleType:
    tools_dir = ROOT / "tools" / "assessment"
    monkeypatch.syspath_prepend(str(tools_dir))
    spec = importlib.util.spec_from_file_location(
        "aiaomr_make_expected", tools_dir / "make_expected.py")
    assert spec is not None and spec.loader is not None
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    module.ROOT = root
    module.ASSESSMENT = root / "assessment"
    return module


def _copy_unit(root: Path, rel: str, *, with_measure_expected: bool = False) -> Path:
    """把真实单元的 manifest/skeleton/truth 复制进 tmp 树（不带图片），用于冻结/回填测试。"""
    source = ROOT / "assessment" / rel
    target = root / "assessment" / rel
    (target / "expected").mkdir(parents=True)
    shutil.copy2(source / "manifest.json", target / "manifest.json")
    shutil.copy2(source / "expected" / "skeleton.json", target / "expected" / "skeleton.json")
    if with_measure_expected:
        shutil.copy2(source / "expected" / "measure.json",
                     target / "expected" / "measure.json")
    manifest = json.loads((source / "manifest.json").read_text(encoding="utf-8"))
    skeleton = json.loads((source / "expected" / "skeleton.json").read_text(encoding="utf-8"))
    for rel_file in {manifest["truth"]["path"], skeleton["truth"]["path"]}:
        dest = target / rel_file
        dest.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(source / rel_file, dest)
    return target


def _measure_expected_path(unit_dir: Path) -> Path:
    return unit_dir / "expected" / "measure.json"


def _read_measure_expected(unit_dir: Path) -> dict[str, Any]:
    return json.loads(_measure_expected_path(unit_dir).read_text(encoding="utf-8"))


def _parse_frozen_at(payload: dict[str, Any]) -> datetime:
    frozen_at = payload.get("frozen_at")
    assert isinstance(frozen_at, str) and frozen_at
    return datetime.fromisoformat(frozen_at)


def _recent(frozen_at: datetime) -> None:
    assert abs((datetime.now() - frozen_at).total_seconds()) < 300, frozen_at


def test_current_measure_expected_have_truth_trace_and_validate() -> None:
    paths = sorted(ROOT.glob("assessment/*/*/*/expected/measure.json"))
    assert len(paths) == 16, [path.parts[-4] for path in paths]
    for path in paths:
        unit_dir = path.parents[1]
        payload = json.loads(path.read_text(encoding="utf-8"))
        truth_path = measure_truth_loader.resolve_truth_path(unit_dir)
        truth = measure_truth_loader.load_measure_truth(truth_path)
        assert measure_expected_loader.validate_measure_expected(payload, truth) == [], unit_dir
        assert int(payload.get("expected_version", 0)) >= 2, unit_dir
        assert payload.get("frozen_at") != "2026-11-17", unit_dir
        assert isinstance(payload.get("change_reason"), str) and payload["change_reason"], unit_dir
        assert payload.get("truth_sha256") == _sha256(truth_path), unit_dir
        _parse_frozen_at(payload)


def test_validate_measure_expected_checks_truth_sha256_when_present() -> None:
    unit_dir = ROOT / "assessment" / "P" / "bass" / "kletka"
    payload = measure_expected_loader.load_measure_expected(unit_dir)
    assert payload is not None
    truth = measure_truth_loader.load_measure_truth(
        measure_truth_loader.resolve_truth_path(unit_dir))
    assert measure_expected_loader.validate_measure_expected(payload, truth) == []
    assert payload["truth_sha256"] == truth.sha256

    wrong = dict(payload, truth_sha256="0" * 64)
    errors = measure_expected_loader.validate_measure_expected(wrong, truth)
    assert any("truth_sha256 与 truth 文件不一致" in error for error in errors), errors
    bad_shape = dict(payload, truth_sha256="abc")
    errors = measure_expected_loader.validate_measure_expected(bad_shape, truth)
    assert any("truth_sha256='abc' 必须是 64 位小写 hex" in error for error in errors), errors
    # 旧 expected 没有 truth_sha256 仍兼容（不强行要求字段）。
    legacy = dict(payload)
    legacy.pop("truth_sha256")
    assert measure_expected_loader.validate_measure_expected(legacy, truth) == []


def test_freeze_measure_cli_writes_truth_hash_and_increments_version(
        tmp_path: Path, monkeypatch: pytest.MonkeyPatch) -> None:
    rel = "P/bass/aitsura_zenin_dousoukai"
    unit_dir = _copy_unit(tmp_path, rel)
    module = _load_make_expected(monkeypatch, tmp_path)
    name = unit_dir.name
    assert module.main(["--freeze-measure", "--unit", name]) == 3
    assert not _measure_expected_path(unit_dir).is_file()
    assert module.main(["--freeze-measure", "--unit", name, "--reason", "initial freeze"]) == 0
    first = _read_measure_expected(unit_dir)
    truth_path = measure_truth_loader.resolve_truth_path(unit_dir)
    truth = measure_truth_loader.load_measure_truth(truth_path)
    # measure truth 是 JSON；hash 取 measure truth，不是 skeleton 结构 stub 的 .gp。
    assert first["truth_sha256"] == _sha256(truth_path)
    assert first["truth_sha256"] != _sha256(unit_dir / "truth" / f"{name}.gp")
    assert first["expected_version"] == 1 and first["change_reason"] == "initial freeze"
    _recent(_parse_frozen_at(first))
    assert measure_expected_loader.validate_measure_expected(first, truth) == []

    assert module.main(["--freeze-measure", "--unit", name, "--reason", "second freeze"]) == 0
    second = _read_measure_expected(unit_dir)
    assert second["expected_version"] == 2 and second["change_reason"] == "second freeze"
    assert second["truth_sha256"] == first["truth_sha256"]
    assert second["cells"] == first["cells"]
    assert measure_expected_loader.validate_measure_expected(second, truth) == []
    assert module.main(["--backfill-trace", "--unit", name, "--reason", "x",
                       "--freeze-measure"]) == 3


def test_backfill_trace_only_updates_trace_fields_and_refuses_drift(
        tmp_path: Path, monkeypatch: pytest.MonkeyPatch) -> None:
    rel = "P/bass/kletka"
    unit_dir = _copy_unit(tmp_path, rel, with_measure_expected=True)
    module = _load_make_expected(monkeypatch, tmp_path)
    old = _read_measure_expected(unit_dir)
    # 模拟未回填的旧 expected：缺 truth_sha256/change_reason，frozen_at 为旧固定值。
    old.pop("truth_sha256", None)
    old.pop("change_reason", None)
    old["frozen_at"] = "2026-11-17"
    _measure_expected_path(unit_dir).write_text(
        json.dumps(old, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
    old = _read_measure_expected(unit_dir)
    old_bytes = _measure_expected_path(unit_dir).read_bytes()
    assert module.main(["--backfill-trace", "--unit", "kletka"]) == 3
    assert _measure_expected_path(unit_dir).read_bytes() == old_bytes
    assert module.main(["--backfill-trace", "--unit", "kletka",
                       "--reason", "v0.5.2 traceability backfill"]) == 0
    new = _read_measure_expected(unit_dir)
    changed = sorted(key for key in set(old) | set(new) if old.get(key) != new.get(key))
    assert changed == ["change_reason", "expected_version", "frozen_at", "truth_sha256"]
    assert new["expected_version"] == old["expected_version"] + 1
    assert new["change_reason"] == "v0.5.2 traceability backfill"
    truth_path = measure_truth_loader.resolve_truth_path(unit_dir)
    truth = measure_truth_loader.load_measure_truth(truth_path)
    assert new["truth_sha256"] == _sha256(truth_path)
    assert measure_expected_loader.validate_measure_expected(new, truth) == []
    _recent(_parse_frozen_at(new))

    # 内容与 truth 漂移时拒绝回填，不盖新 hash。
    drifted = dict(new)
    cells = copy.deepcopy(new["cells"])
    mutated = False
    for cell in cells:
        for beat in cell.get("beats") or []:
            if beat.get("notes"):
                beat["notes"][0]["fret"] = int(beat["notes"][0]["fret"]) + 1
                mutated = True
                break
        if mutated:
            break
    assert mutated
    drifted["cells"] = cells
    _measure_expected_path(unit_dir).write_text(
        json.dumps(drifted, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
    before = _measure_expected_path(unit_dir).read_bytes()
    assert module.main(["--backfill-trace", "--unit", "kletka", "--reason", "retry"]) == 1
    assert _measure_expected_path(unit_dir).read_bytes() == before


def test_backfill_requires_existing_expected(tmp_path: Path,
                                             monkeypatch: pytest.MonkeyPatch) -> None:
    unit_dir = _copy_unit(tmp_path, "P/bass/aitsura_zenin_dousoukai")
    module = _load_make_expected(monkeypatch, tmp_path)
    assert module.main(["--backfill-trace", "--unit", unit_dir.name,
                       "--reason", "backfill"]) == 1
    assert not _measure_expected_path(unit_dir).is_file()
