"""task-56：truth anchor（crop sha256）与 reanchor 迁移脚本测试。"""
from __future__ import annotations

import json
from pathlib import Path

from conftest import _audit_truth, _candidate, _write_audit
from aiaomr_assess.harness import eval_harness


def _write_crops(dump_dir: Path, cells: dict[int, tuple[int, int, int]]) -> dict[int, str]:
    import hashlib

    from PIL import Image
    skeleton = dump_dir / "skeleton"
    skeleton.mkdir(parents=True, exist_ok=True)
    hashes: dict[int, str] = {}
    for cell, (gray, width, height) in cells.items():
        path = skeleton / f"measure_{cell}.crop.png"
        Image.new("L", (width, height), gray).save(path)
        hashes[cell] = hashlib.sha256(path.read_bytes()).hexdigest()
    return hashes


def _anchored_truth(refs: list[dict], annotations: list[dict], missed: list[dict] | None = None) -> dict:
    truth = _audit_truth(annotations, missed=0)
    truth["sampled_cell_refs"] = refs
    truth["sampled_cells"] = sorted({int(ref["cell"]) for ref in refs
                                     if not ref.get("anchor_lost")})
    truth["audit_missed"] = missed or []
    return truth


def test_audit_anchor_crop_hash_validated(tmp_path: Path) -> None:
    dump_dir = tmp_path / "dump"
    _write_audit(dump_dir, [_candidate([0, 0, 10, 10])])
    hashes = _write_crops(dump_dir, {42: (10, 20, 20)})
    truth = _anchored_truth(
        [{"old_cell": 7, "cell": 42, "measure_crop_sha256": hashes[42]}],
        [{"cell": 42, "kind": "tab_digit", "label": "true_miss",
          "bbox": [0, 0, 10, 10], "measure_crop_sha256": hashes[42],
          "evidence": "x"}])
    result = eval_harness.evaluate_audit(dump_dir, truth)
    assert result["anchor"]["validated"] is True
    assert result["truth_anchor_stale"] is False
    assert result["tp"] == 1 and result["fn"] == 0


def test_audit_anchor_stale_cell_not_counted_as_fn(tmp_path: Path) -> None:
    dump_dir = tmp_path / "dump"
    _write_audit(dump_dir, [_candidate([0, 0, 10, 10])])
    _write_crops(dump_dir, {42: (10, 20, 20)})
    truth = _anchored_truth(
        [{"old_cell": 7, "cell": 42, "measure_crop_sha256": "deadbeef"}],
        [{"cell": 42, "kind": "tab_digit", "label": "true_miss",
          "bbox": [0, 0, 10, 10], "measure_crop_sha256": "deadbeef",
          "evidence": "x"}])
    result = eval_harness.evaluate_audit(dump_dir, truth)
    assert result["truth_anchor_stale"] is True
    assert result["anchor"]["stale_cells"] == [7]
    assert result["anchor"]["stale_annotations"] == 1
    assert result["tp"] == 0
    assert result["fn"] == 0  # stale 不算 FN
    assert result["fp_benign"] == 0 and result["unlabeled_candidates"] == 0


def test_audit_anchor_lost_skipped(tmp_path: Path) -> None:
    dump_dir = tmp_path / "dump"
    _write_audit(dump_dir, [_candidate([0, 0, 10, 10])])
    _write_crops(dump_dir, {42: (10, 20, 20)})
    truth = _anchored_truth(
        [{"old_cell": 9, "cell": 42, "anchor_lost": True, "anchor_confidence": 0.4}],
        [{"cell": 42, "kind": "tab_digit", "label": "true_miss", "anchor_lost": True,
          "bbox": [0, 0, 10, 10], "evidence": "x"}])
    result = eval_harness.evaluate_audit(dump_dir, truth)
    assert result["truth_anchor_stale"] is True
    assert result["anchor"]["lost_annotations"] == 1
    assert result["fn"] == 0 and result["tp"] == 0


def test_audit_anchor_without_crops_falls_back_legacy(tmp_path: Path) -> None:
    dump_dir = tmp_path / "dump"
    _write_audit(dump_dir, [_candidate([0, 0, 10, 10])])
    truth = _anchored_truth(
        [{"old_cell": 42, "cell": 42, "measure_crop_sha256": "deadbeef"}],
        [{"cell": 42, "kind": "tab_digit", "label": "true_miss",
          "bbox": [0, 0, 10, 10], "measure_crop_sha256": "deadbeef",
          "evidence": "x"}])
    result = eval_harness.evaluate_audit(dump_dir, truth)
    assert result["anchor"]["available"] is False
    assert result["anchor"]["validated"] is False
    assert result["truth_anchor_stale"] is False
    assert "缺 measure crop" in result["anchor"]["reason"]
    assert result["tp"] == 1


def _load_reanchor_module():
    import importlib.util

    path = Path(__file__).resolve().parents[3] / "tools" / "assessment" / "reanchor_audit_truth.py"
    spec = importlib.util.spec_from_file_location("reanchor_audit_truth", path)
    module = importlib.util.module_from_spec(spec)
    assert spec.loader is not None
    spec.loader.exec_module(module)
    return module


