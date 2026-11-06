"""非 TAB 报警（A1/A4b）盲读复读：候选、采纳判据、CLI 编排、缓存与预算闸。"""

from __future__ import annotations

import json
from decimal import Decimal
from pathlib import Path
from types import SimpleNamespace

import pytest
from PIL import Image

from aiaomr.cli import main
from aiaomr.cli.budget import CostGuard
from aiaomr.cli.control import Blocked
from aiaomr.kernel.contracts import MeasureRead, MeasureResult, MeasureTask, Crop, MeasureBox
from aiaomr.kernel.ir import Beat, Digit, Evidence, Note
from aiaomr.providers.deepseek_flash.client import StubClient
from aiaomr.score.tab.read import TabFacts
from aiaomr.score.verify.invariants import Alarm
from aiaomr.score.verify.reread_candidates import candidate_alarms, judge_candidate
from tests.fixtures.pages import one_system_page

EVIDENCE = Evidence(system=1, crop=[0, 0, 10, 10], call="c1")


def _note(digit: bool = True) -> Note:
    return Note(
        string=2, fret=3, tie=False, tieFromPrevious=False,
        digit=Digit(value="3", glyphs=1, bound=True) if digit else None,
        techniques=[], pitch=36,
    )


def _read(index: int, durations: list[str], *, digit: bool = True) -> MeasureRead:
    return MeasureRead(index=index, beats=[
        Beat(duration=duration, dots=0, rest=False, notes=[_note(digit)],
             prov="read", evidence=EVIDENCE)
        for duration in durations
    ])


def _entry(measure: int, rules: list[str], claimed=48, expected=32) -> dict:
    return {
        "measure": measure,
        "rules": rules,
        "alarms": [{"rule": rule, "measure": measure, "claimed": claimed, "expected": expected}
                   for rule in rules],
        "expectedBlockCount": None,
    }


def _tab(blocks: dict[int, list[dict]]) -> TabFacts:
    return TabFacts(
        blocks_by_measure=blocks,
        labels_by_measure={index: [None] * len(items) for index, items in blocks.items()},
        facts=[], counts=[], samples=[], classes={}, removed=0, abstained_blocks=0,
    )


def test_candidates_only_take_a1_and_a4b() -> None:
    reads = [_read(1, ["quarter"]), _read(2, ["quarter"], digit=False)]
    alarms = [
        Alarm("A1", 1, 48, 32),
        Alarm("A4b", 2, "notehead", "digit or tieFromPrevious"),
        Alarm("A2", 1, 40, 46),
    ]

    candidates = candidate_alarms(alarms, reads, _tab({1: [{}, {}]}))

    assert [candidate["measure"] for candidate in candidates] == [1, 2]
    assert candidates[0]["rules"] == ["A1"]
    assert candidates[0]["expectedBlockCount"] == 2
    assert candidates[1]["rules"] == ["A4b"]
    assert candidates[1]["expectedBlockCount"] == 0


def test_candidates_merge_rules_on_the_same_measure() -> None:
    candidates = candidate_alarms(
        [Alarm("A4b", 1, "notehead", "digit"), Alarm("A1", 1, 48, 32)],
        [_read(1, ["quarter"], digit=False)],
        None,
    )

    assert len(candidates) == 1
    assert candidates[0]["rules"] == ["A4b", "A1"]
    assert candidates[0]["expectedBlockCount"] is None


def test_judge_adopts_a1_when_sum_matches_expected() -> None:
    decision = judge_candidate(
        _read(1, ["quarter"] * 4), _read(1, ["quarter"] * 4), _entry(1, ["A1"]))

    assert decision["adopted"] is True
    assert decision["reason"] is None


def test_judge_rejects_a1_when_reread_sum_still_wrong() -> None:
    decision = judge_candidate(
        _read(1, ["quarter"] * 4),
        _read(1, ["quarter", "quarter", "quarter", "eighth"]),
        _entry(1, ["A1"]),
    )

    assert decision["adopted"] is False
    assert decision["reason"] == "a1_sum_mismatch"


def test_judge_rejects_reread_that_changes_note_count() -> None:
    decision = judge_candidate(
        _read(1, ["quarter"] * 4), _read(1, ["half", "half"]), _entry(1, ["A1"]))

    assert decision["adopted"] is False
    assert decision["reason"] == "note_count_mismatch"


def test_judge_rejects_unreadable_reread() -> None:
    decision = judge_candidate(
        _read(1, ["quarter"]), MeasureRead(index=1, beats=[], unreadable=True),
        _entry(1, ["A1"]),
    )

    assert decision["adopted"] is False
    assert decision["reason"] == "unreadable"


def test_judge_adopts_a4b_when_every_head_has_digit() -> None:
    decision = judge_candidate(
        _read(1, ["quarter"], digit=False), _read(1, ["quarter"], digit=True),
        _entry(1, ["A4b"], claimed="notehead", expected="digit or tieFromPrevious"),
    )

    assert decision["adopted"] is True


