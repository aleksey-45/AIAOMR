"""pre-locate 画像与机械操作（I3）：`score/preprofile.py` + `cli/preprocess.py`。

口径：干净页必须严格 no-op（不改像素、不改路径、不发事件、不写文件）；倾斜页 deskew 后
locate 要能切出系统；低分辨率页只要求画像判 MP<1.6 并触发 `normalize.lowres`（升采样到
1.6MP）——20% 下采样已把五条谱线糊掉，up-sample 恢复不了，locate 仍 0 是已知信息损失
（实测边界：≥3.1MP 可定位、≤2.2MP 不可）。
"""

from __future__ import annotations

from pathlib import Path

import numpy as np
from PIL import Image

from aiaomr.score.locate.page import locate
from aiaomr.score.preprofile import (
    LOWRES_TARGET_MP,
    OP_DESKEW,
    OP_LOWRES,
    PREPROCESS_VERSION,
    apply_plan,
    measure_preprofile,
    plan_preprocess,
)
from tests.fixtures.fakes import make_ctx
from tests.fixtures.pages import one_system_page

ROOT_PAGES = Path(__file__).resolve().parents[2]
DEGRADED = ROOT_PAGES / "out" / "tmp" / "degraded" / "input_1"


def _page(width: int = 2400, height: int = 1600, systems: int = 1) -> Image.Image:
    bars = tuple(int(width * ratio) for ratio in (0.20, 0.50, 0.80))
    arr, _bands = one_system_page(width=width, height=height, deg=12,
                                  tab_spacing=18, bars=bars)
    return Image.fromarray(arr).convert("RGB")


def _save(tmp_path, image: Image.Image, name: str = "page.png"):
    path = tmp_path / name
    image.save(path)
    return path


def _ctx(tmp_path, pages: list[str], *, resume: bool = False):
    return make_ctx(
        pages=list(pages), out_dir=tmp_path, sha="sha-test", preprofile=None,
        args={"resume": resume, "until": None},
    )


# --- 画像 -------------------------------------------------------------------


def test_tilt_estimate_is_signed_and_accurate() -> None:
    image = _page(width=2600, height=1200, systems=2)
    tilted = image.rotate(2.5, resample=Image.BICUBIC, expand=True, fillcolor="white")

    profile = measure_preprofile([tilted])

    assert abs(profile.pages[0].skew_deg - 2.5) <= 0.10


# --- 计划与变换 --------------------------------------------------------------


def test_clean_page_plan_is_empty_and_pixels_unchanged() -> None:
    image = _page()
    profile = measure_preprofile([image])

    ops = plan_preprocess(profile)
    transformed = apply_plan([image], ops)

    assert ops == ()
    assert np.array_equal(np.asarray(transformed[0]), np.asarray(image))


# --- cli 阶段 ----------------------------------------------------------------


def test_stage_preprocess_is_noop_on_clean_page(tmp_path) -> None:
    from aiaomr.cli.preprocess import stage_preprocess

    clean = _save(tmp_path, _page(), "clean.png")
    ctx = _ctx(tmp_path, [str(clean)])

    stage_preprocess(ctx)

    assert ctx.pages == [str(clean)]
    assert ctx.reporter.events == []
    assert not (tmp_path / "preprocess").exists()
    assert not (tmp_path / "preprocess.json").exists()


def test_stage_preprocess_applies_deskew_and_saves_processed_page(tmp_path) -> None:
    from aiaomr.cli.preprocess import stage_preprocess

    tilted = _page(width=2600, height=1200).rotate(
        2.5, resample=Image.BICUBIC, expand=True, fillcolor="white")
    source = _save(tmp_path, tilted, "tilted.png")
    ctx = _ctx(tmp_path, [str(source)])

    stage_preprocess(ctx)

    assert ctx.pages != [str(source)]
    processed = __import__("pathlib").Path(ctx.pages[0])
    assert processed.exists() and processed.parent.name == "preprocess"
    events = [event for event in ctx.reporter.events if event[1] == "preprocess.applied"]
    assert len(events) == 1
    assert events[0][2]["ops"] == [OP_DESKEW]
    manifest = (tmp_path / "preprocess.json").read_text(encoding="utf-8")
    assert PREPROCESS_VERSION in manifest
    systems = [system for page in locate([str(processed)], 3)[0].pages
               for system in page.systems]
    assert systems, "deskew 后 synthetic 页应能定位出系统"


def test_stage_preprocess_applies_lowres_interface_gate(tmp_path) -> None:
    from aiaomr.cli.preprocess import stage_preprocess

    source = _save(tmp_path, _page(width=1200, height=900, systems=1), "low.png")
    ctx = _ctx(tmp_path, [str(source)])

    stage_preprocess(ctx)

    processed = Path(ctx.pages[0])
    assert processed.exists()
    with Image.open(processed) as image:
        assert image.size[0] * image.size[1] / 1e6 >= LOWRES_TARGET_MP - 1e-6
    ops = [event[2]["ops"][0] for event in ctx.reporter.events
           if event[1] == "preprocess.applied"]
    assert ops == [OP_LOWRES]


def test_stage_preprocess_skips_when_resume_has_pageset(tmp_path) -> None:
    from aiaomr.cli.preprocess import stage_preprocess

    source = _save(tmp_path, _page(), "clean.png")
    (tmp_path / "pageset.json").write_text("{}", encoding="utf-8")
    ctx = _ctx(tmp_path, [str(source)], resume=True)

    stage_preprocess(ctx)

    assert ctx.pages == [str(source)]
    assert ctx.reporter.events == []


# --- 真实退化集（慢；产物在 out/tmp/degraded，缺失则跳过） --------------------


# --- T12：cli 读图也走 PNG 快解（像素与 PIL 路径一致） -----------------------


