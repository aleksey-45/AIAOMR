"""TAB 机器读（无模型调用）的语料验收：只用 SVG 模板 + 几何弦号，对真值逐小节比。"""

from __future__ import annotations

import json
from pathlib import Path

import pytest

from aiaomr.kernel.contracts import MeasureResult, Skeleton
from aiaomr.score.locate.tab.glyphs import value_of_digits
from aiaomr.score.tab.read import apply_machine_values, read_tab_facts
from aiaomr.score.tab.reread import candidate_measures, merge_reread
from aiaomr.score.verify.invariants import check_all

ROOT = Path(__file__).resolve().parents[2]
RUN = ROOT / "out" / "nd-rerun-v2"
TRUTH = ROOT / "out" / "tmp" / "nd_truth_rerun.json"
LIUZHAO = ROOT / "out" / "p1" / "六兆年"
LIUZHAO_TRUTH = LIUZHAO / "truth.json"

#: 真图/语料验收：日常开发用 `-m "not slow"` 跳过。
pytestmark = pytest.mark.slow


def _machine(run_dir: Path, parts):
    """裁片与系统缓存来自 conftest（同一个 run 全 session 只建一次，写临时目录）。"""
    tool, run, tasks, systems, images = parts
    return tool, run, read_tab_facts(tasks, systems, images)  # 不传 reads：纯机器读


def _truth_order(truth_path: Path) -> dict[int, list[tuple[int, int]]]:
    truth = json.loads(truth_path.read_text(encoding="utf-8"))
    return {
        int(measure["index"]): [
            (int(note["string"]), int(note["fret"]))
            for beat in measure.get("beats", [])
            for note in beat.get("notes", [])
        ]
        for measure in truth["measures"]
    }


def _compare(tool, run, tab, truth_order) -> tuple[int, int, int, int]:
    """返回 (非空可比小节数, 全对小节数, 音数不一致小节数, 空小节数)。"""
    mapping = tool.display_mapping(run)
    compared = exact = mismatch = empty = 0
    for bar, pair in mapping.items():
        if len(pair) != 1:
            continue
        expected = truth_order.get(pair[0])
        items = tab.blocks_by_measure.get(bar) or []
        labels = tab.labels_by_measure.get(bar) or []
        if expected is None or len(items) != len(expected):
            mismatch += 1
            continue
        values = []
        for block, label in zip(items, labels):
            if label is None or label.mute:
                values = []
                break
            number = value_of_digits(label.labels)
            if number is None:
                values = []
                break
            values.append((int(block["string"]), number))
        if not values:  # 可疑块（abstain / 闷音）留给模型复核，不计入机器读验收
            continue
        if not expected:  # 该显示小节没有音（整小节休止/多小节休止的显示条）
            empty += 1
            continue
        compared += 1
        if values == expected:
            exact += 1
    return compared, exact, mismatch, empty


@pytest.fixture(scope="module")
def nd_machine(check_glyphs_parts):
    if not (RUN / "pageset.json").exists():
        pytest.skip("需要 out/nd-rerun-v2（真实 run 产物）")
    parts = check_glyphs_parts(RUN)
    return _machine(RUN, parts)


@pytest.fixture(scope="module")
def liuzhao_machine(check_glyphs_parts):
    if not (LIUZHAO / "pageset.json").exists():
        pytest.skip("需要 out/p1/六兆年（真实 run 产物）")
    parts = check_glyphs_parts(LIUZHAO)
    return _machine(LIUZHAO, parts)


def test_machine_tab_reads_nd_without_model(nd_machine) -> None:
    """NIGHT DANCER：TAB 值全部由机器读，和真值逐小节一致。"""
    tool, run, tab = nd_machine

    compared, exact, mismatch, _empty = _compare(tool, run, tab, _truth_order(TRUTH))

    # task-18 投票擦线：多恢复 2 个块（机器读覆盖 73 → 75），机器读仍然全对；
    # suspects 从 2 降到 0，这里锁 0（更强，不是放宽）。
    assert compared == 75
    assert exact == 75  # 机器读（模板 + 几何弦号）全对
    assert mismatch == 0
    assert tab.facts == [] and tab.counts == []  # 没有模型读数，就没有 A8/A8b 事实
    assert len(tab.suspects) == 0  # 所有块都被机器读判出，不再需要模型复核


