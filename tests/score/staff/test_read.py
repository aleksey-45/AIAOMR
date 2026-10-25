"""`score/staff/read.py`：符头 → 小节归属 → 音高（规格 §2.11 SP-02..SP-05）。

单元测试用猴补把 `find_noteheads` 换成固定候选、把 `find_accidentals_for_heads` 换成固定 mark，
专门验证"归小节 + 换算 + 临时记号应用 + 同小节延续 + abstain 原因"；
真图验收用 `tests/fixtures/staff.py` 的 5 个系统（NIGHT DANCER 第 1 页），离线回放。
"""

from __future__ import annotations

from collections import Counter

import cv2
import numpy as np
import pytest

from aiaomr.kernel.contracts import MeasureBox, System
from aiaomr.kernel.ir import KeySignature
from aiaomr.score.locate.staff.accidentals import AccidentalMark
from aiaomr.score.locate.staff.heads import NoteHead
from aiaomr.score.locate.staff.rests import RestMark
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
    """把 `read.find_noteheads` 换掉，顺便记下传入的 deg 与 rest-first 屏蔽框。"""
    captured: dict = {}

    def fake(arr, system, deg, exclude=()):  # noqa: ANN001 - 与产品签名一致
        captured["deg"] = deg
        captured["exclude"] = exclude
        return list(head_list)

    monkeypatch.setattr(read, "find_noteheads", fake)
    return captured


def _patch_marks(
    monkeypatch: pytest.MonkeyPatch, mark_list: list[AccidentalMark]
) -> None:
    """把 `read.find_accidentals_for_heads` 换掉：单元测试直接指定字形与类别。"""

    def fake(arr, system, deg, heads):  # noqa: ANN001 - 与产品签名一致
        return list(mark_list)

    monkeypatch.setattr(read, "find_accidentals_for_heads", fake)


def _mark(x: float, y: float, kind: str, score: float = 0.9) -> AccidentalMark:
    return AccidentalMark(
        x=x, y=y, kind=kind, score=score, bbox=(x - 30.0, y - 30.0, x + 5.0, y + 20.0)
    )


def _keys(*events: tuple[int, str]) -> list[KeySignature]:
    return [KeySignature(measure=measure, key=key) for measure, key in events]


def test_measure_attribution_is_half_open(monkeypatch: pytest.MonkeyPatch) -> None:
    """小节框是半开区间：正好落在 x0 归本小节，正好落在最后一个 x1 归不进去、丢掉。"""
    _patch_heads(
        monkeypatch,
        [_head(219.0, 160.0), _head(220.0, 160.0), _head(360.0, 160.0), _head(499.0, 160.0), _head(500.0, 160.0)],
    )
    _patch_marks(monkeypatch, [])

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
    _patch_marks(monkeypatch, [])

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


def test_key_signature_events_apply_from_their_measure(monkeypatch: pytest.MonkeyPatch) -> None:
    """调号事件从该小节起生效（SP-04）：同一个 D 线，C 大调是 38、B 大调是 39。"""
    _patch_heads(monkeypatch, [_head(150.0, 140.0), _head(250.0, 140.0)])
    _patch_marks(monkeypatch, [])

    result = read_system(_page(), _system(), _keys((1, "CMajor"), (2, "BMajor")), -12)

    by_measure = {entry.measure: entry for entry in result}
    assert by_measure[1].pitches == (38,)  # D3 = 50 → 38
    assert by_measure[2].pitches == (39,)  # D#3 = 51 → 39


def test_no_key_event_abstains_with_reason(monkeypatch: pytest.MonkeyPatch) -> None:
    """调号事件列表为空：该小节所有音 abstain，原因是 no_key（SP-04/SP-08）。"""
    _patch_heads(monkeypatch, [_head(150.0, 180.0)])
    _patch_marks(monkeypatch, [])

    result = read_system(_page(), _system(), [], -12)

    note = result[0].notes[0]
    assert note.pitch is None
    assert note.evidence == "no_key"
    assert result[0].pitches == ()


def test_unknown_key_name_abstains_with_reason(monkeypatch: pytest.MonkeyPatch) -> None:
    """未知调名：该小节所有音 abstain，原因是 unknown_key（SP-04）。"""
    _patch_heads(monkeypatch, [_head(150.0, 180.0)])
    _patch_marks(monkeypatch, [])

    result = read_system(_page(), _system(), _keys((1, "HMajor")), -12)

    note = result[0].notes[0]
    assert note.pitch is None
    assert note.evidence == "unknown_key"


