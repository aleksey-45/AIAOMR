"""`score/staff/read.py`：符头 → 小节归属 → 音高（规格 §2.11 SP-02..SP-05）。

单元测试用猴补把 `find_noteheads` 换成固定候选，专门验证"归小节 + 换算 + abstain 原因"；
真图验收用 `tests/fixtures/staff.py` 的 3 个系统（打上花火第 1 页），离线回放。
"""

from __future__ import annotations

from collections import Counter

import numpy as np
import pytest

from aiaomr.kernel.contracts import MeasureBox, System
from aiaomr.kernel.ir import KeySignature
from aiaomr.score.locate.staff.heads import NoteHead
from aiaomr.score.staff import read
from aiaomr.score.staff.read import MeasurePitchSet, StaffNote, read_system
from tests.fixtures.pages import draw_notehead
from tests.fixtures.staff import load_cases

DEG = 20.0
LINES = [100.0, 120.0, 140.0, 160.0, 180.0]
BOXES = ((80.0, 220.0), (220.0, 360.0), (360.0, 500.0))


def _page(width: int = 520, height: int = 300) -> np.ndarray:
    arr = np.full((height, width), 255, dtype=np.uint8)
    for line in LINES:
        row = int(round(line))
        arr[row : row + 1, :] = 0
    return arr


def _system() -> System:
    boxes = [
        MeasureBox(index=index + 1, printed=None, x0=x0, x1=x1, width=x1 - x0)
        for index, (x0, x1) in enumerate(BOXES)
    ]
    return System(
        id=1,
        page=0,
        y0=LINES[0],
        y1=LINES[-1],
        staffLines=list(LINES),
        tabY0=0.0,
        tabY1=0.0,
        tabLines=[],
        measures=boxes,
        headerX0=0.0,
        headerX1=80.0,
    )


def _head(x: float, y: float, filled: bool = True) -> NoteHead:
    return NoteHead(x=x, y=y, width=1.2 * DEG, height=0.95 * DEG, filled=filled, score=0.9)


def _patch_heads(monkeypatch: pytest.MonkeyPatch, head_list: list[NoteHead]) -> dict:
    """把 `read.find_noteheads` 换掉，顺便记下传入的 deg。"""
    captured: dict = {}

    def fake(arr, system, deg):  # noqa: ANN001 - 与产品签名一致
        captured["deg"] = deg
        return list(head_list)

    monkeypatch.setattr(read, "find_noteheads", fake)
    return captured


def _keys(*events: tuple[int, str]) -> list[KeySignature]:
    return [KeySignature(measure=measure, key=key) for measure, key in events]


def test_measure_attribution_is_half_open(monkeypatch: pytest.MonkeyPatch) -> None:
    """小节框是半开区间：正好落在 x0 归本小节，正好落在最后一个 x1 归不进去、丢掉。"""
    _patch_heads(
        monkeypatch,
        [_head(219.0, 160.0), _head(220.0, 160.0), _head(360.0, 160.0), _head(499.0, 160.0), _head(500.0, 160.0)],
    )

    result = read_system(_page(), _system(), _keys((1, "CMajor")), -12)

    counts = {entry.measure: len(entry.notes) for entry in result}
    assert counts == {1: 1, 2: 1, 3: 2}
    assert [entry.measure for entry in result] == [1, 2, 3]


def test_pitch_uses_grid_and_clef_transpose(monkeypatch: pytest.MonkeyPatch) -> None:
    """音高只由 y + 谱线 + 调号 + clefTranspose 算（SP-01/SP-03）。"""
    _patch_heads(
        monkeypatch,
        [_head(150.0, 180.0), _head(250.0, 160.0), _head(400.0, 110.0)],
    )

    result = read_system(_page(), _system(), _keys((1, "BMajor")), -12)

    by_measure = {entry.measure: entry for entry in result}
    assert by_measure[1].pitches == (32,)  # 最下线 G2，B 大调里带升号 → 书写 44 → 发声 32
    assert by_measure[2].pitches == (35,)  # 第 2 线 B2 → 47 → 35
    assert by_measure[3].pitches == (44,)  # 顶线上方一间 G3 → G#3 = 56 → 发声 44
    note = by_measure[3].notes[0]
    assert note.step == 7  # 180-110 = 70 px = 7 个半格
    assert note.pitch == 44  # 书写 G#3 = 56 → 发声 44
    assert note.evidence == "grid_ok"
    assert (note.x, note.y, note.filled) == (400.0, 110.0, True)
    assert (note.x, note.y, note.filled) == (400.0, 110.0, True)


