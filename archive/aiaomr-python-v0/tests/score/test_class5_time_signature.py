"""class-5 印刷拍号检测（`score/class5/time_signature.py`）与骨架事件表测试。

用 `TIMESIG_DIGITS` 模板在合成五线谱上画真实字号的堆叠数字对：检测器应逐小节产出
**变化**（box 域）；伪字形（只有 split 没有数字）、class-3 尺度（deg>24）都不产出。
"""

from __future__ import annotations

import numpy as np

from aiaomr.kernel.contracts import Page
from aiaomr.score.class5.time_signature import detect_page_time_signatures
from aiaomr.score.locate import skeleton_templates as templates
from aiaomr.score.skeleton_cv import CvFacts, time_signature_events
from tests.fixtures.pages import staff_page, staff_system

DEG = 20.0
LINES = [100.0, 120.0, 140.0, 160.0, 180.0]
BOXES = ((80.0, 300.0), (300.0, 520.0))


def _paint_digit(arr: np.ndarray, name: str, cx: int, cy: int, height: int) -> None:
    mask = templates.TIMESIG_DIGITS[name] > 0
    width = max(1, int(round(height * templates.CANVAS_WIDTH / templates.CANVAS_HEIGHT)))
    rows = np.clip((np.arange(height) * mask.shape[0] / height).astype(int),
                   0, mask.shape[0] - 1)
    cols = np.clip((np.arange(width) * mask.shape[1] / width).astype(int),
                   0, mask.shape[1] - 1)
    patch = mask[np.ix_(rows, cols)]
    top = cy - height // 2
    left = cx - width // 2
    arr[top: top + height, left: left + width][patch] = 0


def _paint_timesig(arr: np.ndarray, beats: str, beat_type: str, x: int) -> None:
    """分子画在第二线附近、分母画在第四线附近：run 以中谱线 split、总高 ≈4 格。"""
    height = int(round(1.5 * DEG))
    _paint_digit(arr, beats, x, int(LINES[0] + 0.5 * DEG), height)
    _paint_digit(arr, beat_type, x, int(LINES[3] + 0.5 * DEG), height)


def _page(arr: np.ndarray, deg: float = DEG) -> Page:
    system = staff_system(lines=LINES, boxes=BOXES, header_x0=0.0, header_x1=60.0)
    return Page(path="synth.png", width=arr.shape[1], height=arr.shape[0],
                deg=deg, systems=[system])


def test_detects_time_signature_changes() -> None:
    """合成 2/4（box1）+ 4/4（box2）：初始 4/4 下产出两处变化，页末生效 4/4。"""
    arr = staff_page(520, 300, lines=LINES)
    _paint_timesig(arr, "2", "4", 130)
    _paint_timesig(arr, "4", "4", 340)
    changes, current = detect_page_time_signatures((arr, 128.0), _page(arr), (4, 4))
    assert changes == [(1, 2, 4), (2, 4, 4)]
    assert current == (4, 4)


def test_same_signature_is_not_a_change() -> None:
    """全页都是 4/4（与初始相同）→ 不产出事件（读链保持默认 4/4 期望）。"""
    arr = staff_page(520, 300, lines=LINES)
    _paint_timesig(arr, "4", "4", 130)
    _paint_timesig(arr, "4", "4", 340)
    changes, current = detect_page_time_signatures((arr, 128.0), _page(arr), (4, 4))
    assert changes == []
    assert current == (4, 4)


def test_fake_split_glyph_is_not_a_time_signature() -> None:
    """只有"上下两半都有墨"的伪字形（梁/和弦样）→ 数字识别失败，不产出变化。"""
    arr = staff_page(520, 300, lines=LINES)
    arr[80:100, 320:345] = 0
    arr[150:170, 320:345] = 0
    changes, _current = detect_page_time_signatures((arr, 128.0), _page(arr), (4, 4))
    assert changes == []


def test_class3_scale_is_not_scanned() -> None:
    """class-3 尺度（deg>24）不进入检测：同一张图 decode 为无变化。"""
    arr = staff_page(520, 300, lines=LINES)
    _paint_timesig(arr, "2", "4", 130)
    changes, current = detect_page_time_signatures((arr, 128.0), _page(arr, 35.5), (4, 4))
    assert changes == []
    assert current == (4, 4)


def test_time_signature_events_include_initial_signature() -> None:
    """骨架事件表：初始拍号固定在 measure=1，页内变化按 box 序号追加。"""
    facts = CvFacts(timeSignature=(4, 4), timeSignatures=[(25, 2, 4), (26, 4, 4)])
    assert time_signature_events(facts) == [(1, 4, 4), (25, 2, 4), (26, 4, 4)]
    assert time_signature_events(CvFacts()) == []
