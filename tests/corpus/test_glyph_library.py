"""真实图回归：字形自举库 / A8 / A8b（需要 out/nd-rerun-v2 的运行时产物，没就跳过）。

数据是 2026-10-23 的真实 run（1 小节/裁片）：329 个弱标签字形样本、13 个真值判定为
"模型读错"的显示小节。阈值是实测值往下留余量，不是"为过而放宽"。
"""

from __future__ import annotations

import importlib.util
import json
from pathlib import Path

import pytest

RUN = Path("out/nd-rerun-v2")
TRUTH = Path("out/tmp/nd_truth_rerun.json")
SCRIPT = Path(__file__).resolve().parents[2] / "tools" / "review" / "check_glyphs.py"

pytestmark = pytest.mark.skipif(
    not (RUN / "pageset.json").exists() or not TRUTH.exists(),
    reason="需要 out/nd-rerun-v2 与 out/tmp/nd_truth_rerun.json（真实 run 产物，不入库）",
)


def _tool():
    spec = importlib.util.spec_from_file_location("check_glyphs_corpus", SCRIPT)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


@pytest.fixture(scope="module")
def tab():
    return _tool().collect_tab_facts(RUN)


@pytest.fixture(scope="module")
def truth_wrong() -> list[int]:
    tool = _tool()
    return tool.truth_wrong_measures(tool.load_run(RUN), TRUTH)


def test_library_has_enough_samples(tab) -> None:
    assert len(tab.samples) >= 300
    # 每类样本数（清理后）：0/2 这类小类会 abstain，大类 3/5/6 必须够
    for label in ("3", "5", "6"):
        assert tab.classes.get(label, 0) >= 20


def test_loo_raw_accuracy(tab) -> None:
    metrics = _tool().loo(tab.samples, strict=False)

    assert metrics["accuracy"] >= 0.90


def test_loo_strict_accuracy(tab) -> None:
    metrics = _tool().loo(tab.samples, strict=True)

    assert metrics["accuracy"] >= 0.88
    assert metrics["abstain"] <= 120


def test_a8_has_no_false_alarms(tab, truth_wrong) -> None:
    from aiaomr.score.verify.digit_check import check_glyph_labels

    alarms = check_glyph_labels(tab.facts)
    measures = {alarm.measure for alarm in alarms}

    assert measures - set(truth_wrong) == set()
    assert len(truth_wrong) >= 10


def test_a8_catches_the_classic_misread(tab) -> None:
    """m2 的 6 被模型读成 3：A8 必须报出来（spike 里这条最典型）。"""
    from aiaomr.score.verify.digit_check import check_glyph_labels

    alarms = check_glyph_labels(tab.facts)
    m2 = [alarm for alarm in alarms if alarm.measure == 2]

    assert m2, "m2 的 3↔6 错读没有触发 A8"
    assert {alarm.claimed for alarm in m2} == {"3"}
    assert {alarm.expected for alarm in m2} == {"6"}


def test_a8b_has_no_false_alarms(tab, truth_wrong) -> None:
    from aiaomr.score.verify.digit_check import check_digit_counts

    alarms = check_digit_counts(tab.counts)
    measures = {alarm.measure for alarm in alarms}

    assert measures - set(truth_wrong) == set()
    assert len(measures) >= 8


def test_union_of_a8_and_a8b_covers_all_but_known_hard_cases(tab, truth_wrong) -> None:
    """两条规则合起来应覆盖几乎全部读错小节；已知硬骨头（裁片切字）允许漏。"""
    from aiaomr.score.verify.digit_check import check_digit_counts, check_glyph_labels

    measures = {alarm.measure for alarm in check_glyph_labels(tab.facts)}
    measures |= {alarm.measure for alarm in check_digit_counts(tab.counts)}

    assert set(truth_wrong) - measures <= {71}
