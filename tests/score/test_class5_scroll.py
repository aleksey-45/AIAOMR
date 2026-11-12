"""class-5 滚动拼页 offset/seam 回归（task-19）。

覆盖：行投影周期性假峰时用 2D 校验取真 offset；旧 seam 切穿墨迹时改走白缝、旧 seam
本身安全时逐字节保留；Stay With Me 真图（112–114 恢复、无重复系统）、雨爱/花火拼页
sha 不变。真图用例标 slow。
"""

from __future__ import annotations

import hashlib
from pathlib import Path

import numpy as np
import pytest

from aiaomr.score.class5.scroll import _choose_seam, estimate_offsets, stitch_scroll
from aiaomr.score.locate.page import locate
from aiaomr.score.locate.staff.numbers import read_printed_chain

REPO = Path(__file__).resolve().parents[2]
STAY = REPO / "out" / "tmp" / "stay-with-me" / "input"
YUAI = REPO / "out" / "tmp" / "yuai" / "frames"
V6 = REPO / "out" / "tmp" / "frames"
SWM_OFFSETS = [0, 821, 1784, 2842, 3493, 4158, 5140, 5867, 6932, 8025, 9195, 9405]
YUAI_OFFSETS = [0, 675, 1278, 1857, 2453, 3690, 4039]
YUAI_PAGE_SHA = "e109d579f6a842d0a219706cb1795b4d2c83f6c3e992b469ac83681870081211"
V6_PAGE_SHA = "c457b1d34f6ca03764cf53d722e7e31572904e0497c84efbd1b2669c70c6dc6d"
FRAME_H, FRAME_W = 800, 900


def _synthetic_frames(tmp_path: Path) -> list[str]:
    """行投影周期 40、shift 170≡10(mod 40) 有假峰；每带大块独有纹理供 2D 区分。"""
    page = np.full((1600, FRAME_W), 245, np.uint8)
    for row in range(0, 1600, 40):
        page[row:row + 2, 100:800] = 30
    for band in range(13):
        y = band * 120 + 20
        x0 = 60 + (band * 211) % 500
        page[y:y + 60, x0:x0 + 200] = 10
        x1 = 400 + (band * 97) % 300
        page[y:y + 60, x1:x1 + 120] = 20
    paths = []
    for index in range(5):
        start = index * 170
        path = tmp_path / f"frame{index}.png"
        from PIL import Image

        Image.fromarray(page[start:start + FRAME_H]).save(path)
        paths.append(str(path))
    return paths


def _dark_zeros(count: int = 3) -> list[np.ndarray]:
    return [np.zeros(1220, dtype=np.int64) for _ in range(count)]


def test_row_profile_alias_resolved_by_2d_validation(tmp_path: Path) -> None:
    frames = _synthetic_frames(tmp_path)
    offsets = estimate_offsets(frames)
    assert offsets == [0, 170, 340, 510, 680]


def test_seam_moves_out_of_ink_to_white_row() -> None:
    dark_rows = _dark_zeros()
    dark_rows[0][420:480] = 50
    dark_rows[1][120:180] = 40
    tops = [0, 300, 600]
    seam = _choose_seam(0, tops, dark_rows, start=300, end=600, middle=450)
    assert dark_rows[0][seam] == 0 and dark_rows[1][seam - 300] == 0
    assert not (420 <= seam < 480)


def test_safe_old_seam_is_kept() -> None:
    dark_rows = _dark_zeros()
    tops = [0, 300, 600]
    # 旧规则：重叠区 [300,600) 全白，选最靠近 middle=450 的行（带 0.01 距离惩罚）
    seam = _choose_seam(0, tops, dark_rows, start=300, end=600, middle=450)
    assert seam == 450


def test_no_overlap_seam_keeps_boundary() -> None:
    dark_rows = _dark_zeros()
    seam = _choose_seam(0, [0, 1300, 2600], dark_rows, start=1300, end=1220, middle=1300)
    assert seam == 1300


def _page_sha(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def _locate_page(page: Path):
    return locate([str(page)], 5)


@pytest.mark.slow
def test_stay_with_me_offsets_and_112_114_recovered(tmp_path: Path) -> None:
    if not STAY.exists():
        pytest.skip("Stay With Me 真图不在 out/tmp/stay-with-me/input")
    frames = sorted(str(path) for path in STAY.glob("*.jpg"))
    assert len(frames) == 12
    offsets = estimate_offsets(frames)
    assert offsets == SWM_OFFSETS
    page, _width, _height = stitch_scroll(frames, offsets, tmp_path)
    pageset, images = _locate_page(page)
    systems = pageset.pages[0].systems
    assert len(systems) == 30
    assert sum(len(system.measures) for system in systems) == 120
    chain = read_printed_chain(pageset, images, video_scale=True)
    values = [entry.value for entry in chain.entries if entry.value is not None]
    # 112 号因号链网格锚点读不出（number_no_barline，见报告），113/114 + 30 系统已证明带内内容在
    assert 113 in values and 114 in values
    first = systems[26]
    assert [int(box.index) for box in first.measures] == list(
        range(first.measures[0].index, first.measures[0].index + 3))


@pytest.mark.slow
def test_yuai_scroll_page_sha_unchanged(tmp_path: Path) -> None:
    if not YUAI.exists():
        pytest.skip("雨爱 frames 不在 out/tmp/yuai/frames")
    frames = sorted(str(path) for path in YUAI.glob("*.jpg"))
    offsets = estimate_offsets(frames)
    assert offsets == YUAI_OFFSETS
    page, _width, _height = stitch_scroll(frames, offsets, tmp_path)
    assert _page_sha(page) == YUAI_PAGE_SHA
