"""TAB 字形事实 / 滑弦结果落盘缓存的序列化测试（计划 A1）。"""

from __future__ import annotations

from types import SimpleNamespace

import pytest

from aiaomr.cli.geometry_cache import layout_key, load_tab_geometry, save_tab_geometry
from aiaomr.score.locate.tab.glyphs import BlockValue
from aiaomr.score.tab.cache import (
    TAB_CACHE_VERSION,
    pack_slides,
    pack_tab_facts,
    unpack_slides,
    unpack_tab_facts,
)
from aiaomr.score.tab.read import TabFacts
from aiaomr.score.verify.digit_check import DigitCountFact, GlyphFact


def _tab_facts(machine_labels=None) -> TabFacts:
    """构造一个含 BlockValue / GlyphFact / DigitCountFact 的小 TabFacts。"""
    block = {"string": 1, "tied": False, "glyphs": 2, "x": 100.0,
             "xLeft": 90.0, "xRight": 110.0}
    label = BlockValue(labels=("1", "2"), value=12, mute=False, score=0.97, margin=0.42)
    mute = BlockValue(labels=("X",), value=None, mute=True, score=0.9, margin=0.3)
    labels = [label, None, mute]
    return TabFacts(
        blocks_by_measure={3: [block]},
        labels_by_measure={3: labels},
        facts=[GlyphFact(measure=3, note_index=0, model_digit="1", geom_label="1",
                         score=0.97, margin=0.42, block_glyphs=2)],
        counts=[DigitCountFact(measure=3, notes=1, blocks=1, paired=1,
                               unpaired_blocks=0, untied_unpaired_notes=0)],
        samples=[],
        classes={"0": 3, "X": 3},
        removed=1,
        abstained_blocks=2,
        machine_labels_by_measure=machine_labels if machine_labels is not None else {3: labels},
        suspects=[{"measure": 3, "block": 1, "string": 2, "reason": "abstain"}],
    )


def test_pack_unpack_roundtrip() -> None:
    """逐字段相等；samples 不落盘（unpack 后为空列表）。"""
    original = _tab_facts()
    payload = pack_tab_facts(original)

    restored = unpack_tab_facts(payload)

    assert restored.blocks_by_measure == original.blocks_by_measure
    assert restored.labels_by_measure == original.labels_by_measure
    assert restored.machine_labels_by_measure == original.machine_labels_by_measure
    assert restored.facts == original.facts
    assert restored.counts == original.counts
    assert restored.classes == original.classes
    assert restored.removed == original.removed
    assert restored.abstained_blocks == original.abstained_blocks
    assert restored.suspects == original.suspects
    assert restored.samples == []
    assert "samples" not in payload


def test_unpack_rejects_wrong_version() -> None:
    payload = pack_tab_facts(_tab_facts())
    payload["version"] = TAB_CACHE_VERSION + 1

    with pytest.raises(ValueError):
        unpack_tab_facts(payload)


def test_slides_roundtrip() -> None:
    slides = {7: [(2, 123.5, "left", "up")], 8: [(1, 200.0, "right", "down")]}

    assert unpack_slides(pack_slides(slides)) == slides


def test_save_and_load_evidence_roundtrip(tmp_path) -> None:
    """落盘 + 读回：键不符（inputSha）当没缓存；命中返回两遍事实与滑弦结果。"""
    pageset = SimpleNamespace(model_dump_json=lambda: '{"pages": []}')
    tab1 = _tab_facts()
    tab2 = _tab_facts(machine_labels={3: [None]})
    slides = {3: [(1, 12.0, "left", "up")]}
    path = tmp_path / "tab-geometry.json"

    save_tab_geometry(path, "sha-abc", pageset, tab1, tab2, slides)
    loaded = load_tab_geometry(path, "sha-abc", pageset)

    assert loaded is not None
    first, second, got_slides = loaded
    assert first.facts == tab1.facts
    assert second.machine_labels_by_measure == {3: [None]}
    assert got_slides == slides
    assert load_tab_geometry(path, "other-sha", pageset) is None
    other_layout = SimpleNamespace(model_dump_json=lambda: '{"pages": [1]}')
    assert load_tab_geometry(path, "sha-abc", other_layout) is None
    assert layout_key(pageset) != layout_key(other_layout)
    assert layout_key(pageset) == layout_key(pageset)


def test_corrupt_cache_is_ignored(tmp_path) -> None:
    pageset = SimpleNamespace(model_dump_json=lambda: '{"pages": []}')
    path = tmp_path / "tab-geometry.json"
    path.write_text("{not json", encoding="utf-8")

    assert load_tab_geometry(path, "sha-abc", pageset) is None
