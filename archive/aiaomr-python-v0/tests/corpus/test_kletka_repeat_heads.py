"""Клетка m7/m19 真图回归：反复记号 `|:` 后第一组八分音符的首符头不许漏（R-12/R-21）。

真实输入是 `out/p1/Клетка/input/1.png`（第 1 页第 3、6 个系统，两处都以 `|:` 开头）；
放这些真实产物时用例跑，缺文件时自动跳过。运行：

    .venv/Scripts/python.exe -m pytest tests/corpus/test_kletka_repeat_heads.py -v

真值：m7/m19 都是 4/4、8 个八分音符（8 × 480 = 3840 tick）。修复前几何只读出 7 个，
x 从 484.5 起、漏掉约 407 处的小节首符头。
"""

from __future__ import annotations

from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[2]
INPUT = ROOT / "out" / "p1" / "Клетка" / "input" / "1.png"

pytestmark = [
    pytest.mark.slow,
    pytest.mark.skipif(not INPUT.exists(), reason="需要 out/p1/Клетка/input/1.png（真实输入）"),
]

#: 小节号按整页顺序编号（与 PageSet 一致）：第 3 个系统的小节 1 = m7，第 6 个 = m19。
REPEAT_MEASURES = (7, 19)


def test_repeat_sign_first_measure_reads_all_eight_eighths() -> None:
    """两处以 `|:` 开头的小节都读出完整 8 个八分音符，且 headerX1 不越过首符头。"""
    from aiaomr.kernel.ir import TimeSignature
    from aiaomr.score.locate.page import detection_gray, locate_page
    from aiaomr.score.rhythm_second_opinion import _system_band
    from aiaomr.score.staff.rhythm import read_system_rhythm

    located, image = locate_page(str(INPUT))
    gray = detection_gray(image)
    signatures = [TimeSignature(measure=1, beats=4, beatType=4)]

    targets: dict[int, tuple[int, int]] = {}  # 全局小节号 → (系统序号, 系统内小节号)
    counter = 0
    for system_position, system in enumerate(located.systems, start=1):
        for box in system.measures:
            counter += 1
            if counter in REPEAT_MEASURES:
                targets[counter] = (system_position, box.index)

    found: dict[int, object] = {}
    for system_position, system in enumerate(located.systems, start=1):
        relative_to_absolute = {
            index: absolute for absolute, (position, index) in targets.items()
            if position == system_position
        }
        if not relative_to_absolute:
            continue
        band, sub_system = _system_band(gray, system, located.deg)
        for rhythm in read_system_rhythm(band, sub_system, signatures):
            absolute = relative_to_absolute.get(rhythm.measure)
            if absolute is None:
                continue
            found[absolute] = rhythm
            assert sub_system.headerX1 < rhythm.beats[0].x, (
                absolute, sub_system.headerX1, rhythm.beats[0].x)

    assert set(found) == set(REPEAT_MEASURES)
    for measure in REPEAT_MEASURES:
        rhythm = found[measure]
        assert rhythm.status == "ok", (measure, rhythm.status)
        assert rhythm.sumMatches is True, (measure, rhythm.sumReason)
        assert [beat.duration for beat in rhythm.beats] == ["eighth"] * 8, (
            measure, [beat.duration for beat in rhythm.beats])
