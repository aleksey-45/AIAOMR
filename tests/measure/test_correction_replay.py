"""correction 离线回放接口（I1）：stub 查找规则、零计费、R1/R2/R3 fixture 与端到端。

fixture 放在 `tests/fixtures/replay-correction/correction/<case>/correction.resp.json`；
本文件同时验证"回放不产生费用"（stub 无 `cost_cny`，`CostGuard.charge` 若被调用即失败）。
"""

from __future__ import annotations

import json
from pathlib import Path

import pytest
from PIL import Image

from aiaomr.cli import main
from aiaomr.cli.budget import CostGuard
from aiaomr.kernel.errors import ErrorCode
from aiaomr.kernel.ir import Digit
from aiaomr.measure.correction import CorrectionError, request_corrections
from aiaomr.providers.registry import get_provider
from aiaomr.score.integrate import apply_corrections
from tests.fixtures.pages import one_system_page
from tests.score.test_integrate import beat, note, read, skeleton

REPLAY = Path(__file__).resolve().parents[1] / "fixtures" / "replay-correction"
CORRECTION = REPLAY / "correction"


def _provider(case: str):
    return get_provider("stub", offline_dir=str(CORRECTION / case))


def _corrections(case: str, tmp_path: Path):
    return request_corrections({}, _provider(case), tmp_path, "a" * 64).corrections


def _apply(case: str, reads, tmp_path: Path, *, tab_blocks=None):
    return apply_corrections(
        reads, _corrections(case, tmp_path), skeleton=skeleton(), tab_blocks=tab_blocks)


def _digits_note(fret: int, value: str) -> object:
    return note(fret=fret, digit=Digit(value=value, glyphs=1, bound=True))


# --- 查找规则与零计费 -------------------------------------------------------

def test_empty_content_maps_to_vlm_empty(tmp_path: Path) -> None:
    with pytest.raises(CorrectionError) as excinfo:
        request_corrections({}, _provider("empty_content"), tmp_path, "c" * 64)
    assert excinfo.value.code is ErrorCode.E_VLM_EMPTY


# --- R1 rest / R2 tie / R3 越界（fixture 驱动） ------------------------------

def test_fixture_r1_rest_with_notes_rejected(tmp_path: Path) -> None:
    reads = [read(1, [beat(note=note()), beat(note=note())])]

    _, report = _apply("r1_rest_with_notes", reads, tmp_path)

    assert "rest_with_notes" in {entry["reason"] for entry in report.rejected}


def test_fixture_r2_tie_without_evidence_rejected(tmp_path: Path) -> None:
    reads = [read(1, [beat(note=_digits_note(9, "9")), beat(note=_digits_note(9, "9"))])]

    _, report = _apply("r2_tie_no_evidence", reads, tmp_path)

    assert "tie_no_evidence" in {entry["reason"] for entry in report.rejected}


def test_fixture_r2_paired_tied_block_adopted(tmp_path: Path) -> None:
    reads = [read(1, [beat(note=_digits_note(9, "9")), beat(note=_digits_note(9, "9"))])]
    blocks = {1: [{"string": 2, "tied": False}, {"string": 2, "tied": True}]}

    _, report = _apply("r2_tie_paired_evidence", reads, tmp_path, tab_blocks=blocks)

    assert report.adopted == (1,)
    assert report.rejected == ()


@pytest.mark.parametrize(("case", "reason"), [
    ("r3_string_out_of_range", "string_out_of_range"),
    ("r3_fret_out_of_range", "fret_out_of_range"),
])
def test_fixture_r3_out_of_range_rejected(case: str, reason: str, tmp_path: Path) -> None:
    reads = [read(1, [beat(note=note()), beat(note=note())])]

    _, report = _apply(case, reads, tmp_path)

    assert reason in {entry["reason"] for entry in report.rejected}