def _pattern_image(pattern: str, width: int, height: int):
    from PIL import Image
    image = Image.new("L", (width, height), 255)
    pixels = image.load()
    for y in range(height):
        for x in range(width):
            value = 255
            if pattern == "a":
                value = 0 if (x // 4 + y // 4) % 2 == 0 else 255
            elif pattern == "b":
                value = 0 if x < width // 2 else 200
            elif pattern == "c":
                value = (x * 7 + y * 13) % 256
            elif pattern == "g":
                value = (x * 255 // max(1, width - 1)
                         + y * 255 // max(1, height - 1)) // 2
            elif pattern == "z":
                value = 0 if (x + y) % 3 == 0 else 240
            pixels[x, y] = value
    return image


def _make_dump(root: Path, cells: dict[int, tuple[str, int, int]],
               printed: dict[int, int] | None = None) -> Path:
    dump = root / "dump"
    skeleton = dump / "skeleton"
    measure = dump / "measure"
    skeleton.mkdir(parents=True, exist_ok=True)
    measure.mkdir(parents=True, exist_ok=True)
    skeleton_measures = []
    measure_measures = []
    for cell, (pattern, width, height) in sorted(cells.items()):
        _pattern_image(pattern, width, height).save(
            skeleton / f"measure_{cell}.crop.png")
        skeleton_measures.append({"index": cell, "system": 1,
                                  "printed": (printed or {}).get(cell, 0)})
        measure_measures.append({"index": cell, "columns": [], "abstain": None,
                                 "evidence": [], "warnings": []})
    (skeleton / "skeleton.json").write_text(json.dumps({
        "layer": "skeleton", "systems": [{"index": 1}],
        "measures": skeleton_measures}), encoding="utf-8")
    (measure / "measure.json").write_text(json.dumps({
        "layer": "measure", "summary": {"cells": len(cells)},
        "measures": measure_measures}), encoding="utf-8")
    return dump


def test_reanchor_bbox_scaling_and_clamp() -> None:
    module = _load_reanchor_module()
    bbox, scale = module.scale_bbox([10, 10, 20, 20], (100, 50), (200, 100))
    assert bbox == [20, 20, 40, 40] and scale == (2.0, 2.0)
    clamped, _ = module.scale_bbox([10, 10, 200, 200], (100, 100), (50, 50))
    assert clamped[2] <= 50 and clamped[3] <= 50


def test_reanchor_moves_cell_and_scales_bbox(tmp_path: Path) -> None:
    module = _load_reanchor_module()
    # 平滑渐变图案在 resize 后仍保持高 NCC，用来验证“内容匹配 + bbox 缩放”
    old_dump = _make_dump(tmp_path / "old", {1: ("g", 20, 20), 2: ("b", 20, 20)},
                          printed={1: 5})
    new_dump = _make_dump(tmp_path / "new", {1: ("c", 20, 20), 2: ("g", 40, 40)},
                          printed={1: 5})
    truth_path = tmp_path / "truth.json"
    truth_path.write_text(json.dumps({
        "schema_version": 1, "layer": "measure_audit", "unit": "u",
        "class": "V", "domain": "V_row", "sampled_cells": [1, 2],
        "sampled_cell_refs": [], "annotations": [
            {"cell": 1, "kind": "tab_digit", "label": "true_miss",
             "bbox": [2, 2, 8, 8], "evidence": "x"}],
        "audit_missed": []}), encoding="utf-8")
    report = module.reanchor_truth(
        truth_path, module.DumpIndex(old_dump, "u"), module.DumpIndex(new_dump, "u"))
    assert report["lost_annotations"] == 0
    assert report["method_counts"].get("content", 0) >= 1
    truth = json.loads(truth_path.read_text(encoding="utf-8"))
    annotation = truth["annotations"][0]
    assert annotation["cell"] == 2
    assert annotation["bbox"] == [4, 4, 16, 16]
    assert annotation["measure_crop_sha256"]
    assert annotation["anchor_confidence"] >= 0.92
    assert truth["sampled_cells"]
    assert truth["sampled_cell_refs"]


def test_reanchor_marks_anchor_lost_for_removed_cell(tmp_path: Path) -> None:
    module = _load_reanchor_module()
    old_dump = _make_dump(tmp_path / "old",
                          {1: ("a", 20, 20), 2: ("b", 20, 20), 3: ("z", 20, 20)},
                          printed={1: 5})
    new_dump = _make_dump(tmp_path / "new", {1: ("c", 20, 20), 2: ("d", 20, 20)},
                          printed={1: 5})
    truth_path = tmp_path / "truth.json"
    truth_path.write_text(json.dumps({
        "schema_version": 1, "layer": "measure_audit", "unit": "u",
        "class": "V", "domain": "V_row", "sampled_cells": [3],
        "sampled_cell_refs": [], "annotations": [
            {"cell": 3, "kind": "arc", "label": "true_miss", "bbox": [1, 1, 9, 9],
             "evidence": "x"}],
        "audit_missed": []}), encoding="utf-8")
    report = module.reanchor_truth(
        truth_path, module.DumpIndex(old_dump, "u"), module.DumpIndex(new_dump, "u"))
    assert report["lost_annotations"] == 1
    truth = json.loads(truth_path.read_text(encoding="utf-8"))
    assert truth["annotations"][0]["anchor_lost"] is True
    assert truth["annotations"][0]["cell"] == 3
    assert truth["sampled_cell_refs"][0]["anchor_lost"] is True