"""review_inspect 的定位逻辑测试：小节号 → 裁片框、异常折行、裁片尺寸。"""
from __future__ import annotations

import json
from pathlib import Path

import pytest
from aiaomr_assess import review_inspect


def _page(tmp_path: Path, monkeypatch: pytest.MonkeyPatch) -> dict:
    """造一份最小 review 目录（report + annotations + skeleton + staff）并返回单元。"""
    root = tmp_path / "review"
    unit_dir = root / "V" / "demo"
    (unit_dir / "json").mkdir(parents=True)
    (tmp_path / "truth").mkdir()
    (tmp_path / "truth" / "t.json").write_text(json.dumps({"bars": [{"index": 7}, {"index": 8}]}),
                                               encoding="utf-8")
    monkeypatch.setattr(review_inspect, "ROOT", tmp_path)
    unit = {"id": "demo", "class": "V", "status": "pass",
            "review_dir": "review/V/demo", "truth": {"path": "truth/t.json"},
            "failures": ["bar 7: flags expected=0 actual=1"],
            "staff": {"count_mismatch": [{"bar": 7, "key": "flags", "expected": 0, "actual": 1}]}}
    (root / "report.json").write_text(json.dumps({"units": [unit]}), encoding="utf-8")
    (unit_dir / "json" / "skeleton.json").write_text(
        json.dumps({"measures": [{"index": 1, "printed": 7}, {"index": 2, "printed": 0}]}),
        encoding="utf-8")
    (unit_dir / "json" / "annotations.measure.review.json").write_text(json.dumps({"items": [
        {"kind": "measure", "label": "M1", "image": "page_001.measure.review.png",
         "bbox": [10, 20, 110, 90]},
        {"kind": "measure", "label": "M2", "image": "page_001.measure.review.png",
         "bbox": [10, 120, 110, 190]},
    ]}), encoding="utf-8")
    (unit_dir / "json" / "staff.json").write_text(json.dumps({"cells": [
        {"index": 1, "noteheads": [{"box": [1, 2, 3, 4]}], "flags": [{"box": [5, 6, 7, 8]}]},
    ]}), encoding="utf-8")
    from PIL import Image

    Image.new("L", (200, 260), 255).save(str(unit_dir / "page_001.measure.review.png"))
    return unit


def test_resolve_cell_uses_truth_then_printed(tmp_path: Path, monkeypatch) -> None:
    unit = _page(tmp_path, monkeypatch)
    assert review_inspect.resolve_cell(unit, 8, None) == 2
    assert review_inspect.resolve_cell(unit, None, 2) == 2
    unit["truth"] = {}   # dev-only：退回印刷号 7
    assert review_inspect.resolve_cell(unit, 7, None) == 1
    with pytest.raises(SystemExit):
        review_inspect.resolve_cell(unit, 99, None)


def test_anomalies_split_failures_and_counts(tmp_path: Path, monkeypatch) -> None:
    unit = _page(tmp_path, monkeypatch)
    rows = review_inspect.anomalies(unit)
    assert {"kind": "fail", "bar": 7, "detail": "bar 7: flags expected=0 actual=1"} in rows
    assert any(row["kind"] == "staff_count" and row["bar"] == 7 for row in rows)


def test_crop_writes_expected_size(tmp_path: Path, monkeypatch) -> None:
    unit = _page(tmp_path, monkeypatch)
    out = review_inspect.crop(unit, 1, pad=10, scale=2.0, out=tmp_path / "crop.png")
    from PIL import Image

    assert out.is_file()
    assert Image.open(str(out)).size == ((110 - 10 + 20) * 2, (90 - 20 + 20) * 2)