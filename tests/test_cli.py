"""命令行的测试（规格 §2.10、§7.1、§10；计划任务 13 的四个用例）。全部走离线回放。"""

from __future__ import annotations

import json
from pathlib import Path

import numpy as np
import pytest
from PIL import Image

from aiaomr.cli import main
from tests.fixtures.pages import one_system_page


def make_page(tmp_path: Path) -> Path:
    arr, _bands = one_system_page(width=1600, height=420, deg=12, bars=(60, 500, 940))
    path = tmp_path / "page.png"
    Image.fromarray(arr).convert("RGB").save(path)
    return path


def read_content(measures: int = 1, start: int = 1) -> dict:
    payload = []
    for index in range(start, start + measures):
        beats = [
            {"duration": "quarter", "dots": 0, "rest": False,
             "notes": [{"string": 1, "fret": 3, "pitch": 46, "digit": "3"}]}
            for _ in range(4)
        ]
        payload.append({"index": index, "beats": beats})
    return {"measures": payload}


def write_fixtures(out_dir: Path, title: str = "测试曲") -> None:
    calls = out_dir / "calls"
    calls.mkdir(parents=True, exist_ok=True)
    skeleton = {
        "timeSignature": {"beats": 4, "beatType": 4},
        "keySignature": "CMajor",
        "tempo": 96,
        "tuning": [28, 33, 38, 43],
        "stringCount": 4,
        "title": title,
        "artist": "测试作者",
    }
    (calls / "skeleton.resp.json").write_text(
        json.dumps({"content": json.dumps(skeleton, ensure_ascii=False), "usage": {}, "raw": {}},
                   ensure_ascii=False),
        encoding="utf-8",
    )
    # 2026-10-23 起默认 1 小节/裁片（crop.max_measures_per_call=1），所以 2 个小节
    # 会拆成 01s01p01 / 01s01p02 两次调用，每个回放各自一小节的读数。
    for part, index in ((1, 1), (2, 2)):
        (calls / f"01s01p{part:02d}.resp.json").write_text(
            json.dumps({"content": json.dumps(read_content(1, start=index)), "usage": {}, "raw": {}},
                       ensure_ascii=False),
            encoding="utf-8",
        )


def run_cli(tmp_path: Path, page: Path, *extra: str, song: str = "测试曲"):
    out_dir = tmp_path / "out"
    code = main(["run", "--input", str(page), "--provider", "stub", "--out", str(out_dir),
                 "--format", "ndjson", "--song", song, *extra])
    return code, out_dir


def read_events(out_dir: Path) -> list[dict]:
    return [json.loads(line) for line in (out_dir / "events.ndjson").read_text(
        encoding="utf-8").splitlines() if line.strip()]


def test_full_run_writes_gp5_and_valid_events(tmp_path: Path) -> None:
    page = make_page(tmp_path)
    out_dir = tmp_path / "out"
    write_fixtures(out_dir)

    code, out_dir = run_cli(tmp_path, page)

    assert code == 0
    events = read_events(out_dir)
    assert [event["seq"] for event in events] == list(range(1, len(events) + 1))
    finished = [event for event in events if event["event"] == "run.finished"]
    assert len(finished) == 1 and finished[0]["data"]["status"] == "ok"
    assert (out_dir / "测试曲.gp5").exists()
    assert (out_dir / "ir.json").exists()
    payload = json.loads((out_dir / "ir.json").read_text(encoding="utf-8"))
    assert payload["score"]["measureCount"] == 2


def test_resume_does_not_repeat_paid_calls(tmp_path: Path) -> None:
    page = make_page(tmp_path)
    out_dir = tmp_path / "out"
    write_fixtures(out_dir)

    assert run_cli(tmp_path, page)[0] == 0
    code, out_dir = run_cli(tmp_path, page, "--resume")

    assert code == 0
    events = read_events(out_dir)
    read_done = [event for event in events if event["event"] == "read.done"][-1]
    assert read_done["data"]["calls"] == 0
    assert read_done["data"]["cached"] >= 1


def test_write_validation_failure_blocks_with_exit_2(tmp_path: Path) -> None:
    page = make_page(tmp_path)
    out_dir = tmp_path / "out"
    write_fixtures(out_dir, title="吉他🎸")  # cp936 编不进去，写出前校验必须拒绝

    code, out_dir = run_cli(tmp_path, page)

    assert code == 2
    events = read_events(out_dir)
    block = [event for event in events if event["event"] == "block"][-1]
    assert block["data"]["code"] == "E_BUILD_VALIDATE"
    finished = [event for event in events if event["event"] == "run.finished"][-1]
    assert finished["data"]["status"] == "blocked" and finished["data"]["exitCode"] == 2
    assert not (out_dir / "测试曲.gp5").exists()
    # 之前的中间产物必须保留
    assert (out_dir / "pageset.json").exists()
    assert (out_dir / "skeleton.json").exists()


def test_interrupt_returns_130(tmp_path: Path, monkeypatch: pytest.MonkeyPatch) -> None:
    page = make_page(tmp_path)
    out_dir = tmp_path / "out"
    write_fixtures(out_dir)
    monkeypatch.setenv("AIAOMR_TEST_STUB_INTERRUPT_AFTER", "1")

    code, out_dir = run_cli(tmp_path, page)

    assert code == 130
    events = read_events(out_dir)
    finished = [event for event in events if event["event"] == "run.finished"][-1]
    assert finished["data"]["status"] == "interrupted"


