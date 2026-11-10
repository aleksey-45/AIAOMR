"""T18b：普通重跑按幂等键命中（spec §2.10/§7.1.4「直接重跑同名命令 = --resume」）。

口径：
- 第二次**不带** `--resume` 重跑：pageset / skeleton / 画像 / 号链全部按幂等键命中，
  不再跑 locate/skeleton 的 CV，也不再重新解码 preprocess；
- `--force locate` / `--force skeleton` 仍强制重算；
- 输入 sha 变、preprocess 结果变、缓存损坏/旧格式都必须 miss 且不崩。
"""

from __future__ import annotations

import json
from pathlib import Path
from types import SimpleNamespace

from PIL import Image

from aiaomr.cli import preprocess as cli_preprocess
from aiaomr.cli import stage_locate
from aiaomr.cli import stage_skeleton
from tests.fixtures.fakes import make_ctx, write_page
from tests.fixtures.ir import skeleton
from tests.fixtures.pages import one_system_page


def _ctx(out_dir, sources, *, force: list[str] | None = None) -> SimpleNamespace:
    """按 CLI 顺序跑 input → preprocess → locate → skeleton 所需的最小上下文。"""
    ctx = make_ctx(
        out_dir=Path(out_dir),
        pages=[str(sources[0])],
        args={"input": str(sources[0]), "until": "skeleton", "force": list(force or [])},
    )
    ctx.out_dir.mkdir(parents=True, exist_ok=True)
    return ctx


def _fake_skeleton_read(monkeypatch, calls: dict[str, int]) -> None:
    """skeleton 冷跑不真调模型：返回固定骨架并计数（命中缓存时计数不涨）。"""

    def fake(ctx, usage):
        calls["skeleton"] += 1
        return skeleton(), {"cached": "no"}, SimpleNamespace(page_regions={})

    monkeypatch.setattr(stage_skeleton, "_read_all", fake)


def _count_cv(monkeypatch, calls: dict[str, int]) -> None:
    """locate 的 CV、画像、号链、preprocess 解码分别计数。"""
    real_locate = stage_locate.locate_pages
    real_measure = stage_locate.PageProfile.measure
    real_chain = stage_locate.read_printed_chain
    real_load = cli_preprocess.load_page_image

    def counting_locate(*args, **kwargs):
        calls["locate"] += 1
        return real_locate(*args, **kwargs)

    def counting_measure(cls, *args, **kwargs):
        calls["measure"] += 1
        return real_measure.__func__(cls, *args, **kwargs)

    def counting_chain(*args, **kwargs):
        calls["chain"] += 1
        return real_chain(*args, **kwargs)

    def counting_load(path):
        calls["decode"] += 1
        return real_load(path)

    monkeypatch.setattr(stage_locate, "locate_pages", counting_locate)
    monkeypatch.setattr(stage_locate.PageProfile, "measure", classmethod(counting_measure))
    monkeypatch.setattr(stage_locate, "read_printed_chain", counting_chain)
    monkeypatch.setattr(cli_preprocess, "load_page_image", counting_load)


def _run(ctx) -> None:
    """按 CLI 阶段顺序跑一遍（到 skeleton 为止）。"""
    stage_locate.stage_input(ctx)
    cli_preprocess.stage_preprocess(ctx)
    stage_locate.stage_locate(ctx)
    stage_skeleton.stage_skeleton(ctx)


def _reset(calls: dict[str, int]) -> None:
    for key in calls:
        calls[key] = 0


def test_plain_rerun_hits_pageset_and_skeleton(tmp_path, monkeypatch) -> None:
    """第二次不带 --resume：locate/skeleton/画像/号链/preprocess 解码全不重跑，产物逐字段等。"""
    source = write_page(tmp_path)
    out = tmp_path / "out"
    calls = {"decode": 0, "locate": 0, "measure": 0, "chain": 0, "skeleton": 0}
    _fake_skeleton_read(monkeypatch, calls)
    _count_cv(monkeypatch, calls)

    cold = _ctx(out, [source])
    _run(cold)
    assert cold.pageset is not None and cold.skeleton is not None
    assert cold.args.resume is False  # 第一次跑没有可用缓存
    cold_pageset = cold.pageset.model_dump()
    cold_skeleton = cold.skeleton.model_dump()

    _reset(calls)
    again = _ctx(out, [source])
    _run(again)

    assert again.args.resume is True  # 幂等命中后按 resume 语义复用已缓存阶段
    assert calls == {"decode": 0, "locate": 0, "measure": 0, "chain": 0, "skeleton": 0}
    assert again.pageset.model_dump() == cold_pageset
    assert again.skeleton.model_dump() == cold_skeleton


