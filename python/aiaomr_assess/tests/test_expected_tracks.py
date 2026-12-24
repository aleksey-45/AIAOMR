"""T30 expected meta 迁移与全量 key/clef changes 校验测试。

覆盖：当前 16 个 expected/skeleton.json 已是 per-track/staff 形状、manifest hash 一致、
key_changes 为纯 change 且与 truth 对账通过；validate_expected 能发现 missing/extra/
order/duplicate/redundant/courtesy/初始声明/unknown/major 差异；clef changes 结构校验；
共享 time 全量比较；多 scope 的 truth 单轨缺口显式；旧全局 legacy expected 兼容。
"""
from __future__ import annotations

import copy
import hashlib
import json
from dataclasses import replace
from pathlib import Path
from typing import Any

from aiaomr_assess.core import expected as expected_loader
from aiaomr_assess.core.signature_meta import normalize_change_events
from aiaomr_assess.truth import truth as truth_loader

ROOT = Path(__file__).resolve().parents[3]


def _units() -> list[Path]:
    return sorted(ROOT.glob("assessment/*/*/expected/skeleton.json"))


def _load(unit: str) -> tuple[dict[str, Any], truth_loader.TruthSource, Path]:
    cls, name = unit.split("/", 1)
    unit_dir = ROOT / "assessment" / cls / name
    expected = expected_loader.load_expected(unit_dir)
    assert expected is not None, unit
    truth = truth_loader.load_truth(unit_dir / expected["truth"]["path"])
    return expected, truth, unit_dir


def _errors(expected: dict[str, Any], truth: truth_loader.TruthSource) -> list[str]:
    return expected_loader.validate_expected(expected, truth)


def _staff(expected: dict[str, Any], track: str = "bass", staff: int = 0) -> dict[str, Any]:
    for item in expected["meta"]["tracks"]:
        if item.get("track") == track:
            for entry in item.get("staves") or []:
                if entry.get("staff") == staff:
                    return entry
    raise AssertionError(f"missing scope track={track} staff={staff}")


def _messages(errors: list[str]) -> str:
    return "\n".join(errors)


# ---------------------------------------------------------------------------
# 当前 expected 数据
# ---------------------------------------------------------------------------


def test_current_expected_files_are_per_track_clean_and_validate() -> None:
    units = _units()
    assert len(units) == 16, [path.parts[-3] for path in units]
    for path in units:
        cls, name = path.parts[-4], path.parts[-3]
        unit = f"{cls}/{name}"
        expected, truth, unit_dir = _load(unit)
        errors = _errors(expected, truth)
        assert errors == [], f"{unit}: {_messages(errors)}"
        assert truth.track_count == 1 and truth.track_names, unit
        meta = expected["meta"]
        for legacy in ("clef", "key", "clef_changes", "key_changes"):
            assert legacy not in meta, f"{unit}: legacy meta.{legacy} 应迁到 tracks"
        assert isinstance(meta.get("time_signatures"), list) and meta["time_signatures"], unit
        tracks = meta.get("tracks")
        assert isinstance(tracks, list) and len(tracks) == 1, unit
        unit_manifest = json.loads((unit_dir / "manifest.json").read_text(encoding="utf-8"))
        expected_manifest = json.loads(
            (unit_dir / "expected" / "manifest.json").read_text(encoding="utf-8"))
        assert tracks[0]["track"] == unit_manifest["instrument"], unit
        staves = tracks[0]["staves"]
        assert isinstance(staves, list) and len(staves) == 1, unit
        staff = staves[0]
        assert staff["staff"] == 0, unit
        assert staff["clef"] in ("bass", "treble", "unknown"), unit
        assert staff["key"]["fifths"] == truth.key_changes[0]["fifths"], unit
        assert isinstance(staff["key"].get("major"), bool), unit
        # expected key_changes 必须是纯 change：没有 measure=1 初始声明、没有 courtesy。
        assert all(entry["measure"] > 1 for entry in staff["key_changes"]), unit
        assert all(not entry.get("courtesy") for entry in staff["key_changes"]), unit
        # 与 truth 的纯变化序列一致（truth 首条是 m1 初始声明，归一化后去掉）。
        truth_events = normalize_change_events(
            "key", truth.key_changes, ("known", truth.key_changes[0]["fifths"]))["items"]
        expected_events = [(entry["measure"], entry["fifths"])
                           for entry in staff["key_changes"]]
        assert expected_events == [(item["measure"], item["value"])
                                   for item in truth_events], unit
        # manifest 的 skeleton.json sha256 已随迁移更新。
        digest = hashlib.sha256(path.read_bytes()).hexdigest()
        assert expected_manifest["files"]["skeleton.json"] == digest, unit
        measure_path = unit_dir / "expected" / "measure.json"
        if measure_path.is_file():
            measure_digest = hashlib.sha256(measure_path.read_bytes()).hexdigest()
            assert expected_manifest["files"]["measure.json"] == measure_digest, unit
    # go_go_maniac：9 条 truth（含 m1 初始）→ expected 8 条纯变化。
    go_go, _, _ = _load("P/go_go_maniac")
    changes = _staff(go_go)["key_changes"]
    assert [(entry["measure"], entry["fifths"]) for entry in changes] == [
        (33, 2), (69, -4), (92, 2), (129, -4), (178, 0), (180, 2), (191, -4), (218, 2)]
    # moujiki：truth major=false 被 expected 保留（major 只冻结 truth，不参与 T03 准确率）。
    moujiki, _, _ = _load("P/moujiki_natsu")
    assert _staff(moujiki)["key"]["major"] is False
    # plan_b 是 guitar 轨（不是 bass），TrackId 不按顺序/默认 bass。
    plan_b, _, _ = _load("P/plan_b")
    assert plan_b["meta"]["tracks"][0]["track"] == "guitar"


