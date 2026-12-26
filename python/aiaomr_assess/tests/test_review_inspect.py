"""review_inspect 的 truth 定位：单元相对 / 仓库根相对两种 truth.path，bars 与 measures 两种顶层键。"""
from __future__ import annotations

import json
from pathlib import Path

import pytest
from aiaomr_assess import review_inspect


def _unit(tmp_path: Path, truth_path: str) -> dict:
    corpus = tmp_path / "assessment" / "P" / "bass" / "twin"
    (corpus / "truth").mkdir(parents=True)
    (corpus / "truth" / "twin.json").write_text(
        json.dumps({"measures": [{"index": 10}, {"index": 20}]}), encoding="utf-8")
    review = tmp_path / "review" / "P" / "twin"
    (review / "json").mkdir(parents=True)
    (review / "json" / "skeleton.json").write_text(
        json.dumps({"measures": [{"index": 1, "printed": 1}, {"index": 2, "printed": 2}]}),
        encoding="utf-8")
    return {"id": "twin", "class": "P", "instrument": "bass",
            "review_dir": str(review), "truth": {"path": truth_path}}


def test_truth_bars_resolves_unit_relative_path_and_measures_key(
        tmp_path: Path, monkeypatch: pytest.MonkeyPatch) -> None:
    monkeypatch.setattr(review_inspect, "ROOT", tmp_path)
    unit = _unit(tmp_path, "truth/twin.json")
    assert review_inspect.truth_bars(unit) == [{"index": 10}, {"index": 20}]
    # bar 20 → 第 2 格（truth 索引 → 显示格索引），不再退回印刷号。
    assert review_inspect.resolve_cell(unit, bar=20, cell=None) == 2


def test_truth_bars_resolves_repo_root_relative_path(
        tmp_path: Path, monkeypatch: pytest.MonkeyPatch) -> None:
    monkeypatch.setattr(review_inspect, "ROOT", tmp_path)
    unit = _unit(tmp_path, "assessment/P/bass/twin/truth/twin.json")
    assert review_inspect.truth_bars(unit) == [{"index": 10}, {"index": 20}]
