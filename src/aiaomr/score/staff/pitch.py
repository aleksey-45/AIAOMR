"""五条谱线 → 书写音高 → 发声音高（规格 §2.11 SP-01..SP-04）。

纯换算，不看图：输入是 y 坐标（或步数）与生效调号，输出 MIDI 音高。口径见 SP-03：

- 低音谱号（F 谱号）最下线 = 书写音高 G2（MIDI 43）；
- 线/间的一步 = 谱线间距的一半（`deg / 2`），从最下线向上数；
- 谱面书写音高比发声音高高一个八度，`sounding = written + clefTranspose`（GP 贝斯惯例 −12）。
"""

from __future__ import annotations

# 低音谱号最下线对应的步数：从最下线向上数，0 就是最下线（SP-03、§5.2）。
_BASS_CLEF_BOTTOM_STEP = 0
# 最下线的书写音高 G2 = MIDI 43（SP-03）。
_BASS_CLEF_BOTTOM_MIDI = 43
# 线/间位置容差：0.25 半格（SP-02；与 §5.2 `heads.py::_GRID_TOL_HALF` 同一个数）。
_GRID_TOL_HALF = 0.25

# 音名按 C 大调音阶排序；最下线是 G，所以它在音阶里的序号是 4，八度是 2。
_LETTERS = "CDEFGAB"
_LETTER_SEMITONES = (0, 2, 4, 5, 7, 9, 11)
_BOTTOM_LETTER_INDEX = 4  # G
_BOTTOM_OCTAVE = 2  # G2

# 升号调按 F-C-G-D-A-E-B 加升；降号调按 B-E-A-D-G-C-F 加降（五度圈的顺序）。
_SHARP_ORDER = "FCGDAEB"
_FLAT_ORDER = "BEADGCF"
_MAJOR_SHARPS = {
    "GMajor": 1,
    "DMajor": 2,
    "AMajor": 3,
    "EMajor": 4,
    "BMajor": 5,
    "F#Major": 6,
    "C#Major": 7,
}
_MAJOR_FLATS = {
    "FMajor": 1,
    "BbMajor": 2,
    "EbMajor": 3,
    "AbMajor": 4,
    "DbMajor": 5,
    "GbMajor": 6,
    "CbMajor": 7,
}
# 小调取关系大调（同名小调与它的关系大调共用调号）。
_RELATIVE_MAJOR = {
    "AMinor": "CMajor",
    "EMinor": "GMajor",
    "BMinor": "DMajor",
    "F#Minor": "AMajor",
    "C#Minor": "EMajor",
    "G#Minor": "BMajor",
    "D#Minor": "F#Major",
    "A#Minor": "C#Major",
    "DMinor": "FMajor",
    "GMinor": "BbMajor",
    "CMinor": "EbMajor",
    "FMinor": "AbMajor",
    "BbMinor": "DbMajor",
    "EbMinor": "GbMajor",
    "AbMinor": "CbMajor",
}


def _alterations_of(sharp_count: int, flat_count: int) -> dict[str, int]:
    """按五度圈顺序生成"音名 → ±1"的调号表。"""
    alterations: dict[str, int] = {}
    for letter in _SHARP_ORDER[:sharp_count]:
        alterations[letter] = 1
    for letter in _FLAT_ORDER[:flat_count]:
        alterations[letter] = -1
    return alterations


def key_alterations(key: str) -> dict[str, int] | None:
    """Guitar Pro 调名 → 音名到升降的映射（§2.11 SP-04）。

    认 15 大调 + 15 小调的 Guitar Pro 写法（`BMajor` / `F#Minor` / `BbMajor`…）。
    `CMajor` 是空表；小调一律走关系大调（`CMinor` = E♭大调 = 3 个降号）。
    未知调名返回 `None`，调用方必须 abstain，不许猜。
    """
    if not isinstance(key, str):
        return None
    if key == "CMajor":
        return {}
    if key in _MAJOR_SHARPS:
        return _alterations_of(_MAJOR_SHARPS[key], 0)
    if key in _MAJOR_FLATS:
        return _alterations_of(0, _MAJOR_FLATS[key])
    relative = _RELATIVE_MAJOR.get(key)
    if relative is not None:
        # 关系大调复用同一张表；AMinor 的关系大调是 CMajor，空表。
        if relative == "CMajor":
            return {}
        if relative in _MAJOR_SHARPS:
            return _alterations_of(_MAJOR_SHARPS[relative], 0)
        return _alterations_of(0, _MAJOR_FLATS[relative])
    return None


def _half_step(staff_lines: list[float]) -> float | None:
    """线/间的一步 = 相邻谱线间距的一半（取中位间距，抗 1 px 抖动）。"""
    if len(staff_lines) < 2:
        return None
    gaps = [later - earlier for earlier, later in zip(staff_lines, staff_lines[1:])]
    if any(gap <= 0 for gap in gaps):
        return None
    ordered = sorted(gaps)
    middle = len(ordered) // 2
    median = ordered[middle] if len(ordered) % 2 else (ordered[middle - 1] + ordered[middle]) / 2.0
    return median / 2.0


def step_of(y: float, staff_lines: list[float]) -> int | None:
    """符头中心 y → 步数（最下线为 0，向上递增；SP-02）。

    按最近的线/间位置取整；偏差 > 0.25 半格返回 `None`（abstain，不猜）。
    """
    half = _half_step(staff_lines)
    if half is None:
        return None
    bottom = float(staff_lines[-1])
    steps = (bottom - float(y)) / half
    nearest = int(steps + 0.5) if steps >= 0 else -int(-steps + 0.5)
    if abs(steps - nearest) > _GRID_TOL_HALF:
        return None
    return nearest + _BASS_CLEF_BOTTOM_STEP


def letter_octave_of_step(step: int) -> tuple[str, int]:
    """步数 → (音名, 八度)：低音谱号最下线是 G2，向上跨 C 时八度进位（SP-03）。

    临时记号的"同小节延续"要按"同音名 + 同八度"找目标音，所以单独把这个映射交出来；
    `written_of_step` 也用它，避免同一套音阶逻辑写两遍。
    """
    total = _BOTTOM_LETTER_INDEX + int(step)
    letter_index = total % len(_LETTERS)
    octave = _BOTTOM_OCTAVE + total // len(_LETTERS)
    return _LETTERS[letter_index], octave


def written_of_step(step: int, alterations: dict[str, int]) -> int:
    """步数 → 书写音高（MIDI）：按调号给音名加升降，跨 C 时八度进位（SP-03）。"""
    letter, octave = letter_octave_of_step(step)
    midi = (octave + 1) * 12 + _LETTER_SEMITONES[_LETTERS.index(letter)]
    return midi + int(alterations.get(letter, 0))


def sounding_of_step(step: int, alterations: dict[str, int], clef_transpose: int) -> int:
    """步数 → 发声音高（MIDI）= 书写音高 + clefTranspose（SP-03）。"""
    return written_of_step(step, alterations) + int(clef_transpose)