def test_cache_invalidates_when_input_changes(tmp_path, monkeypatch) -> None:
    """输入像素变了（inputSha256 变）：pageset/skeleton 必须 miss 并重算。"""
    source = write_page(tmp_path)
    out = tmp_path / "out"
    calls = {"decode": 0, "locate": 0, "measure": 0, "chain": 0, "skeleton": 0}
    _fake_skeleton_read(monkeypatch, calls)
    _count_cv(monkeypatch, calls)
    _run(_ctx(out, [source]))
    old_sha = (out / "input.json").read_text(encoding="utf-8")

    arr, _bands = one_system_page(width=1600, height=420, deg=12, bars=(80, 520, 980))
    Image.fromarray(arr).convert("RGB").save(source)
    _reset(calls)
    _run(_ctx(out, [source]))

    assert calls["locate"] == 1 and calls["skeleton"] == 1
    assert calls["decode"] == 1 and calls["measure"] == 1 and calls["chain"] == 1
    assert (out / "input.json").read_text(encoding="utf-8") != old_sha


def test_cache_invalidates_when_preprocess_changes(tmp_path, monkeypatch) -> None:
    """preprocess 结果变（manifest 的 ops/尺寸变）：pageset 与 skeleton 都必须 miss。"""
    source = write_page(tmp_path)
    out = tmp_path / "out"
    calls = {"decode": 0, "locate": 0, "measure": 0, "chain": 0, "skeleton": 0}
    _fake_skeleton_read(monkeypatch, calls)
    _count_cv(monkeypatch, calls)
    cold = _ctx(out, [source])
    _run(cold)

    (out / "preprocess.json").write_text(json.dumps({
        "version": "1", "inputSha256": cold.sha,
        "pages": [{"page": 0, "ops": ["normalize.deskew"], "angleDeg": 2.0,
                   "targetMp": None, "sizeBefore": [1600, 420], "sizeAfter": [1700, 500]}],
    }, ensure_ascii=False), encoding="utf-8")

    _reset(calls)
    _run(_ctx(out, [source]))

    assert calls["decode"] == 1  # 幂等键不新鲜 → preprocess 重新跑
    assert calls["locate"] == 1 and calls["skeleton"] == 1


def test_force_stage_recomputes(tmp_path, monkeypatch) -> None:
    """--force locate 只重算 locate；--force skeleton 只重算 skeleton（pageset 仍命中）。"""
    source = write_page(tmp_path)
    out = tmp_path / "out"
    calls = {"decode": 0, "locate": 0, "measure": 0, "chain": 0, "skeleton": 0}
    _fake_skeleton_read(monkeypatch, calls)
    _count_cv(monkeypatch, calls)
    _run(_ctx(out, [source]))

    _reset(calls)
    forced = _ctx(out, [source], force=["locate"])
    _run(forced)
    assert calls["decode"] == 1 and calls["locate"] == 1
    assert calls["measure"] == 1 and calls["chain"] == 1
    assert calls["skeleton"] == 0, "force locate 不该连带重算 skeleton（版面未变）"

    _reset(calls)
    forced = _ctx(out, [source], force=["skeleton"])
    _run(forced)
    assert calls == {"decode": 0, "locate": 0, "measure": 0, "chain": 0, "skeleton": 1}


def test_corrupt_or_legacy_cache_is_ignored(tmp_path, monkeypatch) -> None:
    """坏 JSON / 旧格式（无信封键）都当没缓存：重算、不崩。"""
    source = write_page(tmp_path)
    out = tmp_path / "out"
    calls = {"decode": 0, "locate": 0, "measure": 0, "chain": 0, "skeleton": 0}
    _fake_skeleton_read(monkeypatch, calls)
    _count_cv(monkeypatch, calls)
    _run(_ctx(out, [source]))

    # 坏 JSON
    (out / "pageset.json").write_text("{not json", encoding="utf-8")
    (out / "skeleton.json").write_text("{not json", encoding="utf-8")
    _reset(calls)
    _run(_ctx(out, [source]))
    assert calls["locate"] == 1 and calls["skeleton"] == 1

    # 旧格式：把信封键剥掉（等价于 T18b 之前写的 pageset.json）
    raw = json.loads((out / "pageset.json").read_text(encoding="utf-8"))
    legacy = {key: value for key, value in raw.items() if key != "_cache"}
    (out / "pageset.json").write_text(json.dumps(legacy), encoding="utf-8")
    raw = json.loads((out / "skeleton.json").read_text(encoding="utf-8"))
    legacy = {key: value for key, value in raw.items() if key != "_cache"}
    (out / "skeleton.json").write_text(json.dumps(legacy), encoding="utf-8")
    _reset(calls)
    _run(_ctx(out, [source]))
    assert calls["locate"] == 1 and calls["skeleton"] == 1
