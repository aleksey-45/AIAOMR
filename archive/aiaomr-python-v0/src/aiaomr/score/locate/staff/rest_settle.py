"""休止候选的冲突裁决：等符头/符干/横梁检出后按字形类别决定去留（R-19）。"""

from __future__ import annotations

from .heads import NoteHead
from .rest_types import RestMark, rest_box

# 与符头重叠的候选由这里裁决：unknown（以及 squiggle/hook）让位给符头，
# 判定口径为中心距 <0.70 格 或 bbox 相交（R-19）。
REST_HEAD_CLEAR_DEG = 0.70
# 与已检出的符干/横梁靠得太近的候选不是独立休止字形（例如被谱线切断的短梁片）：
# 外接框向四周扩 0.30 格仍与符干/梁的外接框相交就排除（R-19）。
REST_STRUCTURE_CLEAR_DEG = 0.30


def head_overlap(mark: RestMark, heads: list[NoteHead], deg: float) -> bool:
    """休止候选与已检出符头冲突：中心距 <0.70 格 或 bbox 相交（unknown/squiggle/hook 让位）。"""
    centre_x = mark.x + mark.width / 2.0
    centre_y = mark.y + mark.height / 2.0
    x0, y0, x1, y1 = rest_box(mark)
    for head in heads:
        if abs(centre_x - head.x) < REST_HEAD_CLEAR_DEG * deg and \
                abs(centre_y - head.y) < REST_HEAD_CLEAR_DEG * deg:
            return True
        head_x0, head_x1 = head.x - head.width / 2.0, head.x + head.width / 2.0
        head_y0, head_y1 = head.y - head.height / 2.0, head.y + head.height / 2.0
        if x0 <= head_x1 and head_x0 <= x1 and y0 <= head_y1 and head_y0 <= y1:
            return True
    return False


def near_structure(mark: RestMark, stems, beams, deg: float) -> bool:
    """候选外接框扩 0.30 格后是否碰到已检出的符干/横梁（贴着的短梁片不是独立休止字形）。"""
    limit = REST_STRUCTURE_CLEAR_DEG * deg
    x0, y0, x1, y1 = rest_box(mark)
    left, right = x0 - limit, x1 + limit
    top, bottom = y0 - limit, y1 + limit
    for beam in beams:
        if left <= beam.x1 and beam.x0 <= right and top <= beam.bottom and beam.top <= bottom:
            return True
    for stem in stems:
        if left <= stem.x and stem.x <= right and top <= stem.bottom and stem.top <= bottom:
            return True
    return False


def settle_rests(
    marks: list[RestMark],
    heads: list[NoteHead],
    stems,
    beams,
    deg: float,
) -> list[RestMark]:
    """用后检出的符头/符干/横梁裁决休止候选（rest-first 的第二步，R-19）。

    按字形类别分级：`bar` 直接保留（两端竖衬线会被 `find_stems` 当符干，不做结构否决）；
    `rect_sits`/`rect_hangs` 只做结构否决且优先于符头（符头侧已由 exclude 让路）；
    `squiggle`/`hook` 让位给符头；`unknown` 两者都做。
    """
    settled: list[RestMark] = []
    for mark in marks:
        if mark.kind == "bar":
            settled.append(mark)
            continue
        if mark.kind in {"rect_sits", "rect_hangs"}:
            if near_structure(mark, stems, beams, deg):
                continue
        elif mark.kind == "unknown":
            if head_overlap(mark, heads, deg) or near_structure(mark, stems, beams, deg):
                continue
        else:  # squiggle / hook
            if head_overlap(mark, heads, deg):
                continue
        settled.append(mark)
    return settled
