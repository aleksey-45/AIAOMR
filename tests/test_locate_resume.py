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
import time
from pathlib import Path
from types import SimpleNamespace

import numpy as np
import pytest
from PIL import Image

from aiaomr.cli import preprocess as cli_preprocess
from aiaomr.cli import stage_locate
from aiaomr.score.locate import page
from aiaomr.score.locate.skeleton import page_region
from aiaomr.score.locate.staff.numbers import read_printed_chain
from aiaomr.score.route import PageProfile
from tests.fixtures.pages import one_system_page

ROOT = Path(__file__).resolve().parents[1]
REAL_PAGE = ROOT / "tests/fixtures/staff/gallery/export/page01.png"


class _Reporter:
    def __init__(self) -> None:
        self.events: list[tuple[tuple, dict]] = []

    def emit(self, *args, **kwargs) -> None:
        self.events.append((args, kwargs))


class _Ctx:
    """stage_locate / stage_preprocess 需要的最小上下文（不需要 Config/预算）。"""

    def __init__(self, out_dir, pages, *, resume: bool = False, input_class: int = 3) -> None:
        self.args = SimpleNamespace(resume=resume, input_class=input_class,
                                    until="locate", force=[])
        self.out_dir = Path(out_dir)
        self.out_dir.mkdir(parents=True, exist_ok=True)
        self.pages = [str(item) for item in pages]
        self.reporter = _Reporter()
        self.stage_ms: dict[str, int] = {}
        self.profile = None
        self.sha = "sha-test"
        self.images: list = []
        self.pageset = None
        self.printed_chain = None
        self.numbering_grid = None
        self.stopped = False

    def stage_begin(self, name: str) -> float:
        self.reporter.emit("run", "stage.started", stage=name)
        return time.monotonic()

    def stage_end(self, name: str, start: float, **data) -> None:
        self.stage_ms[name] = int((time.monotonic() - start) * 1000)
        self.reporter.emit("run", "stage.finished", stage=name, **data)


def _write_page(tmp_path, name: str = "page.png") -> Path:
    arr, _bands = one_system_page(width=1600, height=420, deg=12, bars=(60, 500, 940))
    path = tmp_path / name
    Image.fromarray(arr).convert("RGB").save(path)
    return path


def _cold_run(tmp_path, sources) -> _Ctx:
    """第一次（冷）locate：写 pageset/printed-chain/page-profile 三份缓存。"""
    ctx = _Ctx(tmp_path / "out", sources)
    stage_locate.stage_locate(ctx)
    return ctx


def _entries(chain) -> list[dict]:
    return [dataclasses.asdict(entry) for entry in chain.entries]


# --- T7：画像缓存 ------------------------------------------------------------


def test_resume_reads_page_profile(tmp_path, monkeypatch) -> None:
    """第二次 --resume 不再 measure 画像；读回 summary() 与冷跑逐字段相等。"""
    source = _write_page(tmp_path)
    cold = _cold_run(tmp_path, [source])
    calls: list[int] = []
    real = PageProfile.measure

    def counting(cls, *args, **kwargs):
        calls.append(1)
        return real.__func__(cls, *args, **kwargs)

    monkeypatch.setattr(stage_locate.PageProfile, "measure", classmethod(counting))
    resume = _Ctx(tmp_path / "out", [source], resume=True)
    stage_locate.stage_locate(resume)

    assert calls == []
    assert resume.profile is not None
    assert resume.profile.summary() == cold.profile.summary()


def test_resume_lazy_pages_are_not_decoded(tmp_path) -> None:
    """画像/号链双命中时页图只 `Image.open` 拿尺寸：stage_locate 内不解码像素。"""
    source = _write_page(tmp_path)
    _cold_run(tmp_path, [source])

    resume = _Ctx(tmp_path / "out", [source], resume=True)
    stage_locate.stage_locate(resume)

    assert resume.images and all(getattr(image, "_im", None) is None for image in resume.images)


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
    resume = _Ctx(tmp_path / "out", [REAL_PAGE], resume=True)
    stage_locate.stage_locate(resume)

    assert called == []
    fresh = read_printed_chain(cold.pageset, cold.images)
    assert _entries(resume.printed_chain) == _entries(fresh)
    assert resume.printed_chain.report() == fresh.report()
    assert resume.printed_chain.deltas() == fresh.deltas()
    assert resume.numbering_grid == cold.numbering_grid


def test_cache_key_invalidates_on_layout_change(tmp_path, monkeypatch) -> None:
    """pageset 版面一改（layoutKey 变）：画像与号链都当没缓存，重新计算。"""
    source = _write_page(tmp_path)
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
    resume = _Ctx(tmp_path / "out", [source], resume=True)
    stage_locate.stage_locate(resume)

    assert profile_calls == [1]
    assert chain_calls == [1]


# --- T8：preprocess 解码复用 + metrics --------------------------------------


