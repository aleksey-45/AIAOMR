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
LIUZHAO = Path("out/p1/六兆年")
TRUTH = Path("out/tmp/nd_truth_rerun.json")
SCRIPT = Path(__file__).resolve().parents[2] / "tools" / "review" / "check_glyphs.py"

pytestmark = [
    pytest.mark.slow,   # 真图/语料验收：日常开发用 `-m "not slow"` 跳过
    pytest.mark.skipif(
        not (RUN / "pageset.json").exists() or not TRUTH.exists(),
        reason="需要 out/nd-rerun-v2 与 out/tmp/nd_truth_rerun.json（真实 run 产物，不入库）",
    ),
]


def _tool():
    spec = importlib.util.spec_from_file_location("check_glyphs_corpus", SCRIPT)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


@pytest.fixture(scope="module")
def tab(check_glyphs_parts):
    """ND 的 TabFacts：裁片经 conftest 的 session 缓存写临时目录（不写共享 out/）。"""
    parts = check_glyphs_parts(RUN)
    if parts is None:
        pytest.skip("需要 out/nd-rerun-v2（真实 run 产物）")
    tool, run, tasks, systems, images = parts
    return tool.read_tab_facts(tasks, systems, images, run["reads"])


@pytest.fixture(scope="module")
def truth_eval() -> dict:
    tool = _tool()
    return tool.truth_eval(tool.load_run(RUN), TRUTH)


@pytest.fixture(scope="module")
def truth_wrong(truth_eval) -> list[int]:
    return truth_eval["wrong"]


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


def test_union_of_a8_and_a8b_covers_all_misreads(tab, truth_wrong) -> None:
    """两条规则合起来覆盖全部"模型读错"小节（unreadable 是主动弃读，单独算）。"""
    from aiaomr.score.verify.digit_check import check_digit_counts, check_glyph_labels

    measures = {alarm.measure for alarm in check_glyph_labels(tab.facts)}
    measures |= {alarm.measure for alarm in check_digit_counts(tab.counts)}

    assert set(truth_wrong) - measures == set()


def test_m71_is_a_model_abstain_not_a_misread(truth_eval) -> None:
    """m71 的裁片本身可读（TAB 数字清楚），是模型自己返回 unreadable；指标里单列。"""
    assert truth_eval["unreadable"] == [71]

@pytest.fixture(scope="module")
def liuzhao_tab(check_glyphs_parts):
    """六兆年的 TabFacts：与 test_tab_machine 共用同一份 session 级裁片缓存。"""
    if not (LIUZHAO / "pageset.json").exists():
        pytest.skip("需要 out/p1/六兆年（真实 run 产物）")
    parts = check_glyphs_parts(LIUZHAO)
    tool, run, tasks, systems, images = parts
    return tool.read_tab_facts(tasks, systems, images, run["reads"])


def test_mute_x_is_detected_as_glyph_x(liuzhao_tab) -> None:
    """六兆年 m12/m45 的闷音 X 被模型读成 7；字形模板先验应该把它对成 X（A8 报 7 vs X）。"""
    from aiaomr.score.verify.digit_check import check_glyph_labels

    alarms = check_glyph_labels(liuzhao_tab.facts)
    x_alarms = [alarm for alarm in alarms if alarm.expected == "X"]

    assert {alarm.measure for alarm in x_alarms} >= {12, 45}


def test_glyph_x_does_not_pollute_normal_digits(liuzhao_tab) -> None:
    """X 先验不能把普通数字大批误报成 X。"""
    from aiaomr.score.verify.digit_check import check_glyph_labels

    alarms = check_glyph_labels(liuzhao_tab.facts)
    x_alarms = [alarm for alarm in alarms if alarm.expected == "X"]

    assert len(x_alarms) <= 4
