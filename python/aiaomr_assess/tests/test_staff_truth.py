"""staff truth 门（gallery）的派生与评估测试：不跑 CLI、不生成图片。"""
from __future__ import annotations

from aiaomr_assess import staff


def _beat(name: str, ticks: int, *, rest: bool = False, notes: int = 1,
          tuplet: dict | None = None) -> dict:
    return {"durationName": name, "ticks": ticks, "rest": rest,
            "notes": [{"writtenPitch": 40, "hollow": name in ("whole", "half")}] * notes,
            "tuplet": tuplet}


def _bar(index: int, beats: list[dict], time_signature=(4, 4)) -> dict:
    return {"index": index, "timeSignature": list(time_signature), "keySignature": 0,
            "beats": beats}


def test_derive_two_eighths_are_one_beam() -> None:
    bar = _bar(1, [_beat("eighth", 480), _beat("eighth", 480),
                   _beat("quarter", 960), _beat("quarter", 960)])
    counts = staff.derive_counts(bar)
    assert counts["stems"] == 4
    assert counts["beams"] == 1
    assert counts["flags"] == 0


def test_derive_rest_breaks_flag_but_not_beam_group() -> None:
    # 八分音符 + 八分休止：同拍只有 1 个音 -> 符尾。
    flagged = staff.derive_counts(_bar(1, [_beat("eighth", 480),
                                          _beat("eighth", 480, rest=True),
                                          _beat("quarter", 960),
                                          _beat("quarter", 960)]))
    assert flagged["beams"] == 0
    assert flagged["flags"] == 1
    assert flagged["hooks"] == 1
    # 16 分音符 + 16 分休止 + 16 分音符 + 16 分休止：GP 跨休止画梁（同拍 2 个音）。
    beamed = staff.derive_counts(_bar(1, [
        _beat("16th", 240), _beat("16th", 240, rest=True),
        _beat("16th", 240), _beat("16th", 240, rest=True),
        _beat("quarter", 960), _beat("quarter", 960)]))
    assert beamed["beams"] == 2
    assert beamed["flags"] == 0


def test_derive_tuplet_group_is_its_own_beam_group() -> None:
    tuplet = {"numerator": 3, "denominator": 2}
    beats = [_beat("16th", 160, tuplet=tuplet) for _ in range(6)]
    beats.append(_beat("half", 1920))
    counts = staff.derive_counts(_bar(1, beats))
    assert counts["beams"] == 4  # 2 组三连音 × 2 层
    assert counts["stems"] == 7


def test_derive_whole_note_has_no_stem_and_counts_hollow() -> None:
    counts = staff.derive_counts(_bar(1, [_beat("whole", 3840)]))
    assert counts["heads"] == 1
    assert counts["hollow"] == 1
    assert counts["stems"] == 0


def test_expected_signs_counts_natural_and_sharp() -> None:
    bar = _bar(1, [
        {"durationName": "quarter", "ticks": 960, "rest": False,
         "notes": [{"writtenPitch": 54, "hollow": False}]},   # F♯
        {"durationName": "quarter", "ticks": 960, "rest": False,
         "notes": [{"writtenPitch": 53, "hollow": False}]},   # F♮
        _beat("half", 1920),
    ])
    assert staff.expected_signs(bar) == {"sharp": 1, "natural": 1}


