"""T7/T8：warm 复用画像/号链缓存 + preprocess 解码复用（计划 Task 7/8）。

口径：
- `--resume` 命中缓存时不调用 `read_printed_chain` / `PageProfile.measure`，读回值逐字段等于现算；
- 缓存键 = inputSha256 + layoutKey + 版本号，版面一改就作废；
- 干净页 preprocess 耗时只进 `ctx.stage_ms`（→ metrics.json），不发事件（spec PP-05）；
- preprocess 已解码的页图被 locate 直接复用，不再按路径解码第二次。
"""

from __future__ import annotations

import dataclasses
import json
from pathlib import Path

import pytest

from aiaomr.cli import stage_locate
from aiaomr.score.locate.staff.numbers import read_printed_chain
from aiaomr.score.route import PageProfile
from tests.fixtures.fakes import make_ctx, write_page

ROOT = Path(__file__).resolve().parents[1]
REAL_PAGE = ROOT / "tests/fixtures/staff/gallery/export/page01.png"


def _ctx(out_dir, pages, *, resume: bool = False, input_class: int = 3):
    """stage_locate / stage_preprocess 需要的最小上下文（不需要 Config/预算）。"""
    ctx = make_ctx(
        out_dir=Path(out_dir),
        pages=[str(item) for item in pages],
        sha="sha-test",
        args={"resume": resume, "input_class": input_class, "until": "locate"},
    )
    ctx.out_dir.mkdir(parents=True, exist_ok=True)
    return ctx


def _cold_run(tmp_path, sources):
    """第一次（冷）locate：写 pageset/printed-chain/page-profile 三份缓存。"""
    ctx = _ctx(tmp_path / "out", sources)
    stage_locate.stage_locate(ctx)
    return ctx


def _entries(chain) -> list[dict]:
    return [dataclasses.asdict(entry) for entry in chain.entries]


# --- T7：画像缓存 ------------------------------------------------------------


def test_resume_reads_page_profile(tmp_path, monkeypatch) -> None:
    """第二次 --resume 不再 measure 画像；读回 summary() 与冷跑逐字段相等。"""
    source = write_page(tmp_path)
    cold = _cold_run(tmp_path, [source])
    calls: list[int] = []
    real = PageProfile.measure

    def counting(cls, *args, **kwargs):
        calls.append(1)
        return real.__func__(cls, *args, **kwargs)

    monkeypatch.setattr(stage_locate.PageProfile, "measure", classmethod(counting))
    resume = _ctx(tmp_path / "out", [source], resume=True)
    stage_locate.stage_locate(resume)

    assert calls == []
    assert resume.profile is not None
    assert resume.profile.summary() == cold.profile.summary()


# --- T7：印刷号链缓存 --------------------------------------------------------


@pytest.mark.slow
def test_resume_reads_printed_chain(tmp_path, monkeypatch) -> None:
    """真图第二次 --resume 不再 read_printed_chain；读回条目/report 与现算逐字段相等。"""
    cold = _cold_run(tmp_path, [REAL_PAGE])
    assert cold.printed_chain is not None
    called: list[int] = []

    def counting(*args, **kwargs):
        called.append(1)
        return read_printed_chain(*args, **kwargs)

    monkeypatch.setattr(stage_locate, "read_printed_chain", counting)
    resume = _ctx(tmp_path / "out", [REAL_PAGE], resume=True)
    stage_locate.stage_locate(resume)

    assert called == []
    fresh = read_printed_chain(cold.pageset, cold.images)
    assert _entries(resume.printed_chain) == _entries(fresh)
    assert resume.printed_chain.report() == fresh.report()
    assert resume.printed_chain.deltas() == fresh.deltas()
    assert resume.numbering_grid == cold.numbering_grid


def test_cache_key_invalidates_on_layout_change(tmp_path, monkeypatch) -> None:
    """pageset 版面一改（layoutKey 变）：画像与号链都当没缓存，重新计算。"""
    source = write_page(tmp_path)
    _cold_run(tmp_path, [source])
    pageset_path = tmp_path / "out" / "pageset.json"
    raw = json.loads(pageset_path.read_text(encoding="utf-8"))
    raw["pages"][0]["systems"][0]["measures"][0]["x1"] += 13.0
    pageset_path.write_text(json.dumps(raw), encoding="utf-8")

    profile_calls: list[int] = []
    chain_calls: list[int] = []
    real_measure = PageProfile.measure
    real_chain = stage_locate.read_printed_chain

    def counting_measure(cls, *args, **kwargs):
        profile_calls.append(1)
        return real_measure.__func__(cls, *args, **kwargs)

    def counting_chain(*args, **kwargs):
        chain_calls.append(1)
        return real_chain(*args, **kwargs)

    monkeypatch.setattr(stage_locate.PageProfile, "measure", classmethod(counting_measure))
    monkeypatch.setattr(stage_locate, "read_printed_chain", counting_chain)
    resume = _ctx(tmp_path / "out", [source], resume=True)
    stage_locate.stage_locate(resume)

    assert profile_calls == [1]
    assert chain_calls == [1]


# --- T8：preprocess 解码复用 + metrics --------------------------------------


# --- T16：印刷号链复用 plain-L 页级事实 ---------------------------------------

# 口径提醒：`read_printed_chain(facts=)` 要的是 skeleton `page_region` 的
# (plain L, page_cut)，**不是** PageFacts 的检测灰度（彩度白化）——彩页上两者不等。


