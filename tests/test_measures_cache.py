"""P0 回归：measures 缓存必须原子写，损坏/半截缓存只能当 cache miss（AGENTS 红线）。"""

from __future__ import annotations

import json
from pathlib import Path

from tests.test_cli import make_page, read_events, run_cli, write_fixtures


def _measure_cache(out_dir: Path) -> Path:
    return sorted((out_dir / "measures").glob("*.json"))[0]


def test_corrupt_measure_cache_is_recomputed_on_resume(tmp_path: Path) -> None:
    """半截 JSON 不能让 `--resume` 崩；应当当 miss 重读并写回合法缓存。"""
    page = make_page(tmp_path)
    out_dir = tmp_path / "out"
    write_fixtures(out_dir)
    cold_code, _ = run_cli(tmp_path, page)
    assert cold_code == 0
    cache = _measure_cache(out_dir)
    cache.write_text('{"callId": "01s01p01", "reads": [', encoding="utf-8")

    code, _ = run_cli(tmp_path, page, "--resume")
    assert code == 0
    assert json.loads(cache.read_text(encoding="utf-8"))["callId"] == "01s01p01"
    events = read_events(out_dir)
    assert any(event["event"] == "read.done" for event in events)


def test_measure_cache_write_goes_through_atomic_helper(tmp_path: Path, monkeypatch) -> None:
    """每条小节结果都必须走 `write_json`（临时文件 + rename），而不是裸 write_text。"""
    page = make_page(tmp_path)
    out_dir = tmp_path / "out"
    write_fixtures(out_dir)
    from aiaomr.cli import stage_read

    written: list[Path] = []
    real_write = stage_read.write_json

    def spy(path: Path, payload) -> None:
        written.append(Path(path))
        real_write(path, payload)

    monkeypatch.setattr(stage_read, "write_json", spy)
    code, _ = run_cli(tmp_path, page)
    assert code == 0
    assert [path.name for path in written] == ["01s01p01.json", "01s01p02.json"]
    assert not list((out_dir / "measures").glob("*.tmp"))
