"""TAB 机器读（无模型调用）的语料验收：只用 SVG 模板 + 几何弦号，对真值逐小节比。"""

from __future__ import annotations

import importlib.util
import json
from pathlib import Path

import pytest

from aiaomr.kernel.config import load_config
from aiaomr.score.locate.tab.glyphs import value_of_digits
from aiaomr.score.tab.read import read_tab_facts

ROOT = Path(__file__).resolve().parents[2]
RUN = ROOT / "out" / "nd-rerun-v2"
TRUTH = ROOT / "out" / "tmp" / "nd_truth_rerun.json"
LIUZHAO = ROOT / "out" / "p1" / "六兆年"
LIUZHAO_TRUTH = LIUZHAO / "truth.json"


def _tool():
    spec = importlib.util.spec_from_file_location(
        "check_glyphs", ROOT / "tools" / "review" / "check_glyphs.py"
    )
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def _machine(run_dir: Path):
    tool = _tool()
    run = tool.load_run(run_dir)
    tasks, systems, images = tool.build_inputs(run, load_config("deepseek_flash"))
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
def nd_machine():
    if not (RUN / "pageset.json").exists():
        pytest.skip("需要 out/nd-rerun-v2（真实 run 产物）")
    return _machine(RUN)


@pytest.fixture(scope="module")
def liuzhao_machine():
    if not (LIUZHAO / "pageset.json").exists():
        pytest.skip("需要 out/p1/六兆年（真实 run 产物）")
    return _machine(LIUZHAO)


def test_machine_tab_reads_nd_without_model(nd_machine) -> None:
    """NIGHT DANCER：TAB 值全部由机器读，和真值逐小节一致。"""
    tool, run, tab = nd_machine

    compared, exact, mismatch, _empty = _compare(tool, run, tab, _truth_order(TRUTH))

    assert compared == 73
    assert exact == 73  # 机器读（模板 + 几何弦号）全对
    assert mismatch == 0
    assert tab.facts == [] and tab.counts == []  # 没有模型读数，就没有 A8/A8b 事实
    assert len(tab.suspects) <= 2  # 只有极少数块要模型复核


def test_machine_tab_reads_liuzhao_without_model(liuzhao_machine) -> None:
    tool, run, tab = liuzhao_machine

    compared, exact, mismatch, _empty = _compare(tool, run, tab, _truth_order(LIUZHAO_TRUTH))

    assert compared == 127
    assert exact == 127  # 所有看得到的 TAB 数字都读对
    assert mismatch == 4  # 4 个连音/同音重复小节：块数比真值音数少，留给 AI 复核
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
