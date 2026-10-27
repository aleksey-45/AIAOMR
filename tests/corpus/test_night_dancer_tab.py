"""NIGHT DANCER 的 TAB 回归（离线；需要先跑过一次真实读数）。

数据：`out/nd-check/measures/`（模型读数录制）与 `out/p1/NIGHT DANCER/truth.json`
（GPX 真值导出）；两者都是 `out/` 下证据、不入库，缺任一份就跳过。
结论口径（2026-10-19 实测）：品数一致 91.7%、弦+品一致 36.1%——弦号归属是主要
缺口，见 `tools/review/compare_tab.py`。
"""

from __future__ import annotations

import importlib.util
import json
from pathlib import Path

import pytest

SCRIPT = Path(__file__).resolve().parents[2] / "tools" / "review" / "compare_tab.py"
MEASURES = Path("out/nd-check/measures")
TRUTH = Path("out/p1/NIGHT DANCER/truth.json")

pytestmark = [
    pytest.mark.slow,   # 真图/语料验收：日常开发用 `-m "not slow"` 跳过
    pytest.mark.skipif(
        not (MEASURES.exists() and TRUTH.exists()),
        reason="需要 out/nd-check/measures 与 out/p1/NIGHT DANCER/truth.json（真实读数录制）",
    ),
]


def _report() -> dict:
    spec = importlib.util.spec_from_file_location("compare_tab_corpus", SCRIPT)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    reads = module._reads(MEASURES)
    truth = module._truth_measures(TRUTH)
    return module.compare(reads, truth)


def test_every_non_rest_truth_measure_is_covered() -> None:
    """对齐之后，真值里所有非空小节都必须有对应的展示小节（不能静默丢小节）。"""
    report = _report()

    assert report["missingNonRest"] == []
    assert report["displayedBars"] == 81
    assert report["truthMeasures"] == 102


def test_frets_match_at_least_90_percent() -> None:
    """只比品数（不管弦号）时，至少 90% 的非空小节完全一致（当前实测 91.7%）。"""
    report = _report()
    checked = report["tabCompared"]

    assert checked >= 60
    assert report["fretExact"] / checked >= 0.90


@pytest.mark.xfail(strict=True, reason="弦号归属未修：弦+品完全一致当前只有 36.1%")
def test_string_and_fret_must_be_perfect_for_now() -> None:
    """目标：每一小节的（弦号，品数）都与真值一致。当前不成立，先记为已知缺口。"""
    report = _report()
    checked = report["tabCompared"]

    assert report["tabExact"] == checked