# ---------------------------------------------------------------------------
# key：全量 changes / unknown / major
# ---------------------------------------------------------------------------


def test_validate_expected_catches_key_change_errors() -> None:
    expected, truth, _ = _load("P/go_go_maniac")
    assert _errors(expected, truth) == []

    def errors_after(mutate: Any) -> list[str]:
        candidate = copy.deepcopy(expected)
        mutate(candidate)
        return _errors(candidate, truth)

    def changes(candidate: dict[str, Any]) -> list[dict[str, Any]]:
        return _staff(candidate)["key_changes"]

    # 缺测（删掉 m33）：truth 的 m33 fifths=2 未记录。
    errs = errors_after(lambda item: changes(item).pop(0))
    assert "key_changes 缺 truth 变化: m33:fifths=2" in _messages(errs), errs
    # 多余（truth 无 m250）。
    errs = errors_after(lambda item: changes(item).append(
        {"measure": 250, "fifths": 1, "major": True}))
    assert "key_changes 多出 truth 无的变化: m250:fifths=1" in _messages(errs), errs
    # 顺序（逆序）。
    errs = errors_after(lambda item: changes(item).reverse())
    assert "key_changes measure 必须为整数且按升序排列" in _messages(errs), errs
    assert "顺序与 truth 不一致" in _messages(errs), errs
    # 同 measure 重复。
    errs = errors_after(lambda item: changes(item).insert(1, dict(changes(item)[0])))
    assert "key_changes measure 重复: [33]" in _messages(errs), errs
    # 与生效值相同的冗余变化（m219 重复 m218 的 2）。
    errs = errors_after(lambda item: changes(item).append(
        {"measure": 219, "fifths": 2, "major": True}))
    assert "key_changes 冗余（与生效值相同）: m219:fifths=2" in _messages(errs), errs
    # 初始声明 m1 不得再出现在 expected key_changes。
    errs = errors_after(lambda item: changes(item).insert(
        0, {"measure": 1, "fifths": -4, "major": True}))
    assert "key_changes 含 1 条 measure=1 初始声明" in _messages(errs), errs
    # courtesy 不算 change，expected 不应保留。
    errs = errors_after(lambda item: changes(item).append(
        {"measure": 250, "fifths": 2, "major": True, "courtesy": True}))
    assert "key_changes 含 1 条 courtesy 记录" in _messages(errs), errs
    # unknown 变化值（缺 fifths）不能当 0。
    def drop_fifths(candidate: dict[str, Any]) -> None:
        changes(candidate)[0].pop("fifths")

    errs = errors_after(drop_fifths)
    assert "key_changes 含 unknown 变化值 @m33" in _messages(errs), errs
    assert "缺 truth 变化: m33:fifths=2" in _messages(errs), errs
    # 初始 key unknown。
    errs = errors_after(lambda item: _staff(item).update({"key": None}))
    assert "expected key=unknown，但 truth 首调 fifths=-4" in _messages(errs), errs
    # 初值 fifths 错。
    errs = errors_after(lambda item: _staff(item).update(
        {"key": {"fifths": 3, "major": True}}))
    assert "key.fifths expected=3 truth=-4" in _messages(errs), errs
    # major 只冻结 truth：初始 major 错 / change 条目 major 错都要报。
    errs = errors_after(lambda item: _staff(item).update(
        {"key": {"fifths": -4, "major": False}}))
    assert "key.major expected=False truth=True" in _messages(errs), errs
    errs = errors_after(lambda item: changes(item)[0].update({"major": False}))
    assert "key_changes @m33 fifths=2 major expected=False truth=True" in _messages(errs), errs
    # major 缺省允许（major 不参与 T03 准确率；只校验已冻结的值）。
    errs = errors_after(lambda item: _staff(item)["key"].pop("major"))
    assert errs == [], errs
    # 缺 key_changes 字段：tracks shape 校验应报缺字段。
    errs = errors_after(lambda item: _staff(item).pop("key_changes"))
    assert "缺字段 key_changes" in _messages(errs), errs


