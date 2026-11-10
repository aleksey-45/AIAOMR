"""打分器的测试（规格 §2.9 EV-01..04、§9.2 语料门、计划任务 14 与任务 0-D）。"""

from __future__ import annotations

from aiaomr.eval.score import _perfect, measure

# 真值 JSON 里的 ticks 是 alphaTab 的 playbackDuration：四分音符 = 960，一小节 4/4 = 3840。
_BAR_4_4 = 3840


def test_perfect_answer_scores_one() -> None:
    ir, truth = _perfect()
    metrics = measure(ir, truth)

    assert {name: metric.value for name, metric in metrics.items()} == {
        "alignment": 1.0, "string_fret": 1.0, "pitch_exact": 1.0, "bars_add_up": 1.0
    }
    for metric in metrics.values():
        assert metric.total > 0


def test_denominators_are_reported() -> None:
    ir, truth = _perfect()
    metrics = measure(ir, truth, max_measures=1)

    assert metrics["alignment"].total == 1
    assert metrics["string_fret"].total == 4
    assert metrics["bars_add_up"].total == len(ir.measures)