def test_key_signature_events_apply_from_their_measure(monkeypatch: pytest.MonkeyPatch) -> None:
    """调号事件从该小节起生效（SP-04）：同一个 D 线，C 大调是 38、B 大调是 39。"""
    _patch_heads(monkeypatch, [_head(150.0, 140.0), _head(250.0, 140.0)])

    result = read_system(_page(), _system(), _keys((1, "CMajor"), (2, "BMajor")), -12)

    by_measure = {entry.measure: entry for entry in result}
    assert by_measure[1].pitches == (38,)  # D3 = 50 → 38
    assert by_measure[2].pitches == (39,)  # D#3 = 51 → 39


def test_no_key_event_abstains_with_reason(monkeypatch: pytest.MonkeyPatch) -> None:
    """调号事件列表为空：该小节所有音 abstain，原因是 no_key（SP-04/SP-08）。"""
    _patch_heads(monkeypatch, [_head(150.0, 180.0)])

    result = read_system(_page(), _system(), [], -12)

    note = result[0].notes[0]
    assert note.pitch is None
    assert note.evidence == "no_key"
    assert result[0].pitches == ()


def test_unknown_key_name_abstains_with_reason(monkeypatch: pytest.MonkeyPatch) -> None:
    """未知调名：该小节所有音 abstain，原因是 unknown_key（SP-04）。"""
    _patch_heads(monkeypatch, [_head(150.0, 180.0)])

    result = read_system(_page(), _system(), _keys((1, "HMajor")), -12)

    note = result[0].notes[0]
    assert note.pitch is None
    assert note.evidence == "unknown_key"


def test_off_grid_head_abstains_instead_of_guessing(monkeypatch: pytest.MonkeyPatch) -> None:
    """符头中心偏离线/间超过 0.25 半格：step 与 pitch 都是 None（SP-02）。"""
    _patch_heads(monkeypatch, [_head(150.0, 174.0)])  # 偏 4 px（容差 2.5 px）

    result = read_system(_page(), _system(), _keys((1, "CMajor")), -12)

    note = result[0].notes[0]
    assert note.step is None
    assert note.pitch is None
    assert note.evidence == "off_grid"
    assert result[0].pitches == ()


def test_ink_left_of_head_means_unrecognized_accidental(monkeypatch: pytest.MonkeyPatch) -> None:
    """符头左侧窗口里有"像升降号"的独立墨迹块 → abstain（SP-05）。

    窗口以符头外接框左边缘为起点（向左 0.2–1.3 格、y±0.75 格）。符头中心 200、宽 1.2 格，
    左边缘 188，所以 167–173 处的窄高墨迹块落在窗口里，且尺寸像升降号。
    """
    arr = _page()
    arr[152:167, 167:173] = 0  # 6×15 px，中心 (170, 159)：窄高、独立、纵向对齐符头
    _patch_heads(monkeypatch, [_head(200.0, 160.0)])

    result = read_system(arr, _system(), _keys((1, "BMajor")), -12)

    note = result[0].notes[0]
    assert note.step == 2  # 线/间位置本身是明确的
    assert note.pitch is None  # 但可能是临时记号，本版不识别，abstain
    assert note.evidence == "accidental_unrecognized"


def test_ink_outside_the_accidental_window_is_ignored(monkeypatch: pytest.MonkeyPatch) -> None:
    """窗口以外的墨迹（更靠左或更偏离 y 带）不算临时记号，照常算音高。"""
    arr = _page()
    arr[152:167, 150:156] = 0  # 离左边缘 1.6 格：窗口 0.2–1.3 格外
    arr[177:182, 167:173] = 0  # y 偏 0.85 格：超出 ±0.75 格

    _patch_heads(monkeypatch, [_head(200.0, 160.0)])
    result = read_system(arr, _system(), _keys((1, "BMajor")), -12)

    note = result[0].notes[0]
    assert note.pitch == 35  # B2 → 47 → 35
    assert note.evidence == "grid_ok"


def test_slide_line_next_to_head_is_not_an_accidental(monkeypatch: pytest.MonkeyPatch) -> None:
    """滑音斜线横穿窗口、两端被窗口切掉：不是独立墨迹块，不许 abstain。"""
    arr = _page()
    for offset in range(40):  # 从窗口左下斜穿到右上，两端都伸出窗口
        arr[182 - offset : 185 - offset, 160 + offset] = 0
    _patch_heads(monkeypatch, [_head(200.0, 160.0)])

    result = read_system(arr, _system(), _keys((1, "BMajor")), -12)

    note = result[0].notes[0]
    assert note.evidence == "grid_ok"
    assert note.pitch == 35