# ---------------------------------------------------------------------------
# clef：纯 change/有效值/courtesy/重复/冗余/顺序
# ---------------------------------------------------------------------------


def test_validate_expected_checks_clef_changes_structurally() -> None:
    expected, truth, _ = _load("P/kletka")
    assert _errors(expected, truth) == []

    def errors_after(mutate: Any) -> list[str]:
        candidate = copy.deepcopy(expected)
        mutate(candidate)
        return _errors(candidate, truth)

    def clef_changes(candidate: dict[str, Any]) -> list[dict[str, Any]]:
        return _staff(candidate)["clef_changes"]

    # 合法 clef 变化：truth 无逐小节 clef_changes，只做结构/语义校验 → 通过。
    valid = [{"measure": 10, "clef": "treble"}, {"measure": 20, "clef": "bass"}]
    assert errors_after(lambda item: _staff(item).update({"clef_changes": valid})) == []
    # 有效谱号非法。
    errs = errors_after(lambda item: _staff(item).update({"clef": "alto"}))
    assert "clef 非法 'alto'" in _messages(errs), errs
    # 变化值非 bass/treble（含 unknown）。
    errs = errors_after(lambda item: _staff(item).update(
        {"clef_changes": [{"measure": 10, "clef": "alto"}]}))
    assert "clef_changes 含非真实谱号 'alto' @m10" in _messages(errs), errs
    errs = errors_after(lambda item: _staff(item).update(
        {"clef_changes": [{"measure": 10, "clef": "unknown"}]}))
    assert "clef_changes 含非真实谱号 'unknown' @m10" in _messages(errs), errs
    # measure=1 初始声明。
    errs = errors_after(lambda item: _staff(item).update(
        {"clef_changes": [{"measure": 1, "clef": "bass"}]}))
    assert "clef_changes 含 1 条 measure=1 初始声明" in _messages(errs), errs
    # courtesy 不算 change。
    errs = errors_after(lambda item: _staff(item).update(
        {"clef_changes": [{"measure": 10, "clef": "treble", "courtesy": True}]}))
    assert "clef_changes 含 1 条 courtesy 记录" in _messages(errs), errs
    # 同 measure 重复。
    errs = errors_after(lambda item: _staff(item).update(
        {"clef_changes": [{"measure": 10, "clef": "treble"},
                          {"measure": 10, "clef": "bass"}]}))
    assert "clef_changes measure 重复: [10]" in _messages(errs), errs
    # 与生效值相同的冗余。
    errs = errors_after(lambda item: _staff(item).update(
        {"clef_changes": [{"measure": 10, "clef": "treble"},
                          {"measure": 20, "clef": "treble"}]}))
    assert "clef_changes 冗余（与生效值相同）: m20:clef=treble" in _messages(errs), errs
    # 顺序逆序 + m20=bass 与初值 bass 相同也会被冗余标记；至少顺序错误必须报。
    errs = errors_after(lambda item: _staff(item).update(
        {"clef_changes": [{"measure": 20, "clef": "treble"},
                          {"measure": 10, "clef": "bass"}]}))
    assert "clef_changes measure 必须为整数且按升序排列" in _messages(errs), errs