def test_off_grid_head_abstains_instead_of_guessing(monkeypatch: pytest.MonkeyPatch) -> None:
    """符头中心偏离线/间超过 0.25 半格：step 与 pitch 都是 None（SP-02）。"""
    _patch_heads(monkeypatch, [_head(150.0, 174.0)])  # 偏 4 px（容差 2.5 px）
    _patch_marks(monkeypatch, [])

    result = read_system(_page(), _system(), _keys((1, "CMajor")), -12)

    note = result[0].notes[0]
    assert note.step is None
    assert note.pitch is None
    assert note.evidence == "off_grid"
    assert result[0].pitches == ()


# ---------------------------------------------------------------- 临时记号（SP-05）


def test_flat_lowers_written_pitch_by_one_semitone(monkeypatch: pytest.MonkeyPatch) -> None:
    """降号：书写音高按自然音名 −1，再 +clefTranspose；evidence 记 accidental_flat。"""
    _patch_heads(monkeypatch, [_head(200.0, 160.0)])  # B2：C 大调书写 47
    _patch_marks(monkeypatch, [_mark(176.0, 160.0, "flat")])

    result = read_system(_page(), _system(), _keys((1, "CMajor")), -12)

    note = result[0].notes[0]
    assert note.step == 2
    assert note.pitch == 34  # B♭2 书写 46 → 发声 34
    assert note.evidence == "accidental_flat"


def test_sharp_raises_written_pitch_by_one_semitone(monkeypatch: pytest.MonkeyPatch) -> None:
    """升号：书写音高按自然音名 +1（覆盖调号：B♭ 大调里的 B 加升号是 B♯ = 48）。"""
    _patch_heads(monkeypatch, [_head(200.0, 160.0)])
    _patch_marks(monkeypatch, [_mark(176.0, 160.0, "sharp")])

    result = read_system(_page(), _system(), _keys((1, "BbMajor")), -12)

    note = result[0].notes[0]
    assert note.pitch == 36  # B♯2 书写 48 → 发声 36
    assert note.evidence == "accidental_sharp"


def test_natural_cancels_key_signature(monkeypatch: pytest.MonkeyPatch) -> None:
    """还原号：抵消调号，取自然音名（B♭ 大调里的 B♮2 是 47 → 发声 35）。"""
    _patch_heads(monkeypatch, [_head(200.0, 160.0)])
    _patch_marks(monkeypatch, [_mark(176.0, 160.0, "natural")])

    result = read_system(_page(), _system(), _keys((1, "BbMajor")), -12)

    note = result[0].notes[0]
    assert note.pitch == 35
    assert note.evidence == "accidental_natural"


def test_accidental_carries_within_measure_for_same_letter_and_octave(
    monkeypatch: pytest.MonkeyPatch,
) -> None:
    """同小节延续：后面同音名同八度的音继续按前一个临时记号的升降算（按 x 顺序处理）。"""
    # 小节 1：B2（带降号）→ 另外两个 B2（无记号，应延续降号）；小节 2：B2 回到调号。
    _patch_heads(
        monkeypatch,
        [
            _head(120.0, 160.0),
            _head(170.0, 160.0),
            _head(190.0, 160.0),
            _head(280.0, 160.0),
        ],
    )
    _patch_marks(monkeypatch, [_mark(96.0, 160.0, "flat")])

    result = read_system(_page(), _system(), _keys((1, "CMajor")), -12)

    by_measure = {entry.measure: entry for entry in result}
    assert by_measure[1].pitches == (34, 34, 34)
    assert [note.evidence for note in by_measure[1].notes] == [
        "accidental_flat",
        "accidental_flat_carried",
        "accidental_flat_carried",
    ]
    # 换小节清空：第 2 小节的 B2 回到 C 大调的自然 B（47 → 35）。
    assert by_measure[2].pitches == (35,)
    assert by_measure[2].notes[0].evidence == "grid_ok"


