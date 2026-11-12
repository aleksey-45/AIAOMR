"""装配的测试（规格 §2.7 AS-01/AS-03；计划任务 10）。"""

from __future__ import annotations

from aiaomr.kernel.contracts import MeasureRead, Skeleton
from aiaomr.kernel.ir import Evidence, TimeSignature
from aiaomr.score.assemble.assemble import assemble
from tests.fixtures.ir import beat as make_beat
from tests.fixtures.ir import read_of
from tests.fixtures.ir import skeleton as make_skeleton

EVIDENCE = Evidence(system=1, crop=[0, 0, 10, 10], call="c1")


def skeleton() -> Skeleton:
    return make_skeleton(TimeSignature(measure=1, beats=4, beatType=4),
                         tuning=(28, 33, 38, 43), title="t", artist="",
                         time_provenance="read", tuning_provenance="read")


def read(index: int, multi_rest: int = 1, printed: int | None = None,
         unreadable: bool = False) -> MeasureRead:
    beats = ([] if unreadable or multi_rest > 1
             else [make_beat("whole", rest=True, evidence=EVIDENCE)])
    return read_of(index, *beats, unreadable=unreadable, printed=printed,
                   multiRest=multi_rest)


def test_multi_rest_expands_to_n_empty_measures() -> None:
    ir = assemble([read(1, multi_rest=3)], skeleton())

    assert len(ir.measures) == 3
    assert all(measure.rest for measure in ir.measures)
    assert ir.measures[0].multiRest == 3
    assert ir.measures[1].multiRest == 1


def test_measure_count_equals_actual_length() -> None:
    ir = assemble([read(1), read(2)], skeleton())

    assert len(ir.measures) == 2
    # measureCount 是计算字段：只在序列化时出现，等于实际条数
    payload = ir.model_dump(mode="json", by_alias=True)
    assert payload["score"]["measureCount"] == 2


def test_printed_numbers_win_over_accumulation() -> None:
    ir = assemble([read(1, printed=10), read(2), read(3)], skeleton())

    assert [measure.index for measure in ir.measures] == [1, 2, 3]
    assert [measure.printed for measure in ir.measures] == [10, 11, 12]


def test_score_time_signatures_map_box_indices_to_ir() -> None:
    """骨架拍号事件是 box 域；多小节休止展开后 Score 里要换成 IR 小节号（measure=1 恒等）。"""
    skel = make_skeleton(TimeSignature(measure=1, beats=4, beatType=4),
                         TimeSignature(measure=2, beats=2, beatType=4),
                         TimeSignature(measure=3, beats=4, beatType=4),
                         tuning=(28, 33, 38, 43), time_provenance="read")
    ir = assemble([read(1, multi_rest=2), read(2), read(3)], skel)

    assert [measure.index for measure in ir.measures] == [1, 2, 3, 4]
    assert [(signature.measure, signature.beats, signature.beatType)
            for signature in ir.score.timeSignatures] == [
        (1, 4, 4), (3, 2, 4), (4, 4, 4)]


