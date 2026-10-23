"""`score/staff/pitch.py`：五条谱线 + 调号 → 音高（规格 §2.11 SP-01..SP-05）。

口径（SP-03）：低音谱号最下线 = 书写音高 G2（MIDI 43）；书写音高按调号加升降，
发声音高 = 书写音高 + `clefTranspose`（GP 贝斯惯例 −12）。所有数字写死规格值。
"""

from __future__ import annotations

import pytest

from aiaomr.score.staff import pitch
from aiaomr.score.staff.pitch import (
    key_alterations,
    letter_octave_of_step,
    sounding_of_step,
    step_of,
    written_of_step,
)

# 五条谱线（自上而下），线距 20 px → 半格 10 px。
LINES = [100.0, 120.0, 140.0, 160.0, 180.0]

MAJOR = {
    "CMajor": {},
    "GMajor": {"F": 1},
    "DMajor": {"F": 1, "C": 1},
    "AMajor": {"F": 1, "C": 1, "G": 1},
    "EMajor": {"F": 1, "C": 1, "G": 1, "D": 1},
    "BMajor": {"F": 1, "C": 1, "G": 1, "D": 1, "A": 1},
    "F#Major": {"F": 1, "C": 1, "G": 1, "D": 1, "A": 1, "E": 1},
    "C#Major": {"F": 1, "C": 1, "G": 1, "D": 1, "A": 1, "E": 1, "B": 1},
    "FMajor": {"B": -1},
    "BbMajor": {"B": -1, "E": -1},
    "EbMajor": {"B": -1, "E": -1, "A": -1},
    "AbMajor": {"B": -1, "E": -1, "A": -1, "D": -1},
    "DbMajor": {"B": -1, "E": -1, "A": -1, "D": -1, "G": -1},
    "GbMajor": {"B": -1, "E": -1, "A": -1, "D": -1, "G": -1, "C": -1},
    "CbMajor": {"B": -1, "E": -1, "A": -1, "D": -1, "G": -1, "C": -1, "F": -1},
}

MINOR = {
    "AMinor": {},
    "EMinor": {"F": 1},
    "BMinor": {"F": 1, "C": 1},
    "F#Minor": {"F": 1, "C": 1, "G": 1},
    "C#Minor": {"F": 1, "C": 1, "G": 1, "D": 1},
    "G#Minor": {"F": 1, "C": 1, "G": 1, "D": 1, "A": 1},
    "D#Minor": {"F": 1, "C": 1, "G": 1, "D": 1, "A": 1, "E": 1},
    "A#Minor": {"F": 1, "C": 1, "G": 1, "D": 1, "A": 1, "E": 1, "B": 1},
    "DMinor": {"B": -1},
    "GMinor": {"B": -1, "E": -1},
    "CMinor": {"B": -1, "E": -1, "A": -1},  # 关系大调 E♭Major，3 个降号
    "FMinor": {"B": -1, "E": -1, "A": -1, "D": -1},
    "BbMinor": {"B": -1, "E": -1, "A": -1, "D": -1, "G": -1},
    "EbMinor": {"B": -1, "E": -1, "A": -1, "D": -1, "G": -1, "C": -1},
    "AbMinor": {"B": -1, "E": -1, "A": -1, "D": -1, "G": -1, "C": -1, "F": -1},
}

# 30 个 Guitar Pro 调名，一个不多一个不少。
KEY_NAMES = list(MAJOR) + list(MINOR)


@pytest.mark.parametrize("key", KEY_NAMES)
def test_key_alterations_of_all_guitar_pro_keys(key: str) -> None:
    """15 大调 + 15 小调全部认；C 大调是空表（不是 None），C 小调是 3 个降号。"""
    expected = MAJOR[key] if key in MAJOR else MINOR[key]
    assert key_alterations(key) == expected


def test_c_major_has_no_alterations() -> None:
    assert key_alterations("CMajor") == {}


def test_c_minor_has_three_flats() -> None:
    """C 小调 = 关系大调 E♭Major：B♭/E♭/A♭ 三个降号（不是"无升降"）。"""
    assert key_alterations("CMinor") == {"B": -1, "E": -1, "A": -1}


@pytest.mark.parametrize("key", ["", "HMajor", "bMajor", "C", "modal", "Bmajor"])
def test_unknown_key_names_return_none(key: str) -> None:
    """未知调名必须 abstain（返回 None），不许猜一个调。"""
    assert key_alterations(key) is None


def test_step_of_counts_half_steps_up_from_the_bottom_line() -> None:
    """一步 = 线距的一半；从最下线向上数（SP-02）。"""
    assert step_of(180.0, LINES) == 0
    assert step_of(170.0, LINES) == 1
    assert step_of(160.0, LINES) == 2
    assert step_of(100.0, LINES) == 8
    assert step_of(210.0, LINES) == -3  # 谱线下方
    assert step_of(90.0, LINES) == 9  # 谱线上方