# ---------------------------------------------------------------------------
# shared time
# ---------------------------------------------------------------------------


def test_validate_expected_checks_shared_time_all_entries() -> None:
    expected, truth, _ = _load("P/kletka")
    assert _errors(expected, truth) == []

    def errors_after(mutate: Any) -> list[str]:
        candidate = copy.deepcopy(expected)
        mutate(candidate)
        return _errors(candidate, truth)

    def times(candidate: dict[str, Any]) -> list[dict[str, Any]]:
        return candidate["meta"]["time_signatures"]

    errs = errors_after(lambda item: times(item).__setitem__(
        0, {"measure": 1, "beats": 3, "beat_type": 4}))
    assert "meta.time_signatures 缺 truth 条目: m1:4/4" in _messages(errs), errs
    assert "meta.time_signatures 多出 truth 无的条目: m1:3/4" in _messages(errs), errs
    errs = errors_after(lambda item: times(item).append(
        {"measure": 2, "beats": 4, "beat_type": 4}))
    assert "meta.time_signatures 多出 truth 无的条目: m2:4/4" in _messages(errs), errs
    errs = errors_after(lambda item: times(item).clear())
    assert "meta.time_signatures 缺 truth 条目: m1:4/4" in _messages(errs), errs
    # courtesy 时间记录不算 change，expected 不应保留。
    errs = errors_after(lambda item: times(item).append(
        {"measure": 2, "beats": 4, "beat_type": 4, "source": "courtesy"}))
    assert "meta.time_signatures 含 1 条 courtesy 记录" in _messages(errs), errs
    # 同 measure 重复。
    errs = errors_after(lambda item: times(item).append(
        {"measure": 1, "beats": 4, "beat_type": 4}))
    assert "meta.time_signatures measure 重复: [1]" in _messages(errs), errs
    # 顺序逆序（m2 在前）。
    errs = errors_after(lambda item: times(item).insert(
        0, {"measure": 2, "beats": 4, "beat_type": 4}))
    assert "meta.time_signatures measure 必须为整数且按升序排列" in _messages(errs), errs
    errs = errors_after(lambda item: item["meta"].update({"time_signatures": {}}))
    assert "meta.time_signatures 必须是 list" in _messages(errs), errs
    # 多条 time 变化全量比（seiza 108→2/4→109→4/4）；后一条错也必须报。
    seiza, seiza_truth, _ = _load("P/seiza_ni_naretara")
    assert _errors(seiza, seiza_truth) == []
    wrong = copy.deepcopy(seiza)
    wrong["meta"]["time_signatures"][1] = {"measure": 108, "beats": 4, "beat_type": 4}
    errs = _errors(wrong, seiza_truth)
    assert "meta.time_signatures 缺 truth 条目: m108:2/4" in _messages(errs), errs
    assert "meta.time_signatures 多出 truth 无的条目: m108:4/4" in _messages(errs), errs


# ---------------------------------------------------------------------------
# per-track 形状 / truth 单轨缺口 / 旧 legacy 兼容
# ---------------------------------------------------------------------------


