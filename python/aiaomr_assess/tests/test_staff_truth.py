"""staff truth 门（gallery）的派生与评估测试：不跑 CLI、不生成图片。"""
from __future__ import annotations

from aiaomr_assess.staff import staff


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
    coverage = result["metrics"]["crop_head_coverage"]
    assert coverage["actual"] == coverage["expected"] == 4


def test_crop_head_coverage_records_clipped_high_note() -> None:
    """谱线外高音超出 crop/row 时只记录，不把 notehead 检测判失败。"""
    bar = _bar(1, [{"durationName": "quarter", "ticks": 960, "rest": False,
                    "notes": [{"writtenPitch": 108, "hollow": False}]}])
    truth = {"bars": [bar]}
    _, skeleton, staff_dump = _dump_fixture()
    result = staff.evaluate(truth, staff_dump, skeleton)
    metric = result["metrics"]["crop_head_coverage"]
    assert metric["expected"] == 1
    assert metric["actual"] == 0
    assert metric["status"] == "record"
    assert metric["missing"][0]["bar"] == 1

    skeleton["measures"][0]["box"] = [0, -400, 400, 700]
    expanded = staff.evaluate(truth, staff_dump, skeleton)["metrics"]["crop_head_coverage"]
    assert expanded["actual"] == expanded["expected"] == 1
    assert expanded["status"] == "pass"


def test_multi_staff_truth_uses_per_row_clef_and_crop() -> None:
    """双谱表：truth note 带 staff，按该行谱号/线位换算；coverage 同时查 cell 与行裁片。"""
    bar = _bar(1, [
        {"durationName": "quarter", "ticks": 960, "rest": False,
         "notes": [{"writtenPitch": 72, "hollow": False, "staff": 0}]},  # C5, treble
        {"durationName": "quarter", "ticks": 960, "rest": False,
         "notes": [{"writtenPitch": 55, "hollow": False, "staff": 1}]},  # G3, bass
    ])
    truth = {"bars": [bar]}
    skeleton = {
        "systems": [{"index": 1, "page": 0, "deg": 20.0, "rows": [
            {"kind": "staff", "clef": "treble", "lines": [100.0, 120.0, 140.0, 160.0, 180.0]},
            {"kind": "staff", "clef": "bass", "lines": [300.0, 320.0, 340.0, 360.0, 380.0]},
        ]}],
        "measures": [{"index": 1, "printed": 1, "system": 1, "deg": 20.0,
                      "box": [0, 90, 400, 390],
                      "rows": [
                          {"kind": "staff", "box": [0, 90, 400, 200],
                           "lines": [10.0, 30.0, 50.0, 70.0, 90.0]},
                          {"kind": "staff", "box": [0, 290, 400, 400],
                           "lines": [10.0, 30.0, 50.0, 70.0, 90.0]},
                      ]}],
    }
    staff_dump = {"cells": [{
        "index": 1, "box": [0, 90, 400, 300],
        "noteheads": [{"cy": 130 - 90, "fill": "filled"},
                      {"cy": 310 - 90, "fill": "filled"}],
        "stems": [{"box": [1, 1, 2, 10]}], "beams": [], "flags": [], "accidentals": [],
    }]}
    result = staff.evaluate(truth, staff_dump, skeleton)
    coverage = result["metrics"]["crop_head_coverage"]
    assert coverage["actual"] == coverage["expected"] == 2
    assert result["metrics"]["head_recall"]["actual"] == 2

    # 下行行裁片顶边下移到 320：bass G3（y=310±9）被裁，cell crop 仍覆盖。
    skeleton["measures"][0]["rows"][1]["box"] = [0, 320, 400, 400]
    clipped = staff.evaluate(truth, staff_dump, skeleton)["metrics"]["crop_head_coverage"]
    assert clipped["actual"] == 1
    assert clipped["expected"] == 2
    assert clipped["status"] == "record"
    assert clipped["missing"][0]["staff"] == 1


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


def test_cell_to_bar_maps_display_cells_by_order_with_multirest_jumps() -> None:
    """多小节休止压缩时印刷号会跳号（16,17,33,45）：truth 与显示格同源，按顺序映射。"""
    truth = {"bars": [_bar(16, []), _bar(17, []), _bar(33, []), _bar(45, [])]}
    skeleton = {"measures": [{"index": index, "printed": 0} for index in (1, 2, 3, 4)]}
    assert staff.cell_to_bar(skeleton, truth) == {1: 16, 2: 17, 3: 33, 4: 45}


def test_cell_to_bar_falls_back_to_printed_for_scope_subset_truth() -> None:
    """truth 只覆盖部分显示格（old_man 的 scope 子集）时不能按顺序硬映射。"""
    truth = {"bars": [_bar(5, [])]}
    skeleton = {"measures": [{"index": 1, "printed": 3},
                             {"index": 2, "printed": 50},
                             {"index": 3, "printed": 0}]}
    assert staff.cell_to_bar(skeleton, truth) == {1: 3, 2: 50, 3: 51}


def test_evaluate_multirest_compressed_truth_not_reported_missing() -> None:
    """hanabi 回归：印刷号乱码/跳号时按显示序映射，不得把压缩小节报成 missing bars。"""
    truth, skeleton, staff_dump = _dump_fixture()
    bar = _bar(16, [_beat("quarter", 960)] * 4)
    truth["bars"] = [dict(bar, index=16), dict(bar, index=33)]  # reality 中间有 12 小节休止
    skeleton["measures"] = [
        {"index": 1, "printed": 2, "system": 1, "box": [0, 50, 400, 300]},  # 休止符 "2" 误读
        {"index": 2, "printed": 0, "system": 1, "box": [0, 50, 400, 300]},
    ]
    second_cell = dict(staff_dump["cells"][0], index=2)
    staff_dump["cells"] = [staff_dump["cells"][0], second_cell]
    result = staff.evaluate(truth, staff_dump, skeleton)
    assert not any("missing bars" in item for item in result["failures"]), result["failures"]