def test_accidental_carry_ignores_different_octave(monkeypatch: pytest.MonkeyPatch) -> None:
    """同小节延续只对同音名同八度生效：B2 的降号不影响高八度的 B3。"""
    _patch_heads(monkeypatch, [_head(120.0, 160.0), _head(170.0, 90.0)])  # B2 / B3（step 9）
    _patch_marks(monkeypatch, [_mark(96.0, 160.0, "flat")])

    result = read_system(_page(), _system(), _keys((1, "CMajor")), -12)

    notes = result[0].notes
    assert notes[0].pitch == 34  # B♭2
    assert notes[1].pitch == 47  # B3：书写 59 → 发声 47（B3 不降）
    assert notes[1].evidence == "grid_ok"


def test_unrecognized_accidental_still_abstains(monkeypatch: pytest.MonkeyPatch) -> None:
    """字形认不准（unknown）：保持 abstain，原因是 accidental_unrecognized（SP-05/SP-08）。"""
    _patch_heads(monkeypatch, [_head(200.0, 160.0)])
    _patch_marks(monkeypatch, [_mark(176.0, 160.0, "unknown", score=0.3)])

    result = read_system(_page(), _system(), _keys((1, "BMajor")), -12)

    note = result[0].notes[0]
    assert note.step == 2  # 线/间位置本身是明确的
    assert note.pitch is None
    assert note.evidence == "accidental_unrecognized"


def test_mark_too_far_in_y_is_not_applied(monkeypatch: pytest.MonkeyPatch) -> None:
    """mark 与符头 y 差超过 0.45 格：配不上，音高按调号照算（不许张冠李戴）。"""
    _patch_heads(monkeypatch, [_head(200.0, 160.0)])
    _patch_marks(monkeypatch, [_mark(176.0, 160.0 + 0.6 * DEG, "flat")])

    result = read_system(_page(), _system(), _keys((1, "CMajor")), -12)

    note = result[0].notes[0]
    assert note.pitch == 35  # B2 书写 47 → 发声 35
    assert note.evidence == "grid_ok"


def test_mark_is_not_shared_between_two_heads(monkeypatch: pytest.MonkeyPatch) -> None:
    """同一个 mark 只配一个符头：第二个（不同音名的）符头不许白拿别人的临时记号。"""
    _patch_heads(monkeypatch, [_head(120.0, 160.0), _head(190.0, 140.0)])  # B2 / D3，同一小节
    _patch_marks(monkeypatch, [_mark(96.0, 160.0, "flat")])

    result = read_system(_page(), _system(), _keys((1, "CMajor")), -12)

    notes = result[0].notes
    assert notes[0].pitch == 34 and notes[0].evidence == "accidental_flat"
    assert notes[1].pitch == 38 and notes[1].evidence == "grid_ok"  # D3 不受 B♭ 影响


def test_accidental_match_constants_are_locked() -> None:
    """§5.2：mark 与符头的配对容差锁住。"""
    assert read._ACCIDENTAL_MATCH_DY_DEG == 0.45
    assert read._ACCIDENTAL_MATCH_LEFT_NEAR_DEG == 0.05
    assert read._ACCIDENTAL_MATCH_LEFT_FAR_DEG == 1.55
    assert read._ACCIDENTAL_SEMITONES == {"sharp": 1, "flat": -1, "natural": 0}


def test_deg_is_inferred_from_staff_lines_when_not_given(monkeypatch: pytest.MonkeyPatch) -> None:
    """不传 deg 时由 staffLines 反算 ((last - first) / 4)。"""
    captured = _patch_heads(monkeypatch, [_head(150.0, 180.0)])
    _patch_marks(monkeypatch, [])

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
    _patch_marks(monkeypatch, [])

    result = read_system(_page(), _system(), _keys((1, "CMajor")), -12)

    assert result[0].pitches == (31, 38)
    assert all(isinstance(note, StaffNote) for note in result[0].notes)


def test_rest_first_masks_confident_rest_boxes_from_head_search(
    monkeypatch: pytest.MonkeyPatch,
) -> None:
    """音高层与节奏层一致：bar/rect 类休止框先屏蔽符头搜索；squiggle/hook/unknown 不屏蔽。"""
    rest_marks = [
        RestMark(x=100.0, y=120.0, width=18.0, height=7.0, kind="rect_sits", hooks=None),
        RestMark(x=300.0, y=120.0, width=20.0, height=60.0, kind="squiggle", hooks=None),
        RestMark(x=400.0, y=120.0, width=40.0, height=77.0, kind="bar", hooks=None),
        RestMark(x=450.0, y=120.0, width=20.0, height=60.0, kind="unknown", hooks=None),
    ]
    monkeypatch.setattr(read, "find_rests", lambda *args, **kwargs: list(rest_marks))
    captured = _patch_heads(monkeypatch, [])
    _patch_marks(monkeypatch, [])

    read_system(_page(), _system(), _keys((1, "CMajor")), -12)

    assert captured["exclude"] == [
        (100.0, 120.0, 118.0, 127.0),
        (400.0, 120.0, 440.0, 197.0),
    ]