def test_preprocess_decoded_images_reused_by_locate(tmp_path, monkeypatch) -> None:
    """每页只解码一次：preprocess 解码后 locate 直接复用，不再调用 load_page。"""
    source = _write_page(tmp_path)
    counts = {"preprocess": 0, "locate": 0}
    real_preprocess_load = cli_preprocess.load_page_image
    real_locate_load = page.load_page

    def counting_preprocess(path):
        counts["preprocess"] += 1
        return real_preprocess_load(path)

    def counting_locate(path):
        counts["locate"] += 1
        return real_locate_load(path)

    monkeypatch.setattr(cli_preprocess, "load_page_image", counting_preprocess)
    monkeypatch.setattr(page, "load_page", counting_locate)
    ctx = _Ctx(tmp_path / "out", [source])
    cli_preprocess.stage_preprocess(ctx)
    stage_locate.stage_locate(ctx)

    assert counts["preprocess"] == 1
    assert counts["locate"] == 0, "locate 不应再按路径解码一次"


def test_metrics_has_preprocess_stage_ms(tmp_path) -> None:
    """干净页 preprocess 耗时进 `ctx.stage_ms`（metrics.json 的 stagesMs.preprocess）且零事件。"""
    source = _write_page(tmp_path)
    ctx = _Ctx(tmp_path / "out", [source])

    cli_preprocess.stage_preprocess(ctx)

    assert isinstance(ctx.stage_ms.get("preprocess"), int)
    assert ctx.stage_ms["preprocess"] > 0
    assert ctx.reporter.events == [], "干净页 preprocess 不许发事件（PP-05）"


# --- T16：印刷号链复用 plain-L 页级事实 ---------------------------------------

# 口径提醒：`read_printed_chain(facts=)` 要的是 skeleton `page_region` 的
# (plain L, page_cut)，**不是** PageFacts 的检测灰度（彩度白化）——彩页上两者不等。


@pytest.mark.slow
def test_printed_chain_uses_page_facts(tmp_path, monkeypatch) -> None:
    """冷跑想链时并行算 plain-L 事实传给 read_printed_chain；无 facts 旧路逐字段相等。"""
    captured: list = []
    real = stage_locate.read_printed_chain

    def spy(pageset, images, video_scale=False, facts=None):
        if facts is not None:
            assert set(facts) == set(range(1, len(pageset.pages) + 1))
            for index, image in enumerate(images, start=1):
                luma, cut = page_region(image)
                assert np.array_equal(facts[index][0], luma)
                assert facts[index][1] == cut
        captured.append(facts)
        return real(pageset, images, video_scale=video_scale, facts=facts)

    monkeypatch.setattr(stage_locate, "read_printed_chain", spy)
    ctx = _cold_run(tmp_path, [REAL_PAGE])

    assert captured and captured[0] is not None
    fresh = read_printed_chain(ctx.pageset, ctx.images)
    assert _entries(ctx.printed_chain) == _entries(fresh)
    assert ctx.printed_chain.report() == fresh.report()
    assert ctx.numbering_grid == stage_locate._numbering_grid(fresh, ctx.pageset)
    assert all(page.page_facts_of(item) is None for item in ctx.pageset.pages)


def test_printed_chain_video_scale_also_uses_facts(tmp_path, monkeypatch) -> None:
    """class-5（video_scale=True）号链同样复用 plain-L 事实，结果与无 facts 旧路一致。"""
    source = _write_page(tmp_path)
    pageset, images = page.locate([str(source)], 3)
    ctx = _Ctx(tmp_path / "out", [source], input_class=5)
    ctx.pageset, ctx.images = pageset, images
    seen: list[tuple[bool, object]] = []
    real = read_printed_chain

    def spy(ps, imgs, video_scale=False, facts=None):
        seen.append((video_scale, facts))
        return real(ps, imgs, video_scale=video_scale, facts=facts)

    monkeypatch.setattr(stage_locate, "read_printed_chain", spy)
    stage_locate._printed_chain(ctx)

    assert seen and seen[0][0] is True and seen[0][1] is not None
    fresh = read_printed_chain(pageset, images, video_scale=True)
    assert ctx.printed_chain.report() == fresh.report()


def test_printed_chain_without_facts_falls_back(tmp_path, monkeypatch) -> None:
    """plain-L 事实算不出时回落旧路：不传 facts、不崩、结果不变。"""
    source = _write_page(tmp_path)
    pageset, images = page.locate([str(source)], 3)
    ctx = _Ctx(tmp_path / "out", [source])
    ctx.pageset, ctx.images = pageset, images
    seen: list[object] = []
    real = read_printed_chain

    def spy(ps, imgs, video_scale=False, facts=None):
        seen.append(facts)
        return real(ps, imgs, video_scale=video_scale)

    def boom(image):
        raise RuntimeError("page_region 失败")

    monkeypatch.setattr(stage_locate, "read_printed_chain", spy)
    monkeypatch.setattr(stage_locate, "page_region", boom)
    stage_locate._printed_chain(ctx)

    assert seen == [None]
    assert ctx.printed_chain.report() == read_printed_chain(pageset, images).report()