def test_judge_rejects_a4b_when_head_still_unbound() -> None:
    decision = judge_candidate(
        _read(1, ["quarter"], digit=False), _read(1, ["quarter"], digit=False),
        _entry(1, ["A4b"], claimed="notehead", expected="digit or tieFromPrevious"),
    )

    assert decision["adopted"] is False
    assert decision["reason"] == "a4b_unbound_head"


def _make_page(tmp_path: Path) -> Path:
    arr, _bands = one_system_page(width=1600, height=420, deg=12, bars=(60, 500, 940))
    path = tmp_path / "page.png"
    Image.fromarray(arr).convert("RGB").save(path)
    return path


def _content(durations: list[str], *, dots: int = 0, digits: bool = True,
             index: int = 1) -> dict:
    beats = []
    for duration in durations:
        note = {"string": 1, "fret": 3, "pitch": 46}
        if digits:
            note["digit"] = "3"
        beats.append({"duration": duration, "dots": dots, "rest": False, "notes": [note]})
    return {"measures": [{"index": index, "beats": beats}]}


def _write_fixtures(out_dir: Path, first: dict, second: dict | None = None) -> None:
    calls = out_dir / "calls"
    calls.mkdir(parents=True, exist_ok=True)
    skeleton = {
        "timeSignature": {"beats": 4, "beatType": 4},
        "keySignature": "CMajor",
        "tempo": 96,
        "tuning": [28, 33, 38, 43],
        "stringCount": 4,
        "title": "复读曲",
        "artist": "测试作者",
    }
    payloads = {
        "skeleton": skeleton,
        "01s01p01": first,
        "01s01p02": second or _content(["quarter"] * 4, index=2),
    }
    for call_id, payload in payloads.items():
        (calls / f"{call_id}.resp.json").write_text(
            json.dumps({"content": json.dumps(payload, ensure_ascii=False), "usage": {}, "raw": {}},
                       ensure_ascii=False),
            encoding="utf-8",
        )


def _write_replay(out_dir: Path, call_id: str, content: dict) -> None:
    (out_dir / "calls" / f"{call_id}.resp.json").write_text(
        json.dumps({"content": json.dumps(content, ensure_ascii=False), "usage": {}, "raw": {}},
                   ensure_ascii=False),
        encoding="utf-8",
    )


def _run(tmp_path: Path, page: Path, *extra: str) -> tuple[int, Path]:
    out_dir = tmp_path / "out"
    code = main(["run", "--input", str(page), "--provider", "stub", "--out", str(out_dir),
                 "--format", "ndjson", "--song", "复读曲", *extra])
    return code, out_dir


def _judgements(out_dir: Path) -> dict:
    return json.loads((out_dir / "judgements.json").read_text(encoding="utf-8"))


def _capture_requests(monkeypatch) -> list:
    captured: list = []
    original = StubClient.read

    def spy(self, request):
        captured.append(request)
        return original(self, request)

    monkeypatch.setattr(StubClient, "read", spy)
    return captured


def test_cli_a1_reread_adopts_and_clears_alarm(tmp_path: Path, monkeypatch) -> None:
    page = _make_page(tmp_path)
    out_dir = tmp_path / "out"
    bad = _content(["quarter"] * 4, dots=1)  # 4 个附点四分 = 48，4/4 应为 32
    _write_fixtures(out_dir, bad)
    _write_replay(out_dir, "reread-alarm-01s01p01-m1", _content(["quarter"] * 4))
    captured = _capture_requests(monkeypatch)

    code, out_dir = _run(tmp_path, page)

    assert code == 0
    info = _judgements(out_dir)["alarmReread"]
    assert info["candidates"] == 1 and info["adopted"] == 1 and info["rejected"] == 0
    assert info["calls"] == 1 and info["cached"] == 0
    assert info["accepted"][0]["measure"] == 1
    alarms = _judgements(out_dir)["alarms"]
    assert [alarm for alarm in alarms if alarm["rule"] == "A1"] == []
    ir = json.loads((out_dir / "ir.json").read_text(encoding="utf-8"))
    first_beats = ir["measures"][0]["beats"]
    assert {beat["duration"] for beat in first_beats} == {"quarter"}
    assert all(beat["dots"] == 0 for beat in first_beats)
    events = [json.loads(line) for line in (out_dir / "events.ndjson").read_text(
        encoding="utf-8").splitlines() if line.strip()]
    started = [event for event in events
               if event["event"] == "reread.started" and event["data"]["alarmId"] == "A1:1"]
    finished = [event for event in events
                if event["event"] == "reread.finished" and event["data"]["alarmId"] == "A1:1"]
    assert started and finished and finished[0]["data"]["changed"] is True

    request = next(item for item in captured if item.call_id.startswith("reread-alarm"))
    suffix = request.prompt_suffix
    assert '"notes"' not in suffix and '"measures"' not in suffix
    assert "盲读复读报警 A1" in suffix and "claimed=48" in suffix and "expected=32" in suffix
    assert suffix.rstrip().endswith("expected=32")