def test_machine_tab_reads_liuzhao_without_model(liuzhao_machine) -> None:
    tool, run, tab = liuzhao_machine

    compared, exact, mismatch, _empty = _compare(tool, run, tab, _truth_order(LIUZHAO_TRUTH))

    # T4b/T4c 后机器读覆盖 127→128：六兆年 m34 的 `(9)` 括号块（左括号被切/普通 9 压线）
    # 与 m146 被连音弧污染的 9 都读对，只剩 m147 块 4 仍 abstain；
    # mismatch 4 是块数比真值音数少的小节（长连音/勾弦不印数字，留给模型复核）。
    assert compared == 128
    assert exact == 128  # 所有看得到的 TAB 数字都读对
    assert mismatch == 4
    assert len(tab.suspects) <= 3


def test_machine_tab_flags_mute_x_without_model(liuzhao_machine) -> None:
    """六兆年 m12/m45 的闷音 X 应该被机器读成 mute，而不是数字。"""
    _tool_, _run, tab = liuzhao_machine

    mutes = [
        measure
        for measure, labels in tab.labels_by_measure.items()
        for label in labels
        if label is not None and label.mute
    ]

    assert {12, 45} <= set(mutes)


def _apply_compare(tool, run, tab, run_dir: Path, truth_order) -> tuple[int, int, list[int]]:
    """装配前（apply_machine_values）后逐小节比真值；闷音 X 的品数不可知，只比弦号。"""
    skeleton = Skeleton.model_validate(
        json.loads((run_dir / "skeleton.json").read_text(encoding="utf-8"))
    )
    reads = apply_machine_values(run["reads"], tab, skeleton.tuning)
    by_index = {read.index: read for read in reads}
    compared = exact = 0
    wrong: list[int] = []
    for bar, pair in tool.display_mapping(run).items():
        if len(pair) != 1 or bar not in by_index:
            continue
        read = by_index[bar]
        got = []
        for beat in read.beats:
            for note in beat.notes:
                dead = "dead_note" in note.techniques
                got.append((int(note.string), None if dead else int(note.fret)))
        expected = truth_order.get(pair[0])
        if expected is None or len(got) != len(expected):
            continue
        compared += 1
        if all(g[0] == e[0] and (g[1] is None or g[1] == e[1]) for g, e in zip(got, expected)):
            exact += 1
        else:
            wrong.append(bar)
    return compared, exact, wrong


def test_machine_values_applied_to_reads(nd_machine) -> None:
    tool, run, tab = nd_machine
    compared, exact, wrong = _apply_compare(tool, run, tab, RUN, _truth_order(TRUTH))

    assert (compared, exact) == (66, 66)
    assert wrong == []


def test_machine_values_on_liuzhao_with_ties_and_mute(liuzhao_machine) -> None:
    tool, run, tab = liuzhao_machine
    compared, exact, wrong = _apply_compare(tool, run, tab, LIUZHAO, _truth_order(LIUZHAO_TRUTH))

    # 连音后半（块少音多）继承前音，闷音 X 只比弦号；只剩 m147 一个双位数块 abstain。
    assert (compared, exact) == (152, 151)
    assert wrong == [147]


def test_reread_only_suspects_and_fixes_them(nd_machine, check_glyphs_parts) -> None:
    """复读候选 = A8b 报警 + 模板 abstain + unreadable；盲读结果音数对上机器块数才采纳。"""
    tool, run, tab = nd_machine
    reread_dir = RUN / "measures-reread-all"
    if not reread_dir.exists():
        pytest.skip("需要 out/nd-rerun-v2/measures-reread-all（离线复读产物）")
    skeleton = Skeleton.model_validate(
        json.loads((RUN / "skeleton.json").read_text(encoding="utf-8"))
    )
    _tool_cached, _run_cached, tasks, systems, images = check_glyphs_parts(RUN)
    tab_reads = read_tab_facts(tasks, systems, images, run["reads"])
    alarms = check_all(run["reads"], skeleton, glyph_facts=tab_reads.facts,
                       digit_counts=tab_reads.counts)

    candidates = candidate_measures(run["reads"], tab_reads, alarms)
    # task-18 后复读候选收缩：m8 已被机器读判出（不再可疑）；m76 仍是候选但复读不采纳。
    assert candidates == [13, 20, 22, 50, 58, 62, 71, 74, 76, 79]

    reread_reads = {}
    for path in reread_dir.glob("*.json"):
        result = MeasureResult.model_validate_json(path.read_text(encoding="utf-8"))
        for read in result.reads:
            if read.index in candidates:
                reread_reads[read.index] = read
    reads, adopted, rejected = merge_reread(run["reads"], reread_reads, tab_reads)

    assert adopted == [13, 20, 22, 50, 58, 62, 71, 79]
    assert rejected == [74, 76]
    assert len(reads) == len(run["reads"])
