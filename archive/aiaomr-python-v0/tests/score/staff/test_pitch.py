"""`score/staff/pitch.py`：五条谱线 + 调号 → 音高（规格 §2.11 SP-01..SP-05）。

口径（SP-03）：低音谱号最下线 = 书写音高 G2（MIDI 43）；书写音高按调号加升降，
发声音高 = 书写音高 + `clefTranspose`（GP 贝斯惯例 −12）。所有数字写死规格值。
"""

from __future__ import annotations

import pytest

from aiaomr.score.staff import pitch
from aiaomr.score.staff.pitch import (
    key_alterations,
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


def test_written_pitch_in_c_major() -> None:
    """C 大调：最下线 G2 = 43，向上跨 C 时八度进位（SP-03）。"""
    assert written_of_step(0, {}) == 43
    assert written_of_step(1, {}) == 45
    assert written_of_step(2, {}) == 47
    assert written_of_step(3, {}) == 48
    assert written_of_step(7, {}) == 55
    assert written_of_step(10, {}) == 60
    assert written_of_step(-1, {}) == 41
    assert written_of_step(-4, {}) == 36
    assert written_of_step(-7, {}) == 31


def test_bass_clef_bottom_line_constants_are_locked() -> None:
    """§5.2：`_BASS_CLEF_BOTTOM_STEP` = 0，最下线书写 G2（MIDI 43）。"""
    assert pitch._BASS_CLEF_BOTTOM_STEP == 0
    assert written_of_step(pitch._BASS_CLEF_BOTTOM_STEP, {}) == 43