def test_accidental_window_constants_are_locked() -> None:
    """SP-05 的判定窗口与字形判据要锁住；这些值比 §5.2 的旧行更严（见任务报告）。"""
    assert read._ACCIDENTAL_LEFT_NEAR_DEG == 0.2
    assert read._ACCIDENTAL_LEFT_FAR_DEG == 1.3
    assert read._ACCIDENTAL_DY_DEG == 0.75
    assert read._ACCIDENTAL_MIN_WIDTH_DEG == 0.15
    assert read._ACCIDENTAL_MAX_WIDTH_DEG == 1.2
    assert read._ACCIDENTAL_MIN_HEIGHT_DEG == 0.35
    assert read._ACCIDENTAL_MAX_HEIGHT_DEG == 1.6
    assert read._ACCIDENTAL_MIN_AREA_DEG2 == 0.03
    assert read._ACCIDENTAL_CENTER_DY_DEG == 0.45
    assert read._ACCIDENTAL_HEAD_CLEARANCE_DEG == 0.1


def test_deg_is_inferred_from_staff_lines_when_not_given(monkeypatch: pytest.MonkeyPatch) -> None:
    """不传 deg 时由 staffLines 反算 ((last - first) / 4)。"""
    captured = _patch_heads(monkeypatch, [_head(150.0, 180.0)])

    read_system(_page(), _system(), _keys((1, "CMajor")), -12)

    assert captured["deg"] == pytest.approx(20.0)


def test_every_measure_box_gets_a_result_even_when_empty() -> None:
    """每个小节框都要交一条结果（空小节 pitches 为空），验收才能逐盒对账。"""
    result = read_system(_page(), _system(), _keys((1, "CMajor")), -12)

    assert all(isinstance(entry, MeasurePitchSet) for entry in result)
    assert [entry.measure for entry in result] == [1, 2, 3]
    assert [entry.pitches for entry in result] == [(), (), ()]
    assert all(entry.notes == () for entry in result)


def test_pitches_are_sorted_ascending(monkeypatch: pytest.MonkeyPatch) -> None:
    """同一小节里多音并发时，pitches 按升序交出来。"""
    _patch_heads(monkeypatch, [_head(150.0, 140.0), _head(200.0, 180.0)])

    result = read_system(_page(), _system(), _keys((1, "CMajor")), -12)

    assert result[0].pitches == (31, 38)
    assert all(isinstance(note, StaffNote) for note in result[0].notes)


def test_synthetic_page_full_chain() -> None:
    """合成图整条链：模板扫描出的符头 → 线/间 → 音高（实心/空心、在线/在间都要对）。"""
    arr = _page()
    drawn = [
        (120.0, 180.0, True),  # step 0 → G2 → 发声 31
        (160.0, 170.0, False),  # step 1 → A2 → 33
        (200.0, 160.0, True),  # step 2 → B2 → 35
        (250.0, 150.0, False),  # step 3 → C3 → 36
        (300.0, 140.0, True),  # step 4 → D3 → 38
    ]
    for x, y, filled in drawn:
        draw_notehead(arr, x, y, DEG, filled=filled)

    result = read_system(arr, _system(), _keys((1, "CMajor")), -12)

    by_measure = {entry.measure: entry for entry in result}
    assert by_measure[1].pitches == (31, 33, 35)
    assert by_measure[2].pitches == (36, 38)
    assert all(note.evidence == "grid_ok" for entry in result for note in entry.notes)


def test_real_page_pitch_acceptance() -> None:
    """真图验收：NIGHT DANCER 第 1 页系统 1-5，26 个真值小节 → 15 盒 / 51 个发声音高。

    验收口径（按比例、分母从 manifest 推导）：整体音符召回 ≥ 0.95、"盒全对" ≥ 70.6%
    （= 12/17 的旧口径）、纯休止盒判出的 pitch 数必须为 0。m13 有一个真·降号
    （书写 G♭2 = 发声 30）按 SP-05 必须 abstain，所以召回上限是 50/51。
    """
    cases = load_cases()
    if not cases:
        pytest.skip("缺少真图样本 tests/fixtures/staff/")

    total_expected = total_hit = exact_boxes = boxes = 0
    rest_boxes = 0
    rest_violations: list[tuple[str, int, tuple[int, ...]]] = []
    for case in cases:
        result = read_system(
            case.arr,
            case.system,
            case.key_signatures,
            case.clef_transpose,
            case.deg,
        )
        by_measure = {entry.measure: entry for entry in result}
        for expectation in case.measures:
            got = by_measure[expectation.index]
            boxes += 1
            total_expected += len(expectation.pitches)
            total_hit += sum((Counter(got.pitches) & Counter(expectation.pitches)).values())
            if Counter(got.pitches) == Counter(expectation.pitches):
                exact_boxes += 1
            if expectation.is_rest_only:
                rest_boxes += 1
                if got.pitches:
                    rest_violations.append((case.name, expectation.index, got.pitches))

    assert len(cases) == 5
    assert boxes == 15
    assert total_expected == 51
    assert rest_boxes == 2
    assert rest_violations == [], rest_violations
    assert total_hit >= 0.95 * total_expected, f"音符召回 {total_hit}/{total_expected}"
    assert exact_boxes >= 0.706 * boxes, f"逐小节完全一致的盒子 {exact_boxes}/{boxes}"