def test_until_stage_stops_early(tmp_path: Path) -> None:
    page = make_page(tmp_path)
    out_dir = tmp_path / "out"
    write_fixtures(out_dir)

    code, out_dir = run_cli(tmp_path, page, "--until", "locate")

    assert code == 0
    events = read_events(out_dir)
    finished = [event for event in events if event["event"] == "run.finished"][-1]
    assert finished["data"]["status"] == "stopped"
    assert not (out_dir / "测试曲.gp5").exists()


def test_budget_measure_count_expands_multirest() -> None:
    """预算分母按 V-09 用 IR 小节数：显示小节 + 多小节休止展开后的条数。"""
    from types import SimpleNamespace

    from aiaomr.cli import _budget_measure_count

    tasks = [SimpleNamespace(measures=[1, 2]), SimpleNamespace(measures=[3])]
    skeleton = SimpleNamespace(
        multiRest=[SimpleNamespace(count=5), SimpleNamespace(count=2)]
    )

    # 3 个显示小节 + (5-1)+(2-1) 个展开出来的小节 = 3 + 5 + 2 = 10？不对：
    # 多小节休止的显示小节本身被 skip 出 tasks，所以要补回整段条数 5+2。
    assert _budget_measure_count(tasks, skeleton) == 3 + 5 + 2

def test_verify_runs_a8_when_glyph_facts_disagree(tmp_path: Path, monkeypatch) -> None:
    """CLI 接线 smoke：字形事实与模型 digit 不一致时，judgements.json 里出现 A8。

    字形链本身由 	ests/score/tab/test_read_facts.py 用合成裁片覆盖；这里只验
    "CLI 把 facts 交给 verify"这一段接线。
    """
    import aiaomr.score.tab.read as tab_read
    from aiaomr.score.tab.read import TabFacts
    from aiaomr.score.verify.digit_check import GlyphFact

    def fake_read_tab_facts(tasks, systems, images, reads):
        return TabFacts(
            blocks_by_measure={},
            labels_by_measure={},
            facts=[GlyphFact(measure=1, note_index=0, model_digit="3", geom_label="6",
                             score=0.99, margin=0.3, block_glyphs=1)],
            counts=[],
            samples=[],
            classes={"6": 3},
            removed=0,
            abstained_blocks=0,
        )

    monkeypatch.setattr(tab_read, "read_tab_facts", fake_read_tab_facts)
    page = make_page(tmp_path)
    out_dir = tmp_path / "out"
    write_fixtures(out_dir)

    code, out_dir = run_cli(tmp_path, page)

    assert code == 0
    alarms = json.loads((out_dir / "judgements.json").read_text(encoding="utf-8"))["alarms"]
    a8 = [alarm for alarm in alarms if alarm["rule"] == "A8"]
    assert len(a8) == 1
    assert a8[0]["claimed"] == "3" and a8[0]["expected"] == "6"


def test_rhythm_second_opinion_skips_and_caches(tmp_path: Path, monkeypatch) -> None:
    """A1 失败时 CLI 会跑几何第二意见；合成页上没有符头 → 记为跳过、读数不动、报警照报。"""
    page = make_page(tmp_path)
    out_dir = tmp_path / "out"
    write_fixtures(out_dir)
    bad = read_content(1)
    for beat in bad["measures"][0]["beats"]:
        beat["dots"] = 1  # 4 个附点四分 = 48，超过 4/4 的 32，触发 A1
    (out_dir / "calls" / "01s01p01.resp.json").write_text(
        json.dumps({"content": json.dumps(bad), "usage": {}, "raw": {}}, ensure_ascii=False),
        encoding="utf-8",
    )

    code, out_dir = run_cli(tmp_path, page)

    assert code == 0
    judgements = json.loads((out_dir / "judgements.json").read_text(encoding="utf-8"))
    info = judgements["rhythmSecondOpinion"]
    assert info["suspects"] == [1]
    assert info["adopted"] == []
    assert info["skipped"][0]["reason"] == "geometry_not_confident"
    a1 = [alarm["measure"] for alarm in judgements["alarms"] if alarm["rule"] == "A1"]
    assert a1 == [1]

    # 几何读数缓存：第一次跑完落盘；第二次 --resume 命中缓存，不再跑几何 CV
    cache_path = out_dir / "rhythm-geometry.json"
    cache = json.loads(cache_path.read_text(encoding="utf-8"))
    assert cache["inputSha256"] and "1" in cache["measures"]

    import aiaomr.score.rhythm_second_opinion as second_opinion

    def boom(arr, system, time_signatures):
        raise AssertionError("缓存命中时不该再跑几何读数")

    monkeypatch.setattr(second_opinion, "read_system_rhythm", boom)
    code, out_dir = run_cli(tmp_path, page, "--resume")
    assert code == 0
    cached_info = json.loads(
        (out_dir / "judgements.json").read_text(encoding="utf-8"))["rhythmSecondOpinion"]
    assert cached_info["cached"] == 1
    assert cached_info["adopted"] == []


def test_choose_read_mode_routing() -> None:
    """读数模式：class≠3 或几何可疑比例 >50% → 整首模型；0 可疑 → 几何；其余混合。"""
    from aiaomr.cli.stage_read import (
        READ_MODE_GEOMETRY, READ_MODE_HYBRID, READ_MODE_MODEL, choose_read_mode)

    assert choose_read_mode(1, 0, 80) == READ_MODE_MODEL
    assert choose_read_mode(3, 73, 78) == READ_MODE_MODEL
    assert choose_read_mode(3, 0, 78) == READ_MODE_GEOMETRY
    assert choose_read_mode(3, 34, 162) == READ_MODE_HYBRID
