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


def test_resolve_cell_skips_gp5_truth_without_unicode_error(
        tmp_path: Path, monkeypatch) -> None:
    """A9：truth 指向 .gp5 二进制时跳过 truth 映射、回退印刷号，不抛 UnicodeDecodeError。"""
    unit = _page(tmp_path, monkeypatch)
    (tmp_path / "truth" / "t.gp5").write_bytes(b"\x1f\x8b\x08\x00\xff\xfe\x00\x80binary")
    unit["truth"] = {"path": "truth/t.gp5"}
    assert review_inspect.truth_bars(unit) == []
    assert review_inspect.resolve_cell(unit, 7, None) == 1
    # 8 不是印刷号、truth 又被跳过：按第 8 格不存在报错，而不是 UnicodeDecodeError。
    with pytest.raises(SystemExit):
        review_inspect.resolve_cell(unit, 8, None)


def test_resolve_cell_skips_corrupt_json_truth(tmp_path: Path, monkeypatch) -> None:
    """坏 JSON / 非 UTF-8 的 .json truth 同样跳过并回退印刷号。"""
    unit = _page(tmp_path, monkeypatch)
    (tmp_path / "truth" / "bad.json").write_bytes(b"\xff\xfe\x00not json")
    unit["truth"] = {"path": "truth/bad.json"}
    assert review_inspect.truth_bars(unit) == []
    assert review_inspect.resolve_cell(unit, 7, None) == 1
    (tmp_path / "truth" / "bad.json").write_text("{not-json", encoding="utf-8")
    assert review_inspect.truth_bars(unit) == []


def test_main_locate_gp5_truth_notes_and_falls_back(
        tmp_path: Path, monkeypatch, capsys) -> None:
    """A9：locate 遇到 .gp5 truth 不崩，stderr 明确说明跳过，按印刷号定位成功。"""
    unit = _page(tmp_path, monkeypatch)
    (tmp_path / "truth" / "t.gp5").write_bytes(b"\x1f\x8b\x08\x00\xff\xfe\x00\x80binary")
    unit["truth"] = {"path": "truth/t.gp5"}
    (tmp_path / "review" / "report.json").write_text(
        json.dumps({"units": [unit]}), encoding="utf-8")
    code = review_inspect.main(
        ["--review-root", str(tmp_path / "review"), "locate", "demo", "--bar", "7", "--json"])
    captured = capsys.readouterr()
    assert code == 0
    assert "跳过 truth" in captured.err
    payload = json.loads(captured.out)
    assert payload["cell"] == 1