def test_onsets_enable_anchor_recovery(monkeypatch: pytest.MonkeyPatch) -> None:
    """传 onsets 时用 recover_missing_heads 合并补回的符头；补回的头照常进入音高流程。"""
    from aiaomr.score.verify.onset_anchor import Recovery, TabOnset

    base_head = _head(150.0, 180.0)        # step 0 → 31
    recovered_head = _head(150.0, 140.0)   # step 4 → 38
    monkeypatch.setattr(read, "find_rests", lambda *args, **kwargs: [])
    _patch_heads(monkeypatch, [base_head])
    _patch_marks(monkeypatch, [])
    captured: dict = {}

    def fake_recover(arr, system, deg, onsets, heads, exclude=()):  # noqa: ANN001
        captured["onsets"] = list(onsets)
        captured["heads"] = list(heads)
        captured["exclude"] = exclude
        return Recovery(
            heads=[base_head, recovered_head],
            recovered=[recovered_head],
            still_missing=(),
            offset=0.0,
        )

    monkeypatch.setattr(read, "recover_missing_heads", fake_recover)
    onsets = [TabOnset(measure=1, x=150.0, strings=(2,), tied=(False,))]

    result = read_system(_page(), _system(), _keys((1, "CMajor")), -12, onsets=onsets)

    assert captured["onsets"] == onsets
    assert captured["heads"] == [base_head]
    assert result[0].pitches == (31, 38)


def test_without_onsets_recovery_is_not_called(monkeypatch: pytest.MonkeyPatch) -> None:
    """默认 onsets=None：不进入 anchor 补扫路径，行为与现状一致。"""
    called: list[int] = []
    monkeypatch.setattr(read, "recover_missing_heads", lambda *args, **kwargs: called.append(1))
    monkeypatch.setattr(read, "find_rests", lambda *args, **kwargs: [])
    _patch_heads(monkeypatch, [_head(150.0, 180.0)])
    _patch_marks(monkeypatch, [])

    read_system(_page(), _system(), _keys((1, "CMajor")), -12)

    assert called == []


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


def test_synthetic_flat_glyph_is_recognized_and_applied() -> None:
    """合成图整条链 + 临时记号：符头左侧画一个降号字形 → 音高降半音。"""
    arr = _page()
    draw_notehead(arr, 200.0, 160.0, DEG, filled=True)  # B2：C 大调书写 47
    head_left = 200.0 - 1.2 * DEG / 2.0
    right_x = head_left - 0.36 * DEG
    # 降号：竖笔 + 弧肚（外椭圆填、内椭圆挖），比例与产品模板略有不同。
    cv2.rectangle(
        arr,
        (int(round(right_x - 0.85 * DEG)), int(round(160.0 - 1.75 * DEG))),
        (int(round(right_x - 0.67 * DEG)), int(round(160.0 + 0.72 * DEG))),
        0, -1,
    )
    cv2.ellipse(
        arr,
        (int(round(right_x - 0.42 * DEG)), int(round(160.0))),
        (int(round(0.40 * DEG)), int(round(0.60 * DEG))),
        0, 0, 360, 0, -1,
    )
    cv2.ellipse(
        arr,
        (int(round(right_x - 0.46 * DEG)), int(round(160.0))),
        (int(round(0.19 * DEG)), int(round(0.38 * DEG))),
        0, 0, 360, 255, -1,
    )

    result = read_system(arr, _system(), _keys((1, "CMajor")), -12)

    notes = result[0].notes
    assert len(notes) == 1, notes
    assert notes[0].pitch == 34  # B♭2 书写 46 → 发声 34
    assert notes[0].evidence == "accidental_flat"


