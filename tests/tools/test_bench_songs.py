"""端到端基准工具（`tools/bench_songs.py`）的配置与真实跑分测试。

慢速标记：`-m "not slow"` 时只查配置表，不会真的跑流水线。
"""

from __future__ import annotations

import importlib.util
import json
import os
import sys
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[2]
TOOL = ROOT / "tools" / "bench_songs.py"


def _bench():
    spec = importlib.util.spec_from_file_location("bench_songs", TOOL)
    module = importlib.util.module_from_spec(spec)
    sys.modules[spec.name] = module
    try:
        spec.loader.exec_module(module)
    finally:
        sys.modules.pop(spec.name, None)
    return module


def test_song_table_is_complete_and_unique():
    bench = _bench()
    keys = [song["key"] for song in bench.SONGS]
    assert len(keys) == 4 and len(set(keys)) == 4
    assert {"night-dancer", "kletka", "rokunen", "old-man"} == set(keys)
    for song in bench.SONGS:
        assert song["truth"].endswith((".gp5", ".gp"))


def _missing_local_artifacts(bench) -> list[str]:
    """基准依赖本机 out/ 里的输入副本与历史 calls；fresh clone 上应当 skip 而不是 fail。"""
    missing = []
    for song in bench.SONGS:
        if not bench.resolve(song["input"]).exists():
            missing.append(f"{song['key']}: input")
        if not bench.resolve(song["truth"]).exists():
            missing.append(f"{song['key']}: truth")
        for raw in song["replay"] or []:
            if not bench.resolve(raw).is_dir():
                missing.append(f"{song['key']}: replay")
    return missing


@pytest.mark.skipif(
    not Path(os.environ.get("AIAOMR_BENCH_ROOT", r"E:\Bass Guitar\AIAOMR")).is_dir(),
    reason="外部语料根不存在（AIAOMR_BENCH_ROOT）",
)
def test_inputs_and_truths_resolve():
    bench = _bench()
    missing = _missing_local_artifacts(bench)
    if missing:
        pytest.skip("本机缺少基准产物：" + ", ".join(missing))
    assert missing == []


@pytest.mark.slow
def test_night_dancer_end_to_end(tmp_path: Path):
    """真跑一首（几何模式、0 模型调用）：退出码 0、有 gp5/metrics、墙钟 > 0。"""
    bench = _bench()
    missing = _missing_local_artifacts(bench)
    if missing:
        pytest.skip("本机缺少基准产物：" + ", ".join(missing))
    row = bench.run_song(bench.SONGS[0], tmp_path, timeout=600)
    assert row.get("skipped") is None
    assert row["exitCode"] == 0
    assert row["wallS"] > 0
    assert row["measures"] == 102
    assert row["gp5Bytes"] > 0
    results = tmp_path / "night-dancer" / "metrics.json"
    assert json.loads(results.read_text(encoding="utf-8"))["measures"] == 102