def test_step_of_tolerates_a_quarter_half_step_but_not_more() -> None:
    """偏差 ≤ 0.25 半格（2.5 px）可以取整；超过就 abstain，不猜（SP-02）。"""
    assert step_of(177.6, LINES) == 0  # 偏 2.4 px
    assert step_of(182.4, LINES) == 0
    assert step_of(177.4, LINES) is None  # 偏 2.6 px
    assert step_of(182.6, LINES) is None


def test_written_pitch_in_c_major() -> None:
    """C 大调：最下线 G2 = 43，向上跨 C 时八度进位（SP-03）。"""
    assert written_of_step(0, {}) == 43  # G2
    assert written_of_step(1, {}) == 45  # A2
    assert written_of_step(2, {}) == 47  # B2
    assert written_of_step(3, {}) == 48  # C3：跨过 B→C 要进八度
    assert written_of_step(7, {}) == 55  # G3
    assert written_of_step(10, {}) == 60  # C4
    assert written_of_step(-1, {}) == 41  # F2
    assert written_of_step(-4, {}) == 36  # C2
    assert written_of_step(-7, {}) == 31  # G1


def test_written_pitch_applies_key_alterations_by_letter_name() -> None:
    """B 大调（F# C# G# D# A#）：升降作用在音名上，不改变线/间位置。"""
    b_major = key_alterations("BMajor")
    assert b_major is not None
    assert written_of_step(0, b_major) == 44  # 最下线是 G2，B 大调里 G 也带升号 → G#2
    assert written_of_step(1, b_major) == 46  # A2 → A#2（调号 A#）
    assert written_of_step(2, b_major) == 47  # B2 不动
    assert written_of_step(3, b_major) == 49  # C3 → C#3
    assert written_of_step(4, b_major) == 51  # D3 → D#3
    assert written_of_step(6, b_major) == 54  # F3 → F#3
    assert written_of_step(7, b_major) == 56  # G3 → G#3
    assert written_of_step(8, b_major) == 58  # A3 → A#3


def test_written_pitch_applies_flat_keys() -> None:
    """F 大调只有 Bb：B 线降半音，其它不动。"""
    f_major = key_alterations("FMajor")
    assert f_major is not None
    assert written_of_step(2, f_major) == 46  # B2 → Bb2
    assert written_of_step(5, f_major) == 52  # E3 不动
    assert written_of_step(-2, f_major) == 40  # E2 不动
    assert written_of_step(-5, f_major) == 34  # B1 → Bb1


def test_sounding_is_written_plus_clef_transpose() -> None:
    """发声音高 = 书写音高 + clefTranspose（贝斯 −12，SP-03）。"""
    assert sounding_of_step(0, {}, -12) == 31  # G2 书写 → G1 发声
    assert sounding_of_step(2, {}, -12) == 35  # B2 → B1（打上花火 m17 第一个音）
    assert sounding_of_step(0, {}, 0) == 43
    assert sounding_of_step(10, {}, -12) == 48  # C4 → C3


def test_letter_octave_of_step_walks_the_staff_degrees() -> None:
    """步数 → (音名, 八度)：最下线是 G2，向上跨 C 时八度进位（临时记号延续要按它配对）。"""
    assert letter_octave_of_step(0) == ("G", 2)
    assert letter_octave_of_step(1) == ("A", 2)
    assert letter_octave_of_step(2) == ("B", 2)
    assert letter_octave_of_step(3) == ("C", 3)  # 跨过 B→C 进八度
    assert letter_octave_of_step(7) == ("G", 3)
    assert letter_octave_of_step(10) == ("C", 4)
    assert letter_octave_of_step(-1) == ("F", 2)
    assert letter_octave_of_step(-4) == ("C", 2)
    # 同一音名隔一个八度：延续逻辑要能分开（B2 vs B3）。
    assert letter_octave_of_step(2)[0] == letter_octave_of_step(9)[0] == "B"
    assert letter_octave_of_step(2)[1] != letter_octave_of_step(9)[1]


def test_written_pitch_is_consistent_with_letter_octave() -> None:
    """`written_of_step` 与 `letter_octave_of_step` 对同一套音阶：自然音级零升降时相等。"""
    for step in (-7, -4, -1, 0, 1, 2, 3, 7, 10, 14):
        letter, octave = letter_octave_of_step(step)
        expected = (octave + 1) * 12 + pitch._LETTER_SEMITONES[pitch._LETTERS.index(letter)]
        assert written_of_step(step, {}) == expected


def test_bass_clef_bottom_line_constants_are_locked() -> None:
    """§5.2：`_BASS_CLEF_BOTTOM_STEP` = 0，最下线书写 G2（MIDI 43）。"""
    assert pitch._BASS_CLEF_BOTTOM_STEP == 0
    assert written_of_step(pitch._BASS_CLEF_BOTTOM_STEP, {}) == 43
