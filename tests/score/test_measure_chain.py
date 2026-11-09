"""M2 号链进定位：多小节休止反推、合并规则与 locate 阶段挂链（纯函数 + 假 ctx）。"""

from __future__ import annotations

from types import SimpleNamespace

import numpy as np
import pytest
from PIL import Image

from aiaomr.cli.stage_locate import PRINTED_CHAIN, _printed_chain
from aiaomr.kernel.contracts import MeasureBox, Page, PageSet, System
from aiaomr.score.locate.staff.numbers import (
    PrintedChain,
    PrintedNumber,
    merge_multirest,
    multirest_from_chain,
)


def _entry(measure: int, value: int | None, *, page: int = 0, system: int = 1) -> PrintedNumber:
    """chain 里的 page 是 0 基页下标（与 `read_printed_chain` 一致）。"""
    return PrintedNumber(page=page, system=system, value=value, x=float(measure * 10),
                         anchor_bar=measure, confidence=1.0)


def test_multirest_needs_two_sided_numbers_and_count_glyph() -> None:
    chain = PrintedChain(entries=(
        _entry(1, 1), _entry(2, 17), _entry(3, 18), _entry(10, 30),
    ))

    sections = multirest_from_chain(chain, lambda measure: measure in {1, 2, 10})

    assert sections == ((1, 16),)
    assert all(count > 1 for _measure, count in sections)


def test_multirest_without_count_glyph_is_not_inferred() -> None:
    chain = PrintedChain(entries=(_entry(1, 1), _entry(2, 17)))

    assert multirest_from_chain(chain, lambda _measure: False) == ()


def test_multirest_needs_both_neighbours() -> None:
    chain = PrintedChain(entries=(_entry(1, 1), _entry(2, 17)))

    assert multirest_from_chain(chain, lambda measure: measure == 2) == ()


def test_merge_keeps_existing_value_on_conflict() -> None:
    merged, added, conflicts, from_zero = merge_multirest(
        existing=[(8, 3)], proposals=[(1, 16), (8, 2)])

    assert merged == ((1, 16), (8, 3))
    assert added == (1,)
    assert conflicts == ((8, 3, 2),)
    assert from_zero is False


def test_merge_never_creates_from_zero() -> None:
    merged, added, conflicts, from_zero = merge_multirest(
        existing=[], proposals=[(1, 16)])

    assert merged == () and added == () and conflicts == () and from_zero is True


def test_merge_ignores_equal_sections_and_sorts() -> None:
    merged, added, conflicts, from_zero = merge_multirest(
        existing=[(17, 12), (8, 2)], proposals=[(8, 2), (1, 16)])

    assert merged == ((1, 16), (8, 2), (17, 12))
    assert added == (1,)
    assert conflicts == () and from_zero is False


def _fake_page(system_count: int = 2, boxes: int = 3) -> tuple[PageSet, list[Image.Image]]:
    systems = []
    for system_id in range(1, system_count + 1):
        top = 200.0 + (system_id - 1) * 300.0
        measures = [MeasureBox(index=(system_id - 1) * boxes + position + 1,
                               x0=200.0 + position * 500.0,
                               x1=700.0 + position * 500.0, width=500.0)
                    for position in range(boxes)]
        systems.append(System(
            id=system_id, page=0, y0=top, y1=top + 80.0,
            staffLines=[top + offset * 20.0 for offset in range(5)],
            tabY0=top + 130.0, tabY1=top + 190.0,
            tabLines=[top + 130.0, top + 150.0, top + 170.0, top + 190.0],
            measures=measures, headerX0=200.0, headerX1=560.0,
        ))
    page = Page(path="synthetic.png", width=1600, height=900, deg=20.0, systems=systems)
    pageset = PageSet(pages=[page], **{"class": 3}, degGlobal=20.0)
    return pageset, [Image.fromarray(np.full((900, 1600), 255, dtype=np.uint8)).convert("RGB")]


class _Reporter:
    def __init__(self) -> None:
        self.events: list[tuple[str, str, dict]] = []

    def emit(self, stage: str, event: str, **data) -> None:
        self.events.append((stage, event, data))


def _fake_ctx(tmp_path, pageset, images) -> SimpleNamespace:
    chain = PrintedChain(entries=(
        _entry(1, 1), _entry(2, 17), _entry(3, 18),
        _entry(4, 19, system=2), _entry(5, 20, system=2),
    ))
    return SimpleNamespace(
        pageset=pageset, images=images, out_dir=tmp_path, reporter=_Reporter(),
        printed_chain=chain, numbering_grid=None,
    )


def test_stage_locate_writes_printed_chain_artifact(tmp_path, monkeypatch) -> None:
    pageset, images = _fake_page()
    ctx = _fake_ctx(tmp_path, pageset, images)

    def fake_chain(_pageset, _images, video_scale=False, **kwargs):
        return ctx.printed_chain

    monkeypatch.setattr("aiaomr.cli.stage_locate.read_printed_chain", fake_chain)
    _printed_chain(ctx)

    artifact = tmp_path / PRINTED_CHAIN
    assert artifact.exists()
    assert ctx.printed_chain is not None
    assert any(event[1] == "printed.chain" for event in ctx.reporter.events)
    # 号差 16 vs 首系统 3 框 → 后系统首号 19 对不上 → gridUncertain 至少 1 条
    assert ctx.numbering_grid and ctx.numbering_grid[0]["reason"] == "number_vs_count_mismatch"


def test_stage_locate_failure_is_warn_only(tmp_path, monkeypatch) -> None:
    pageset, images = _fake_page()
    ctx = _fake_ctx(tmp_path, pageset, images)

    def boom(_pageset, _images, video_scale=False):
        raise RuntimeError("boom")

    monkeypatch.setattr("aiaomr.cli.stage_locate.read_printed_chain", boom)
    _printed_chain(ctx)

    assert any(event[1] == "printed.chain.failed"
               for event in ctx.reporter.events)
    assert not (tmp_path / PRINTED_CHAIN).exists()


def test_printed_number_dataclass_helpers_are_stable() -> None:
    chain = PrintedChain(entries=(_entry(1, 1), _entry(2, 2)))
    assert chain.system_start(1) == _entry(1, 1)
    assert chain.deltas() == ((1, 1, 2),)


@pytest.mark.parametrize("existing,proposals,expected_added", [
    ([(1, 5)], [(1, 5)], ()),
    ([(1, 5)], [(2, 3)], (2,)),
    ([(1, 5)], [(1, 5), (3, 2)], (3,)),
])
def test_merge_added_measures(existing, proposals, expected_added) -> None:
    _merged, added, _conflicts, _from_zero = merge_multirest(existing, proposals)
    assert added == expected_added