def test_cli_a1_reread_rejects_inconsistent_reading(tmp_path: Path) -> None:
    page = _make_page(tmp_path)
    out_dir = tmp_path / "out"
    _write_fixtures(out_dir, _content(["quarter"] * 4, dots=1))
    _write_replay(out_dir, "reread-alarm-01s01p01-m1", _content(["quarter"] * 4, dots=1))

    code, out_dir = _run(tmp_path, page)

    assert code == 0
    info = _judgements(out_dir)["alarmReread"]
    assert info["candidates"] == 1 and info["adopted"] == 0 and info["rejected"] == 1
    assert info["accepted"] == []
    assert info["skipped"][0]["reason"] == "a1_sum_mismatch"
    a1 = [alarm for alarm in _judgements(out_dir)["alarms"] if alarm["rule"] == "A1"]
    assert [alarm["measure"] for alarm in a1] == [1]
    ir = json.loads((out_dir / "ir.json").read_text(encoding="utf-8"))
    assert all(beat["dots"] == 1 for beat in ir["measures"][0]["beats"])


def test_cli_a4b_reread_adopts(tmp_path: Path) -> None:
    page = _make_page(tmp_path)
    out_dir = tmp_path / "out"
    _write_fixtures(out_dir, _content(["quarter"] * 4, digits=False))
    _write_replay(out_dir, "reread-alarm-01s01p01-m1", _content(["quarter"] * 4))

    code, out_dir = _run(tmp_path, page)

    assert code == 0
    info = _judgements(out_dir)["alarmReread"]
    assert info["candidates"] == 1 and info["adopted"] == 1 and info["calls"] == 1
    assert info["accepted"][0]["rules"] == ["A4b"]
    assert [alarm for alarm in _judgements(out_dir)["alarms"] if alarm["rule"] == "A4b"] == []


def test_cli_resume_reuses_paid_reread(tmp_path: Path, monkeypatch) -> None:
    page = _make_page(tmp_path)
    out_dir = tmp_path / "out"
    _write_fixtures(out_dir, _content(["quarter"] * 4, dots=1))
    _write_replay(out_dir, "reread-alarm-01s01p01-m1", _content(["quarter"] * 4))
    captured = _capture_requests(monkeypatch)
    assert _run(tmp_path, page)[0] == 0
    assert any(item.call_id.startswith("reread-alarm") for item in captured)

    captured.clear()
    code, out_dir = _run(tmp_path, page, "--resume")

    assert code == 0
    assert not any(item.call_id.startswith("reread-alarm") for item in captured)
    info = _judgements(out_dir)["alarmReread"]
    assert info["cached"] == 1 and info["calls"] == 0 and info["adopted"] == 1


class _SpendingProvider:
    """只有 cost_cny、没有真实调用的 provider：单次费用高到必撞预算闸。"""

    def cost_cny(self, usage) -> Decimal:
        return Decimal("9.9999")


class _Reporter:
    def __init__(self) -> None:
        self.events: list[tuple[str, str, dict]] = []

    def emit(self, stage_name: str, event_name: str, **data) -> None:
        self.events.append((stage_name, event_name, data))


def _budget_ctx(tmp_path: Path, monkeypatch) -> SimpleNamespace:
    crop = Crop(path=str(tmp_path / "crop.png"), box=[0.0, 0.0, 80.0, 40.0],
                kind="system", px=3200, deg=17.0, has_clef=True)
    task = MeasureTask(
        system=1,
        measures=[MeasureBox(index=1, printed=None, x0=0.0, x1=80.0, width=80.0)],
        crop=crop, hints={"stringCount": 4, "tuning": [28, 33, 38, 43]},
        callId="01s01p01",
    )
    reread = _read(1, ["quarter"] * 4)

    def fake_read_systems(tasks, provider, cfg, emit=None, multirest=None):
        return [MeasureResult(callId=task.callId, reads=[reread],
                              usage={"completion_tokens": 1}) for task in tasks]

    monkeypatch.setattr("aiaomr.cli.reread.read_systems", fake_read_systems)
    return SimpleNamespace(
        out_dir=tmp_path, args=SimpleNamespace(resume=False), cfg=None,
        provider=_SpendingProvider(), reporter=_Reporter(),
        guard=CostGuard(Decimal("0.0001")), reads=[_read(1, ["quarter"] * 4)],
        tasks=[task], tab=None, pageset=None, crop_images={}, skeleton=None,
    )


def test_alarm_reread_charges_single_call_budget(tmp_path: Path, monkeypatch) -> None:
    from aiaomr.cli.reread import reread_alarms

    ctx = _budget_ctx(tmp_path, monkeypatch)

    with pytest.raises(Blocked) as blocked:
        reread_alarms(ctx, None, [Alarm("A1", 1, 48, 32)])

    assert blocked.value.exit_code == 3
    blocks = [event for event in ctx.reporter.events if event[1] == "block"]
    assert blocks and blocks[0][2]["code"] == "E_BUDGET_EXCEEDED"
    assert "单次复读成本 9.9999" in blocks[0][2]["message"]
