"""骨架机器读取的真图回归：gallery（非留出）读准，四曲（留出）读数与基线一致。

gallery 是模板来源（5 页 88 个印刷小节号），这里验证"读得回来"；
四曲是留出集，验证拍号/调号/多小节休止与当前模型基线逐项一致（ND/老人与海含多小节休止）。
需要 `out/tmp/bench-base/*/pageset.json` 与 `out/p1/*/input/*.png`（真实 run 产物，不入库）。
"""

from __future__ import annotations

import json
from pathlib import Path

import numpy as np
import pytest
from PIL import Image

from aiaomr.kernel.contracts import PageSet
from aiaomr.score.skeleton_cv import read_skeleton_cv

ROOT = Path(__file__).resolve().parents[2]
GALLERY = ROOT / "tests" / "fixtures" / "staff" / "gallery" / "export"
BENCH = ROOT / "out" / "tmp" / "bench-base"
SONGS = {
    "night-dancer": ((4, 4), "BbMajor"),
    "kletka": ((4, 4), "BbMajor"),
    "rokunen": ((4, 4), "DMajor"),
    "old-man": ((4, 4), "FMajor"),
}

pytestmark = pytest.mark.slow


def _pageset(name: str) -> PageSet:
    path = BENCH / name / "pageset.json"
    if not path.exists():
        pytest.skip(f"缺少 {path}（bench 真图产物，不入库）")
    return PageSet.model_validate_json(path.read_text(encoding="utf-8"))


def _images(pageset: PageSet):
    return [Image.open(page.path).convert("RGB") for page in pageset.pages]


@pytest.fixture(scope="module")
def gallery_facts():
    """gallery 5 页：定位 + 机器读数只跑一次（真图慢）。"""
    from aiaomr.score.locate.page import locate

    pageset, _images = locate([str(GALLERY / f"page{i:02d}.png") for i in range(1, 6)], 3)
    images = [Image.open(GALLERY / f"page{index + 1:02d}.png").convert("RGB")
              for index in range(len(pageset.pages))]
    return pageset, images, read_skeleton_cv(pageset, images)


def test_gallery_printed_measure_numbers_are_read(gallery_facts) -> None:
    """非留出 gallery：88 个印刷小节号至少读出 74 个（实测 76；12 个空位是拍号/调号
    切换处的小节，GP 不在那里印小节号）。"""
    _pageset_obj, _images_list, facts = gallery_facts
    assert len(facts.printed) >= 74
    assert min(facts.printed.values()) == 1
    assert max(facts.printed.values()) == 88


def test_gallery_time_signature_and_clef(gallery_facts) -> None:
    _pageset_obj, _images_list, facts = gallery_facts
    assert facts.timeSignature == (4, 4)
    assert facts.clef == "bass"


def test_gallery_key_signatures_on_systems(gallery_facts) -> None:
    """gallery 第 3 页第 7/8 系统：1 个升号、2 个降号（真值 keySignature 1 / −2）。"""
    from aiaomr.score.locate.skeleton import gray, page_cut, read_key_signature

    pageset, images, _facts = gallery_facts
    page = pageset.pages[2]
    arr = gray(images[2])
    cut = page_cut(arr)
    sharp = page.systems[6]
    assert read_key_signature(arr, sharp, (sharp.y1 - sharp.y0) / 4.0, cut) == ("GMajor", 1)
    flats = page.systems[7]
    assert read_key_signature(arr, flats, (flats.y1 - flats.y0) / 4.0, cut) == ("BbMajor", 2)


@pytest.mark.parametrize("song", sorted(SONGS))
def test_song_skeleton_cv_matches_baseline(song: str) -> None:
    """四曲留出：拍号/调号与当前模型基线一致；多小节休止以基线为参照逐项核对。"""
    pageset = _pageset(song)
    facts = read_skeleton_cv(pageset, _images(pageset))
    signature, key = SONGS[song]
    assert facts.timeSignature == signature
    assert facts.keySignature[0] == key
    baseline_path = BENCH / song / "skeleton.json"
    if not baseline_path.exists():
        pytest.skip(f"缺少 {baseline_path}（bench 基线，不入库）")
    baseline = json.loads(baseline_path.read_text(encoding="utf-8"))
    if baseline["multiRest"]:
        assert facts.multiRest == [(section["measure"], section["count"])
                                   for section in baseline["multiRest"]]


def test_old_man_multirest_includes_trailing_section() -> None:
    """老人与海：12 段多小节休止，末段用休止条上方计数数字读出 6。"""
    pageset = _pageset("old-man")
    facts = read_skeleton_cv(pageset, _images(pageset))
    assert len(facts.multiRest) == 12
    assert facts.multiRest[-1] == (58, 6)


def _skeleton_chain_fields(pageset, images) -> dict:
    """整条 skeleton 链的逐字段读数（同一页图、同一份灰度的输出快照）。"""
    from aiaomr.score.locate import skeleton as sk_mod
    from aiaomr.score.locate.staff.numbers import read_printed_chain
    from aiaomr.score.skeleton_cv import detect_multirest

    printed = sk_mod.read_printed_measures(pageset, images)
    chain = read_printed_chain(pageset, images)
    return {
        "cuts": [sk_mod.page_cut(sk_mod.gray(image)) for image in images],
        "printed": printed,
        "multirest": detect_multirest(pageset, images, printed),
        "chain_report": chain.report(),
        "chain_entries": [
            (entry.page, entry.system, entry.value, entry.x, entry.anchor_bar,
             entry.confidence, entry.reasons)
            for entry in chain.entries
        ],
    }


def test_gray_uint8_matches_float32(gallery_facts, monkeypatch) -> None:
    """uint8 灰度与旧 float32 灰度逐字段等价（skeleton 链的验收门）。

    同一批真图（复用 gallery fixture，不再解一遍 34MP 图）：`page_cut`、
    `read_printed_measures`、`detect_multirest`、`read_printed_chain` 必须逐字段相等。"""
    from aiaomr.score.locate import skeleton as sk_mod

    pageset, images, _facts = gallery_facts
    current = _skeleton_chain_fields(pageset, images)
    assert sk_mod.gray(images[0]).dtype == np.uint8

    def legacy_float32_gray(image):
        return np.asarray(image.convert("L"), dtype=np.float32)

    monkeypatch.setattr(sk_mod, "gray", legacy_float32_gray)
    reference = _skeleton_chain_fields(pageset, images)
    for field in current:
        assert current[field] == reference[field], field
