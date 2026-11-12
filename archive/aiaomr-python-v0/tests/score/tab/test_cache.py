"""TAB 字形事实 / 滑弦结果落盘缓存的序列化测试（计划 A1）。"""

from __future__ import annotations

from types import SimpleNamespace

from aiaomr.cli.geometry_cache import load_tab_geometry
from aiaomr.score.locate.tab.glyphs import BlockValue
from aiaomr.score.tab.cache import (
    pack_tab_facts,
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


def test_corrupt_cache_is_ignored(tmp_path) -> None:
    pageset = SimpleNamespace(model_dump_json=lambda: '{"pages": []}')
    path = tmp_path / "tab-geometry.json"
    path.write_text("{not json", encoding="utf-8")

    assert load_tab_geometry(path, "sha-abc", pageset) is None