def test_fixture_mute_adopted_with_paired_x_label_evidence(tmp_path: Path) -> None:
    corrections = _corrections("i2_mute_evidence", tmp_path)
    blocks = {1: [{"string": 2, "tied": False, "glyphs": 1, "mute": True, "label": "X"}]}

    merged, report = apply_corrections(
        [read(1, [beat(note=note(string=2))])], corrections,
        skeleton=skeleton(), tab_blocks=blocks)

    assert report.adopted == (1,)
    note_after = merged[0].beats[0].notes[0]
    assert note_after.fret == 0 and note_after.pitch is None
    assert "dead_note" in note_after.techniques


def test_fixture_mute_rejected_without_block_evidence(tmp_path: Path) -> None:
    corrections = _corrections("i2_mute_no_evidence", tmp_path)
    blocks = {1: [{"string": 2, "tied": False, "glyphs": 1}]}

    _, report = apply_corrections(
        [read(1, [beat(note=note(string=2))])], corrections,
        skeleton=skeleton(), tab_blocks=blocks)

    assert "mute_no_evidence" in {entry["reason"] for entry in report.rejected}


# --- 端到端：清警 + judgements.correction + 零计费 ----------------------------

def _make_page(tmp_path: Path) -> Path:
    arr, _bands = one_system_page(width=1600, height=420, deg=12, bars=(60, 500, 940))
    path = tmp_path / "page.png"
    Image.fromarray(arr).convert("RGB").save(path)
    return path


def _content(durations: list[str], *, dots: int = 0, index: int = 1) -> dict:
    beats = [{"duration": duration, "dots": dots, "rest": False,
              "notes": [{"string": 1, "fret": 3, "pitch": 46, "digit": "3"}]}
             for duration in durations]
    return {"measures": [{"index": index, "beats": beats}]}


def _write_calls(out_dir: Path, first: dict, correction_items: list[dict] | None = None) -> None:
    calls = out_dir / "calls"
    calls.mkdir(parents=True, exist_ok=True)
    skeleton_payload = {
        "timeSignature": {"beats": 4, "beatType": 4}, "keySignature": "CMajor",
        "tempo": 96, "tuning": [28, 33, 38, 43], "stringCount": 4,
        "title": "回放曲", "artist": "测试作者",
    }
    payloads = {"skeleton": skeleton_payload, "01s01p01": first,
                "01s01p02": _content(["quarter"] * 4, index=2)}
    for call_id, payload in payloads.items():
        (calls / f"{call_id}.resp.json").write_text(
            json.dumps({"content": json.dumps(payload, ensure_ascii=False), "usage": {}, "raw": {}},
                       ensure_ascii=False), encoding="utf-8")
    if correction_items is None:
        body = json.loads((CORRECTION / "e2e_dots_fix" / "correction.resp.json").read_text(
            encoding="utf-8"))
    else:
        body = {"content": json.dumps({"corrections": correction_items}, ensure_ascii=False),
                "usage": {}, "durationMs": 0, "raw": {}}
    (calls / "correction.resp.json").write_text(json.dumps(body, ensure_ascii=False), encoding="utf-8")


def test_end_to_end_adopts_clears_alarm_and_never_charges(tmp_path: Path, monkeypatch) -> None:
    page = _make_page(tmp_path)
    out_dir = tmp_path / "out"
    _write_calls(out_dir, _content(["quarter"] * 4, dots=1))  # 4 个附点四分=48 ≠ 32

    def forbidden_charge(*args, **kwargs):
        raise AssertionError("stub 回放不应进入计费")

    monkeypatch.setattr(CostGuard, "charge", forbidden_charge)

    code = main(["run", "--input", str(page), "--provider", "stub", "--out", str(out_dir),
                 "--format", "ndjson", "--song", "回放曲"])

    assert code == 0
    judgements = json.loads((out_dir / "judgements.json").read_text(encoding="utf-8"))
    info = judgements["correction"]
    assert info["adopted"] == 1 and info["calls"] == 1 and info["cached"] == 0
    assert info["accepted"][0]["field"] == "dots"
    assert [alarm for alarm in judgements["alarms"] if alarm["rule"] == "A1"] == []
    ir = json.loads((out_dir / "ir.json").read_text(encoding="utf-8"))
    assert all(beat["dots"] == 0 for beat in ir["measures"][0]["beats"])