def _dump_fixture() -> tuple[dict, dict, dict]:
    truth = {"bars": [_bar(1, [_beat("quarter", 960), _beat("quarter", 960),
                               _beat("quarter", 960), _beat("quarter", 960)])]}
    skeleton = {
        "systems": [{"index": 1, "page": 0, "deg": 20.0,
                     "rows": [{"kind": "staff", "lines": [100.0, 120.0, 140.0, 160.0,
                                                          180.0]}]}],
        "measures": [{"index": 1, "printed": 1, "system": 1,
                      "box": [0, 50, 400, 300]}],
    }
    staff_dump = {"cells": [{
        "index": 1, "box": [0, 50, 400, 300],
        "noteheads": [
            {"cy": 200 - 50, "fill": "filled"},  # pitch 40 = E2 在 G2 底线下方 2 步 -> y=200
            {"cy": 200 - 50, "fill": "filled"},
            {"cy": 200 - 50, "fill": "filled"},
            {"cy": 200 - 50, "fill": "filled"},
        ],
        "stems": [{"box": [1, 1, 2, 10]}] * 4,
        "beams": [], "flags": [], "accidentals": [],
    }]}
    return truth, skeleton, staff_dump


def test_evaluate_passes_when_heads_and_counts_match() -> None:
    truth, skeleton, staff_dump = _dump_fixture()
    result = staff.evaluate(truth, staff_dump, skeleton)
    assert result["status"] == "pass", result["failures"]


def test_evaluate_fails_when_head_missing() -> None:
    truth, skeleton, staff_dump = _dump_fixture()
    staff_dump["cells"][0]["noteheads"].pop()
    result = staff.evaluate(truth, staff_dump, skeleton)
    assert result["status"] == "fail"
    assert any("heads missing" in item for item in result["failures"])


def test_evaluate_fails_when_bar_missing() -> None:
    truth, skeleton, staff_dump = _dump_fixture()
    skeleton["measures"].clear()
    result = staff.evaluate(truth, staff_dump, skeleton)
    assert result["status"] == "fail"
    assert any("missing bars" in item for item in result["failures"])


def test_evaluate_fails_when_accidental_missing() -> None:
    bar = _bar(60, [{"durationName": "quarter", "ticks": 960, "rest": False,
                     "notes": [{"writtenPitch": 54, "hollow": False}]}])  # F♯ 需要 ♯
    truth = {"bars": [bar]}
    skeleton = {
        "systems": [{"index": 1, "page": 0, "deg": 20.0,
                     "rows": [{"kind": "staff", "lines": [100.0, 120.0, 140.0, 160.0,
                                                          180.0]}]}],
        "measures": [{"index": 1, "printed": 60, "system": 1,
                      "box": [0, 50, 400, 300]}],
    }
    staff_dump = {"cells": [{
        "index": 1, "box": [0, 50, 400, 300],
        "noteheads": [{"cy": 120 - 50, "fill": "filled"}],
        "stems": [{"box": [1, 1, 2, 10]}],
        "beams": [], "flags": [], "accidentals": [],
    }]}
    result = staff.evaluate(truth, staff_dump, skeleton, accidental_bars=(60, 60))
    assert result["status"] == "fail"
    assert any("accidental mismatch" in item for item in result["failures"])


def test_counts_override_replaces_derived_truth() -> None:
    bar = _bar(1, [_beat("eighth", 480), _beat("eighth", 480),
                   _beat("quarter", 960), _beat("quarter", 960)])
    bar["counts"] = {"heads": 4, "hollow": 0, "stems": 4, "beams": 0, "flags": 2,
                     "hooks": 2}
    truth, skeleton, staff_dump = _dump_fixture()
    truth["bars"] = [bar]
    # 检测侧是 4 个四分音符：没有梁/符尾，按 override 期望应失败。
    result = staff.evaluate(truth, staff_dump, skeleton)
    assert result["status"] == "fail"
    assert any("flags expected=2" in item for item in result["failures"])


def test_counts_record_only_when_not_gated() -> None:
    truth, skeleton, staff_dump = _dump_fixture()
    truth["bars"][0]["counts"] = {"heads": 4, "hollow": 0, "stems": 4, "beams": 1,
                                  "flags": 0, "hooks": 0}
    result = staff.evaluate(truth, staff_dump, skeleton, gated_counts=False)
    assert result["status"] == "pass"
    assert result["count_mismatch"]
    assert result["metrics"]["counts_mismatch_bars"]["status"] == "record"

