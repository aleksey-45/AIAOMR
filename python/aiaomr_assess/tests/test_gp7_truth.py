"""Phase 3 GP7/GP8 truth reader 与结构 truth 定位回归。

真 `.gp` truth 来自 alphaTab 1.9.0 迁移（见 assessment notes/Phase 3 报告）；测试保护：
- 结构事实与 measure 事实的旧 truth 口径（含 old_man 空小节 implicit rest、slides、staff_gallery tuplet）；
- `_prepare_skeleton` 对 JSON-truth 单元从 expected/skeleton truth.path 取结构 truth（不再误读 JSON）；
- 多轨 source 的结构读取（go_go_maniac 9 轨，仅结构；measure 真值仍 JSON）；
- 同一路径 `.gp` 的结构/measure 读取共享一次 GPIF 解析，文件变更后缓存失效。
"""
from __future__ import annotations

import shutil
from pathlib import Path

from aiaomr_assess.cli import cli
from aiaomr_assess.cli.cli_prepare import _prepare_skeleton
from aiaomr_assess.measure import measure_truth_load as measure_truth_loader
from aiaomr_assess.truth import gp7_truth
from aiaomr_assess.truth import truth as truth_loader

ROOT = Path(__file__).resolve().parents[3]
P = ROOT / "assessment" / "P" / "bass"


def test_gp7_kletka_structure_and_measure_truth() -> None:
    truth = truth_loader.load_truth(P / "kletka" / "truth" / "kletka.gp")
    assert truth.path == "assessment/P/bass/kletka/truth/kletka.gp"
    assert truth.truth_measures == 65
    assert truth.tempo == 120
    assert truth.string_count == 4
    assert truth.tuning_midi == [43, 38, 33, 28]
    assert truth.empty_measures == [1, 2, 64, 65]
    assert truth.time_signatures == [{"measure": 1, "beats": 4, "beat_type": 4}]
    assert truth.key_changes == [{"measure": 1, "fifths": -2, "major": True}]
    measure = measure_truth_loader.load_measure_truth(P / "kletka" / "truth" / "kletka.gp")
    assert measure.notes_total == 480
    assert measure.tie_in_total == 1
    assert measure.slide_notes_total == 0
    assert measure.bar_mismatches == []
    assert len(measure.measures) == 65
    assert sum(len(item["beats"]) for item in measure.measures) == 484
    assert measure.duration_histogram == {"4": 3, "8": 476, "2d": 1}


def test_gp7_old_man_empty_bars_use_implicit_rest_and_keep_slides() -> None:
    truth = truth_loader.load_truth(P / "old_man_and_sea" / "truth" / "old_man_and_sea.gp")
    assert truth.empty_measures == list(range(1, 25))
    assert truth.empty_runs == [{"first": 1, "last": 24, "count": 24}]
    measure = measure_truth_loader.load_measure_truth(
        P / "old_man_and_sea" / "truth" / "old_man_and_sea.gp")
    first = measure.measure(1)
    assert first is not None and first["implicit_rest"] is True
    assert first["bar_ticks"] == 1920
    # 空小节无 beat：按旧二进制 loader 口径补 implicit full-bar rest（无 nominal duration）。
    assert first["beats"] == [{"tick": 0, "duration_ticks": 1920, "rest": True, "notes": []}]
    assert measure.notes_total == 111
    assert measure.slide_notes_total == 2
    slides = [(i + 1, beat["tick"], note["slides"])
              for i, item in enumerate(measure.measures)
              for beat in item["beats"]
              for note in beat["notes"] if note.get("slides")]
    assert slides == [(32, 0, ["intoFromBelow"]), (32, 1440, ["outDownwards"])]
    assert measure.bar_mismatches == []