def test_track_shape_and_multi_scope_truth_gap_are_explicit() -> None:
    expected, truth, _ = _load("P/kletka")
    assert _errors(expected, truth) == []

    def errors_after(mutate: Any) -> list[str]:
        candidate = copy.deepcopy(expected)
        mutate(candidate)
        return _errors(candidate, truth)

    # tracks 空 / 缺 staves / 缺字段 / 非法 staff / track 空 / 重复 track / 重复 scope。
    errs = errors_after(lambda item: item["meta"].update({"tracks": []}))
    assert "meta.tracks 必须是非空 list" in _messages(errs), errs
    errs = errors_after(lambda item: item["meta"]["tracks"][0].pop("staves"))
    assert "meta.tracks[0].staves 必须是非空 list" in _messages(errs), errs
    errs = errors_after(lambda item: _staff(item).pop("clef"))
    assert "缺字段 clef" in _messages(errs), errs
    errs = errors_after(lambda item: _staff(item).update({"staff": "x"}))
    assert "meta.tracks[0].staves[0].staff 必须是非负整数" in _messages(errs), errs
    errs = errors_after(lambda item: item["meta"]["tracks"][0].update({"track": ""}))
    assert "meta.tracks[0].track 必须是非空字符串" in _messages(errs), errs
    errs = errors_after(lambda item: item["meta"]["tracks"].append(
        copy.deepcopy(item["meta"]["tracks"][0])))
    assert "meta.tracks track 'bass' 重复" in _messages(errs), errs
    errs = errors_after(lambda item: item["meta"]["tracks"][0]["staves"].append(
        copy.deepcopy(_staff(item))))
    assert "meta scope track=bass staff=0 重复" in _messages(errs), errs

    # 多 track/多 staff：truth.py 当前单轨 → 显式 gap 错误，不把第二轨当已验证。
    def add_vocal(item: dict[str, Any]) -> None:
        item["meta"]["tracks"].append({
            "track": "vocal", "staves": [{
                "staff": 0, "clef": "treble", "key": {"fifths": 0, "major": True},
                "clef_changes": [], "key_changes": []}]})

    errs = errors_after(add_vocal)
    assert len(errs) == 1, errs
    assert "expected meta 有 2 个 track/staff scope，但 truth 仅 1 轨" in errs[0]
    assert "多轨 truth 对齐缺口显式" in errs[0]
    # truth 实际多轨时，缺口信息带上总轨数（loader 仍只读 track 0）。
    multi_track_truth = replace(truth, track_count=3)
    candidate = copy.deepcopy(expected)
    add_vocal(candidate)
    errs = _errors(candidate, multi_track_truth)
    assert "truth 共 3 轨，loader 只读 track 0" in _messages(errs), errs

    def add_second_staff(item: dict[str, Any]) -> None:
        second = copy.deepcopy(_staff(item))
        second["staff"] = 1
        item["meta"]["tracks"][0]["staves"].append(second)

    errs = errors_after(add_second_staff)
    assert "expected meta 有 2 个 track/staff scope，但 truth 仅 1 轨" in _messages(errs), errs


def test_legacy_global_expected_meta_still_validates_when_clean() -> None:
    expected, truth, _ = _load("P/kletka")
    staff = _staff(expected)
    legacy = copy.deepcopy(expected)
    legacy_meta = {
        "clef": staff["clef"], "key": copy.deepcopy(staff["key"]),
        "time_signatures": copy.deepcopy(expected["meta"]["time_signatures"]),
        "clef_changes": copy.deepcopy(staff["clef_changes"]),
        "key_changes": copy.deepcopy(staff["key_changes"]),
        "string_count": expected["meta"]["string_count"],
    }
    legacy["meta"] = legacy_meta
    assert _errors(legacy, truth) == []
    # 旧格式但 key_changes 仍含 m1 初始声明 → 必须报，不能因 legacy 兼容静默接受。
    dirty = copy.deepcopy(legacy)
    dirty["meta"]["key_changes"] = [{"measure": 1, "fifths": -2, "major": True}]
    errs = _errors(dirty, truth)
    assert "key_changes 含 1 条 measure=1 初始声明" in _messages(errs), errs
    # 旧格式缺 key → 也必须报（truth 首调已知）。
    missing = copy.deepcopy(legacy)
    missing["meta"].pop("key")
    errs = _errors(missing, truth)
    assert "expected 未提供 key，truth 首调 fifths=-2" in _messages(errs), errs