def test_synthetic_adjacent_sharp_glyph_is_recognized_and_applied() -> None:
    """整条链：升号紧贴符头（右缘离符头左缘约 0.25 格）也要定位到并让书写音高 +1 半音。"""
    arr = _page()
    draw_notehead(arr, 200.0, 160.0, DEG, filled=True)  # B2：C 大调书写 47
    head_left = 200.0 - 1.2 * DEG / 2.0
    right_x = head_left - 0.25 * DEG
    # 升号：两条平行竖笔 + 两条右上翘横笔（与 test_accidentals 的合成字形同比例）。
    for center in (-0.64, -0.20):
        x = right_x + center * DEG
        cv2.rectangle(
            arr,
            (int(round(x - 0.06 * DEG)), int(round(160.0 - 1.20 * DEG))),
            (int(round(x + 0.06 * DEG)), int(round(160.0 + 1.20 * DEG))),
            0, -1,
        )
    x_left, x_right = right_x - 0.78 * DEG, right_x - 0.04 * DEG
    rise = 0.30 * (x_right - x_left) / 2.0
    for y_center in (-0.46, 0.46):
        cv2.line(
            arr,
            (int(round(x_left)), int(round(160.0 + y_center * DEG + rise))),
            (int(round(x_right)), int(round(160.0 + y_center * DEG - rise))),
            0,
            max(1, int(round(0.20 * DEG))),
        )

    result = read_system(arr, _system(), _keys((1, "CMajor")), -12)

    notes = result[0].notes
    assert len(notes) == 1, notes
    assert notes[0].pitch == 36  # B♯2 书写 48 → 发声 36
    assert notes[0].evidence == "accidental_sharp"


def test_real_page_pitch_acceptance() -> None:
    """真图验收（硬指标）：NIGHT DANCER 第 1 页系统 1-5，26 个真值小节 → 15 盒 / 51 个发声音高。

    分母全部从 manifest 数出来，不写死某一首歌。验收口径：
    - 音符召回 **51/51**（m13 的真降号 G♭2 现在识别出来，发声 30）；
    - 盒子全对 **15/15**（含 2 个纯休止盒）；
    - 误检 0、abstain 0；
    - 纯休止盒判出的 pitch 数 = 0（不许把印刷数字/休止条当符头）。
    """
    cases = load_cases()
    if not cases:
        pytest.skip("缺少真图样本 tests/fixtures/staff/")

    total_expected = total_hit = exact_boxes = boxes = 0
    rest_boxes = 0
    false_positives = 0
    abstains: Counter = Counter()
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
            hit = sum((Counter(got.pitches) & Counter(expectation.pitches)).values())
            total_hit += hit
            false_positives += len(got.pitches) - hit
            if Counter(got.pitches) == Counter(expectation.pitches):
                exact_boxes += 1
            for note in got.notes:
                if note.pitch is None:
                    abstains[note.evidence] += 1
            if expectation.is_rest_only:
                rest_boxes += 1
                if got.pitches:
                    rest_violations.append((case.name, expectation.index, got.pitches))

    assert len(cases) == 5
    assert boxes == 15
    assert total_expected == 51
    assert rest_boxes == 2
    assert rest_violations == [], rest_violations
    assert total_hit == total_expected, f"音符召回 {total_hit}/{total_expected}"
    assert exact_boxes == boxes, f"逐小节完全一致的盒子 {exact_boxes}/{boxes}"
    assert false_positives == 0, f"误检 {false_positives} 个"
    assert abstains == Counter(), f"abstain {dict(abstains)}"


def test_real_page_m13_flat_is_applied() -> None:
    """真图 m13（sys3 盒9）：降号 G♭2 → 发声音高 30，其余三个音不变。"""
    cases = {case.name: case for case in load_cases()}
    if "nd_p1_sys3" not in cases:
        pytest.skip("缺少真图样本 tests/fixtures/staff/")
    case = cases["nd_p1_sys3"]

    result = read_system(
        case.arr, case.system, case.key_signatures, case.clef_transpose, case.deg
    )

    by_measure = {entry.measure: entry for entry in result}
    assert by_measure[9].pitches == (29, 30, 31, 34)
    flat_notes = [note for note in by_measure[9].notes if note.evidence == "accidental_flat"]
    assert len(flat_notes) == 1
    assert flat_notes[0].pitch == 30
    assert flat_notes[0].step == 0  # G2 是最下线（step 0），降半音后书写 42 → 发声 30