def test_gp7_staff_gallery_keeps_meter_keys_and_tuplet_durations() -> None:
    truth = truth_loader.load_truth(P / "staff_gallery" / "truth" / "staff_gallery.gp")
    assert truth.truth_measures == 88
    assert truth.tempo == 90
    assert truth.empty_measures == [40, 41, 42, 44, 45, 47, 48, 49, 50, 51, 52, 88]
    assert {"measure": 26, "beats": 6, "beat_type": 8} in truth.time_signatures
    assert {"measure": 84, "beats": 5, "beat_type": 4} in truth.time_signatures
    assert {"measure": 64, "fifths": -2, "major": True} in truth.key_changes
    measure = measure_truth_loader.load_measure_truth(
        P / "staff_gallery" / "truth" / "staff_gallery.gp")
    assert measure.notes_total == 648
    assert measure.tie_in_total == 9
    assert measure.bar_mismatches == []
    m66 = measure.measure(66)
    assert m66 is not None
    # 3:2 三连音：eighth(240) × 2/3 = 160 ticks；12 个 beat 铺满 4/4。
    assert [beat["duration_ticks"] for beat in m66["beats"]] == [160] * 12
    ticks = {beat["duration_ticks"] for item in measure.measures for beat in item["beats"]}
    assert {80, 96, 160} <= ticks  # 6:4 on 16th / 5:4 on 16th / 3:2 on eighth
    assert measure.duration_histogram == {
        "1": 3, "2": 10, "4": 80, "8": 180, "16": 222, "32": 81,
        "8d": 12, "16d": 8, "4d": 5, "2d": 1,
    }


def test_prepare_skeleton_reads_structure_truth_for_json_truth_unit() -> None:
    units = cli.discover(["aitsura_zenin_dousoukai"])
    prepared = _prepare_skeleton(units)
    assert len(prepared) == 1
    unit, _expected, truth = prepared[0]
    assert unit.unit_id == "aitsura_zenin_dousoukai"
    assert truth.path == (
        "assessment/P/bass/aitsura_zenin_dousoukai/truth/aitsura_zenin_dousoukai.gp")
    assert truth.truth_measures == 136
    assert truth.empty_measures == list(range(1, 137))


def test_gp7_reader_reads_multitrack_source_structure() -> None:
    truth = truth_loader.load_truth(
        P / "go_go_maniac" / "source" / "go_go_maniac.gp")
    assert truth.truth_measures == 254
    assert truth.track_count == 9
    assert truth.track_names == [
        "Vocals (Hirasawa Yui)", "Backup Vocals", "Guitar I (Hirasawa Yui)",
        "Guitar II (Nakano Azusa)", "Guitar III (Nakano Azusa)",
        "Synth I (Kotobuki Tsumugi)", "Synth II (Kotobuki Tsumugi)",
        "Bass (Akiyama Mio)", "Drums (Tainaka Ritsu)",
    ]
    assert truth.tempo == 240


def test_gp7_file_cache_is_shared_across_loaders_and_invalidates_on_change(
        tmp_path: Path, monkeypatch) -> None:
    cached_path = tmp_path / "cached.gp"
    other_path = tmp_path / "other.gp"
    shutil.copyfile(P / "kletka" / "truth" / "kletka.gp", cached_path)
    shutil.copyfile(P / "old_man_and_sea" / "truth" / "old_man_and_sea.gp", other_path)
    reads: list[Path] = []
    original_read = gp7_truth._read_gpif

    def counting_read(path: Path):
        reads.append(path)
        return original_read(path)

    monkeypatch.setattr(gp7_truth, "_read_gpif", counting_read)
    gp7_truth._FILES.clear()
    try:
        structure = truth_loader.load_truth(cached_path)
        measure = measure_truth_loader.load_measure_truth(cached_path)
        assert structure.truth_measures == 65
        assert len(measure.measures) == 65
        assert len(reads) == 1

        other = truth_loader.load_truth(other_path)
        assert other.truth_measures == 38
        assert len(reads) == 2  # 不同路径不共享缓存

        shutil.copyfile(P / "old_man_and_sea" / "truth" / "old_man_and_sea.gp", cached_path)
        reloaded = truth_loader.load_truth(cached_path)
        assert reloaded.truth_measures == 38
        assert len(reads) == 3  # size/mtime 变化后重新解析
    finally:
        gp7_truth._FILES.clear()
