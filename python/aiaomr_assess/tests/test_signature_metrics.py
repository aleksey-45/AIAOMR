"""T03 谱号/调号/拍号子项测试。

覆盖：clef_ok/key_ok/time_ok 拆分与合并 gate 兼容、key unknown≠0、major 不评、
全部 key_changes/clef_changes、courtesy 不算 change、缺测/多余/顺序/重复、
逐 staff/track 对齐与旧全局 fallback、P/V gate、report/C6/gate_summary 展示。
"""
from __future__ import annotations

from pathlib import Path
from typing import Any

from aiaomr_assess.core.signature_meta import compare_signature_meta
from aiaomr_assess.report import report as report_mod
from aiaomr_assess.report import report_c6
from aiaomr_assess.skeleton import skeleton as skeleton_mod
from aiaomr_assess.skeleton.skeleton_dump import SkeletonDump
from conftest import report_envelope

TIME_44 = [{"measure": 1, "beats": 4, "beat_type": 4}]


def _dump(meta: dict[str, Any], *, wired: bool = True) -> SkeletonDump:
    return SkeletonDump(dump_dir=Path("."), raw={}, systems=[], measures=[], meta=meta,
                        warnings=[], wired={"clef_key_time": wired}, pending=[])


def _expected(meta: dict[str, Any]) -> dict[str, Any]:
    return {"meta": meta}


def _legacy_meta(*, clef: str = "bass", key: Any = None, times: Any = TIME_44,
                 clef_changes: list[dict[str, Any]] | None = None,
                 key_changes: list[dict[str, Any]] | None = None) -> dict[str, Any]:
    if key is None:
        key = {"fifths": -2, "major": True}
    return {"clef": clef, "key": key, "time_signatures": times,
            "clef_changes": clef_changes if clef_changes is not None else [],
            "key_changes": key_changes if key_changes is not None else []}


def _metrics(expected_meta: dict[str, Any], actual_meta: dict[str, Any], *,
             gate: bool = True) -> dict[str, dict[str, Any]]:
    return skeleton_mod._signature_metrics(
        _dump(actual_meta), _expected(expected_meta), gate=gate)


def _track(track: str, *, clef: str, fifths: int, staff: int = 0,
           clef_changes: list[dict[str, Any]] | None = None,
           key_changes: list[dict[str, Any]] | None = None) -> dict[str, Any]:
    return {"track": track, "staves": [{
        "staff": staff, "clef": clef, "key": {"fifths": fifths, "major": True},
        "clef_changes": clef_changes or [], "key_changes": key_changes or [],
    }]}


# ---------------------------------------------------------------------------
# 拆分 / 合并 gate / 旧全局 fallback
# ---------------------------------------------------------------------------


def test_legacy_global_meta_splits_clef_key_time_and_keeps_merged_gate() -> None:
    meta = _legacy_meta(key_changes=[{"measure": 33, "fifths": 2, "major": True}])
    # 旧全局 meta 只含确定值；actual 与 expected 完全一致。
    metrics = _metrics(meta, {**meta})
    assert set(metrics) == {"clef_ok", "key_ok", "time_ok", "clef_changes",
                            "key_changes", "clef_key_time_ok"}
    for name in ("clef_ok", "key_ok", "time_ok", "clef_changes", "key_changes",
                 "clef_key_time_ok"):
        assert metrics[name]["status"] == "pass", (name, metrics[name])
    for name in ("clef_ok", "key_ok", "time_ok", "clef_key_time_ok"):
        assert metrics[name]["gate"] is True, name
    for name in ("clef_changes", "key_changes"):
        assert metrics[name]["gate"] is False, name
    assert metrics["clef_ok"]["actual"] == [{"clef": "bass"}]
    assert metrics["key_ok"]["actual"] == [{"fifths": -2}]
    assert metrics["key_ok"]["expected"] == [{"fifths": -2}]
    assert metrics["clef_key_time_ok"]["submetrics"] == {
        "clef_ok": "pass", "key_ok": "pass", "time_ok": "pass"}
    assert metrics["clef_key_time_ok"]["scope_mode"] == "legacy"
    # 兼容入口仍只返回合并 metric，行为与旧测试一致。
    only = skeleton_mod._clef_key_time_ok(_dump({**meta}), _expected(meta))
    assert only["status"] == "pass" and only["gate"] is True


def test_mismatch_splits_which_subitem_fails_and_p_v_gate() -> None:
    expected = _legacy_meta(key={"fifths": -2, "major": True}, key_changes=[])
    actual = _legacy_meta(clef="treble", key={"fifths": 0, "major": True}, key_changes=[])
    p_metrics = _metrics(expected, actual, gate=True)
    assert p_metrics["clef_ok"]["status"] == "fail"
    assert p_metrics["key_ok"]["status"] == "fail"
    assert p_metrics["time_ok"]["status"] == "pass"
    assert p_metrics["clef_changes"]["status"] == "pass"
    assert p_metrics["clef_ok"]["gate"] is True and p_metrics["key_ok"]["gate"] is True
    assert p_metrics["clef_key_time_ok"]["status"] == "fail"
    assert p_metrics["clef_key_time_ok"]["gate"] is True
    assert "clef_ok=fail" in p_metrics["clef_key_time_ok"]["detail"]
    assert "key_ok=fail" in p_metrics["clef_key_time_ok"]["detail"]
    assert "time_ok=pass" in p_metrics["clef_key_time_ok"]["detail"]
    # V / 非 P：只记录，status 仍如实 fail，但 gate=False。
    v_metrics = _metrics(expected, actual, gate=False)
    for name, metric in v_metrics.items():
        assert metric["gate"] is False, name
    assert v_metrics["clef_ok"]["status"] == "fail"
    assert v_metrics["key_ok"]["status"] == "fail"
    assert v_metrics["clef_key_time_ok"]["status"] == "fail"
    assert "非 P class" in v_metrics["clef_key_time_ok"]["detail"]


def test_unwired_meta_is_pending_and_gates_follow_class() -> None:
    expected = _legacy_meta()
    dump = _dump({}, wired=False)
    p_metrics = skeleton_mod._signature_metrics(dump, _expected(expected), gate=True)
    for name in ("clef_ok", "key_ok", "time_ok", "clef_key_time_ok"):
        assert p_metrics[name]["status"] == "pending"
        assert p_metrics[name]["gate"] is True
    for name in ("clef_changes", "key_changes"):
        assert p_metrics[name]["status"] == "pending"
        assert p_metrics[name]["gate"] is False
    v_metrics = skeleton_mod._signature_metrics(dump, _expected(expected), gate=False)
    assert all(metric["gate"] is False for metric in v_metrics.values())
    assert v_metrics["clef_key_time_ok"]["status"] == "pending"


# ---------------------------------------------------------------------------
# key：major 不评；unknown≠0；全部 key_changes
# ---------------------------------------------------------------------------


def test_major_not_scored_and_initial_key_declaration_not_a_change() -> None:
    # 生产端 major 恒 true；moujiki truth major=false，但 key_ok 只比 fifths。
    expected = _legacy_meta(key={"fifths": 0, "major": False},
                            key_changes=[{"measure": 1, "fifths": 0, "major": False}])
    actual = _legacy_meta(key={"fifths": 0, "major": True}, key_changes=[])
    metrics = _metrics(expected, actual)
    assert metrics["key_ok"]["status"] == "pass", metrics["key_ok"]["detail"]
    assert metrics["key_changes"]["status"] == "pass"
    # measure=1 等于初始生效值的旧 expected 条目是初始声明，已归一化。
    assert metrics["key_changes"]["initial_ignored"] == {"expected": 1, "actual": 0}
    assert metrics["key_changes"]["actual"] == []
    assert metrics["clef_key_time_ok"]["status"] == "pass"


def test_key_unknown_is_distinct_from_zero() -> None:
    # expected=0（C/Am）、actual=unknown：不能把 unknown 当 0 通过。
    expected = _legacy_meta(key={"fifths": 0, "major": True}, key_changes=[])
    actual = _legacy_meta(key=None, key_changes=[])
    actual["key"] = None
    metrics = _metrics(expected, actual)
    assert metrics["key_ok"]["status"] == "fail"
    assert metrics["key_ok"]["actual"] == [{"fifths": "unknown"}]
    assert metrics["key_ok"]["expected"] == [{"fifths": 0}]
    assert "actual=unknown" in metrics["key_ok"]["detail"]
    assert metrics["key_changes"]["status"] == "pass"
    # expected 显式 unknown、actual=0：同样失败，而不是 unknown==0。
    expected["key"] = None
    actual["key"] = {"fifths": 0, "major": True}
    metrics = _metrics(expected, actual)
    assert metrics["key_ok"]["status"] == "fail"
    assert "expected=unknown" in metrics["key_ok"]["detail"]
    assert metrics["key_ok"]["actual"] == [{"fifths": 0}]
    # 两边都 unknown 才匹配。
    actual["key"] = None
    metrics = _metrics(expected, actual)
    assert metrics["key_ok"]["status"] == "pass"
    # 旧 expected 缺 key 字段 = 未冻结：不检查首调（旧行为），不伪造 0/unknown。
    legacy_missing = {"clef": "bass", "time_signatures": TIME_44,
                      "clef_changes": [], "key_changes": []}
    metrics = _metrics(legacy_missing, _legacy_meta(key={"fifths": 5, "major": True},
                                                    key_changes=[]))
    assert metrics["key_ok"]["status"] == "pass"
    assert metrics["key_ok"]["total"] == 0
    assert metrics["key_ok"]["expected"] == [{"fifths": "not_frozen"}]


def test_all_key_changes_are_checked_with_missing_extra_order_duplicate() -> None:
    key_changes = [{"measure": 1, "fifths": -4, "major": True},
                   {"measure": 33, "fifths": 2, "major": True},
                   {"measure": 69, "fifths": -4, "major": True}]
    expected = _legacy_meta(key={"fifths": -4, "major": True}, key_changes=key_changes)
    actual = _legacy_meta(key={"fifths": -4, "major": True},
                          key_changes=key_changes[1:])
    metrics = _metrics(expected, actual)
    assert metrics["key_ok"]["status"] == "pass", metrics["key_ok"]["detail"]
    assert metrics["key_changes"]["matched"] == 2
    assert metrics["key_changes"]["total"] == 2
    # 缺测：actual 少一个后续换调 → key_ok 与 key_changes 都失败。
    missing_actual = _legacy_meta(key={"fifths": -4, "major": True},
                                  key_changes=key_changes[1:2])
    metrics = _metrics(expected, missing_actual)
    assert metrics["key_changes"]["status"] == "fail"
    assert metrics["key_ok"]["status"] == "fail"
    assert metrics["key_changes"]["missing"] == [{"measure": 69, "fifths": -4}]
    assert "missing=" in metrics["key_changes"]["detail"]
    # 多余：truth 无换调，actual 多报一个。
    extra_actual = _legacy_meta(key={"fifths": -4, "major": True},
                                key_changes=key_changes[1:] + [
                                    {"measure": 80, "fifths": 0, "major": True}])
    metrics = _metrics(expected, extra_actual)
    assert metrics["key_changes"]["extra"] == [{"measure": 80, "fifths": 0}]
    assert metrics["key_changes"]["status"] == "fail"
    assert metrics["key_ok"]["status"] == "fail"
    # 顺序：同一多重集但 measure 逆序 → order fail，而不是只按集合比。
    reversed_actual = _legacy_meta(key={"fifths": -4, "major": True},
                                   key_changes=[key_changes[2], key_changes[1]])
    metrics = _metrics(expected, reversed_actual)
    assert metrics["key_changes"]["missing"] == []
    assert metrics["key_changes"]["extra"] == []
    assert metrics["key_changes"]["order_ok"] is False
    assert metrics["key_changes"]["status"] == "fail"
    assert "order_mismatch" in metrics["key_changes"]["detail"]
    # 重复：同一 measure 出现两次 → duplicate fail。
    duplicate_actual = _legacy_meta(
        key={"fifths": -4, "major": True},
        key_changes=[key_changes[1], key_changes[1], key_changes[2]])
    metrics = _metrics(expected, duplicate_actual)
    assert metrics["key_changes"]["duplicates"] == [33]
    assert metrics["key_changes"]["status"] == "fail"
    # 冗余：后续再报与当前生效值相同的换调（courtesy 未标记）→ redundant fail。
    redundant_actual = _legacy_meta(
        key={"fifths": -4, "major": True},
        key_changes=[key_changes[1], {"measure": 40, "fifths": 2, "major": True},
                     key_changes[2]])
    metrics = _metrics(expected, redundant_actual)
    assert metrics["key_changes"]["redundant"] == [{"measure": 40, "fifths": 2}]
    assert metrics["key_changes"]["extra"] == [{"measure": 40, "fifths": 2}]
    assert metrics["key_changes"]["status"] == "fail"
    # 初始声明与初值冲突（measure=1 fifths=2，而初值 -4）→ 失败。
    conflict_actual = _legacy_meta(
        key={"fifths": -4, "major": True},
        key_changes=[{"measure": 1, "fifths": 2, "major": True}, key_changes[1],
                     key_changes[2]])
    metrics = _metrics(expected, conflict_actual)
    assert metrics["key_changes"]["base_conflicts"]
    assert metrics["key_changes"]["status"] == "fail"


def test_key_change_to_zero_passes_but_unknown_change_does_not_equal_zero() -> None:
    expected = _legacy_meta(key={"fifths": -4, "major": True},
                            key_changes=[{"measure": 178, "fifths": 0, "major": True}])
    actual_zero = _legacy_meta(key={"fifths": -4, "major": True},
                               key_changes=[{"measure": 178, "fifths": 0, "major": True}])
    assert _metrics(expected, actual_zero)["key_changes"]["status"] == "pass"
    actual_unknown = _legacy_meta(key={"fifths": -4, "major": True},
                                  key_changes=[{"measure": 178}])
    metrics = _metrics(expected, actual_unknown)
    assert metrics["key_changes"]["status"] == "fail"
    assert metrics["key_changes"]["actual"] == [{"measure": 178, "fifths": "unknown"}]
    assert metrics["key_changes"]["missing"] == [{"measure": 178, "fifths": 0}]
    assert metrics["key_changes"]["extra"] == [{"measure": 178, "fifths": "unknown"}]


def test_courtesy_is_not_a_change_for_key_and_clef() -> None:
    expected = _legacy_meta(
        key={"fifths": -4, "major": True},
        key_changes=[{"measure": 33, "fifths": 2, "major": True}],
        clef_changes=[{"measure": 12, "clef": "treble"}])
    actual = _legacy_meta(
        key={"fifths": -4, "major": True},
        key_changes=[{"measure": 33, "fifths": 2, "major": True},
                     {"measure": 40, "fifths": 2, "major": True, "courtesy": True},
                     {"measure": 41, "fifths": -4, "major": True,
                      "source": "courtesy_key"}],
        clef_changes=[{"measure": 12, "clef": "treble"},
                      {"measure": 20, "clef": "bass", "source": "courtesy_clef"}])
    metrics = _metrics(expected, actual)
    assert metrics["key_changes"]["status"] == "pass", metrics["key_changes"]["detail"]
    assert metrics["clef_changes"]["status"] == "pass", metrics["clef_changes"]["detail"]
    assert metrics["key_changes"]["courtesy_ignored"] == {"expected": 0, "actual": 2}
    assert metrics["clef_changes"]["courtesy_ignored"] == {"expected": 0, "actual": 1}
    assert metrics["key_ok"]["status"] == "pass"
    assert metrics["clef_ok"]["status"] == "pass"


# ---------------------------------------------------------------------------
# clef / time
# ---------------------------------------------------------------------------


def test_clef_changes_checked_all_and_unknown_clef_named() -> None:
    expected = _legacy_meta(clef_changes=[{"measure": 10, "clef": "treble"},
                                          {"measure": 50, "clef": "bass"}])
    actual = _legacy_meta(clef_changes=[{"measure": 10, "clef": "treble"}])
    metrics = _metrics(expected, actual)
    assert metrics["clef_ok"]["status"] == "fail"
    assert metrics["clef_changes"]["missing"] == [{"measure": 50, "clef": "bass"}]
    assert metrics["clef_changes"]["status"] == "fail"
    # 未知谱号不是 bass/treble 的别名；有效谱号 unknown 与 expected treble 不等。
    actual_unknown = _legacy_meta(clef="unknown", clef_changes=[
        {"measure": 10, "clef": "unknown"}])
    metrics = _metrics(expected, actual_unknown)
    assert metrics["clef_ok"]["status"] == "fail"
    assert metrics["clef_changes"]["extra"] == [{"measure": 10, "clef": "unknown"}]
    # 期望的空变化列表下，多出的 change 是 extra，不会被静默忽略。
    baseline = _legacy_meta(clef_changes=[])
    extra_actual = _legacy_meta(clef_changes=[{"measure": 7, "clef": "treble"}])
    metrics = _metrics(baseline, extra_actual)
    assert metrics["clef_changes"]["extra"] == [{"measure": 7, "clef": "treble"}]
    assert metrics["clef_changes"]["status"] == "fail"
    assert metrics["clef_ok"]["status"] == "fail"


def test_time_compares_all_shared_entries_not_only_first() -> None:
    times = [{"measure": 1, "beats": 4, "beat_type": 4},
             {"measure": 108, "beats": 2, "beat_type": 4},
             {"measure": 109, "beats": 4, "beat_type": 4}]
    expected = _legacy_meta(times=times)
    metrics = _metrics(expected, _legacy_meta(times=times))
    assert metrics["time_ok"]["status"] == "pass"
    assert metrics["time_ok"]["matched"] == 3 and metrics["time_ok"]["total"] == 3
    # 旧实现只比第一条；现在后两条缺测/错误/顺序/多余都必须失败。
    metrics = _metrics(expected, _legacy_meta(times=times[:1]))
    assert metrics["time_ok"]["status"] == "fail"
    assert metrics["time_ok"]["missing"] == [
        {"measure": 108, "beats": 2, "beat_type": 4},
        {"measure": 109, "beats": 4, "beat_type": 4}]
    wrong_second = [times[0], {"measure": 108, "beats": 6, "beat_type": 8}, times[2]]
    metrics = _metrics(expected, _legacy_meta(times=wrong_second))
    assert metrics["time_ok"]["status"] == "fail"
    assert metrics["time_ok"]["missing"] == [{"measure": 108, "beats": 2, "beat_type": 4}]
    assert metrics["time_ok"]["extra"] == [{"measure": 108, "beats": 6, "beat_type": 8}]
    metrics = _metrics(expected, _legacy_meta(times=[times[0], times[2], times[1]]))
    assert metrics["time_ok"]["status"] == "fail"
    assert metrics["time_ok"]["order_ok"] is False
    assert "order_mismatch" in metrics["time_ok"]["detail"]
    extra_time = times + [{"measure": 120, "beats": 3, "beat_type": 4}]
    metrics = _metrics(expected, _legacy_meta(times=extra_time))
    assert metrics["time_ok"]["status"] == "fail"
    assert metrics["time_ok"]["extra"] == [{"measure": 120, "beats": 3, "beat_type": 4}]
    # courtesy 时间记录不算 change（source=courtesy 的终止提醒）。
    courtesy_time = times + [{"measure": 131, "beats": 4, "beat_type": 4,
                              "source": "courtesy"}]
    metrics = _metrics(expected, _legacy_meta(times=courtesy_time))
    assert metrics["time_ok"]["status"] == "pass"
    # expected 无 time_signatures 字段：未冻结，不比较（旧行为），不是伪造通过零条。
    expected_unfrozen = {"clef": "bass", "key": {"fifths": -2, "major": True},
                         "clef_changes": [], "key_changes": []}
    metrics = _metrics(expected_unfrozen, _legacy_meta(times=times))
    assert metrics["time_ok"]["status"] == "pass"
    assert metrics["time_ok"]["checked"] is False
    assert metrics["time_ok"]["total"] == 0


# ---------------------------------------------------------------------------
# 逐 staff/track 对齐 + 旧全局 fallback
# ---------------------------------------------------------------------------


def test_per_track_aligns_by_track_id_and_staff_not_order_or_instrument() -> None:
    expected_meta = {
        "tracks": [
            _track("bass", clef="bass", fifths=-2,
                   key_changes=[{"measure": 50, "fifths": 0}]),
            _track("vocal", clef="treble", fifths=0),
        ],
        "time_signatures": TIME_44,
    }
    # actual tracks 顺序相反：按 (track,staff) 对齐，仍 pass。
    actual_meta = {
        "tracks": [
            _track("vocal", clef="treble", fifths=0),
            _track("bass", clef="bass", fifths=-2,
                   key_changes=[{"measure": 50, "fifths": 0}]),
        ],
        "time_signatures": TIME_44,
    }
    metrics = _metrics(expected_meta, actual_meta)
    assert metrics["clef_ok"]["status"] == "pass", metrics["clef_ok"]["detail"]
    assert metrics["key_ok"]["status"] == "pass", metrics["key_ok"]["detail"]
    assert metrics["key_changes"]["status"] == "pass", metrics["key_changes"]["detail"]
    assert metrics["time_ok"]["status"] == "pass"
    assert metrics["clef_ok"]["matched"] == 2 and metrics["clef_ok"]["total"] == 2
    assert metrics["key_ok"]["matched"] == 2
    assert metrics["clef_ok"]["actual"] == [
        {"track": "vocal", "staff": 0, "clef": "treble"},
        {"track": "bass", "staff": 0, "clef": "bass"}]
    assert metrics["key_changes"]["actual"] == [
        {"measure": 50, "fifths": 0, "scope": "track=bass staff=0"}]

    # 只改 vocal 的 key（0 → unknown）：clef_ok 仍 pass，key_ok fail。
    bad = {
        "tracks": [
            _track("bass", clef="bass", fifths=-2,
                   key_changes=[{"measure": 50, "fifths": 0}]),
            _track("vocal", clef="treble", fifths=0),
        ],
        "time_signatures": TIME_44,
    }
    bad["tracks"][1]["staves"][0]["key"] = {"fifths": "unknown"}
    metrics = _metrics(expected_meta, bad)
    assert metrics["clef_ok"]["status"] == "pass"
    assert metrics["key_ok"]["status"] == "fail"
    assert metrics["key_ok"]["matched"] == 1
    assert "track=vocal staff=0" in metrics["key_ok"]["detail"]
    assert "actual=unknown" in metrics["key_ok"]["detail"]

    # 缺轨 / 多轨 / 重复 scope 都不静默通过。
    missing = {**actual_meta, "tracks": [actual_meta["tracks"][0]]}
    metrics = _metrics(expected_meta, missing)
    assert metrics["clef_ok"]["status"] == "fail"
    assert metrics["key_ok"]["status"] == "fail"
    assert "missing scope track=bass staff=0" in metrics["clef_ok"]["detail"]
    extra = {**actual_meta,
             "tracks": actual_meta["tracks"] + [_track("drums", clef="bass", fifths=0)]}
    metrics = _metrics(expected_meta, extra)
    assert metrics["clef_ok"]["status"] == "fail"
    assert "extra scope track=drums staff=0" in metrics["clef_ok"]["detail"]
    duplicate = {**actual_meta,
                 "tracks": actual_meta["tracks"] + [actual_meta["tracks"][1]]}
    metrics = _metrics(expected_meta, duplicate)
    assert metrics["clef_ok"]["status"] == "fail"
    assert "duplicate actual scope track=bass staff=0" in metrics["clef_ok"]["detail"]

    # bass 的变化缺失：key_changes missing 带 scope，key_ok fail。
    no_change = {
        "tracks": [
            _track("bass", clef="bass", fifths=-2),
            _track("vocal", clef="treble", fifths=0),
        ],
        "time_signatures": TIME_44,
    }
    metrics = _metrics(expected_meta, no_change)
    assert metrics["key_changes"]["status"] == "fail"
    assert metrics["key_changes"]["missing"] == [
        {"measure": 50, "fifths": 0, "scope": "track=bass staff=0"}]
    assert metrics["key_ok"]["status"] == "fail"


def test_piano_two_staves_are_compared_independently() -> None:
    expected_meta = {"tracks": [{
        "track": "piano", "staves": [
            {"staff": 0, "clef": "treble", "key": {"fifths": 1},
             "clef_changes": [], "key_changes": []},
            {"staff": 1, "clef": "bass", "key": {"fifths": 1},
             "clef_changes": [], "key_changes": []},
        ]}], "time_signatures": TIME_44}
    actual_meta = {"tracks": [{
        "track": "piano", "staves": [
            {"staff": 0, "clef": "treble", "key": {"fifths": 1},
             "clef_changes": [], "key_changes": []},
            {"staff": 1, "clef": "bass", "key": {"fifths": 1},
             "clef_changes": [], "key_changes": []},
        ]}], "time_signatures": TIME_44}
    metrics = _metrics(expected_meta, actual_meta)
    assert metrics["clef_ok"]["status"] == "pass" and metrics["clef_ok"]["matched"] == 2
    assert metrics["key_ok"]["status"] == "pass" and metrics["key_ok"]["matched"] == 2
    # 两个 staff 的 clef 互换 → 两个 scope 都报 mismatch。
    swapped = {"tracks": [{"track": "piano", "staves": [
        dict(actual_meta["tracks"][0]["staves"][1], staff=0),
        dict(actual_meta["tracks"][0]["staves"][0], staff=1),
    ]}], "time_signatures": TIME_44}
    metrics = _metrics(expected_meta, swapped)
    assert metrics["clef_ok"]["status"] == "fail"
    assert metrics["clef_ok"]["matched"] == 0
    assert "track=piano staff=0" in metrics["clef_ok"]["detail"]
    assert "track=piano staff=1" in metrics["clef_ok"]["detail"]


def test_single_scope_cross_schema_compat_and_multi_scope_pending_for_t30() -> None:
    # 旧 expected 全局 + T23 新 dump 单 track 单 staff → 按单轨等价比。
    expected = _legacy_meta(key={"fifths": -2, "major": True},
                            key_changes=[{"measure": 33, "fifths": 2, "major": True}])
    actual = {"tracks": [_track("bass", clef="bass", fifths=-2,
                                key_changes=[{"measure": 33, "fifths": 2}])],
              "time_signatures": TIME_44}
    metrics = _metrics(expected, actual)
    assert metrics["clef_ok"]["status"] == "pass", metrics["clef_ok"]["detail"]
    assert metrics["key_ok"]["status"] == "pass", metrics["key_ok"]["detail"]
    assert metrics["key_changes"]["status"] == "pass", metrics["key_changes"]["detail"]
    assert metrics["clef_ok"]["scope_mode"] == "single_scope_compat"
    # 反向：expected 已迁 per-track 单 scope，旧 actual 全局 → 同样可单轨兼容。
    reverse = _metrics({"tracks": [_track("bass", clef="bass", fifths=-2,
                                         key_changes=[{"measure": 33, "fifths": 2}])],
                        "time_signatures": TIME_44},
                       {"clef": "bass", "key": {"fifths": -2, "major": True},
                        "clef_changes": [], "key_changes": [
                            {"measure": 33, "fifths": 2}],
                        "time_signatures": TIME_44})
    assert reverse["clef_ok"]["status"] == "pass"
    assert reverse["key_ok"]["status"] == "pass"
    assert reverse["key_changes"]["status"] == "pass"
    # 多 track actual 对旧全局 expected：不能验证 → pending，明确指向 T30，不静默通过。
    multi_actual = {"tracks": [_track("bass", clef="bass", fifths=-2),
                               _track("vocal", clef="treble", fifths=0)],
                    "time_signatures": TIME_44}
    metrics = _metrics(expected, multi_actual)
    assert metrics["clef_ok"]["status"] == "pending"
    assert metrics["key_ok"]["status"] == "pending"
    assert metrics["clef_changes"]["status"] == "pending"
    assert metrics["key_changes"]["status"] == "pending"
    assert "T30" in metrics["clef_ok"]["detail"]
    assert metrics["clef_ok"]["gate"] is True
    assert metrics["time_ok"]["status"] == "pass"
    assert metrics["clef_key_time_ok"]["status"] == "pending"
    assert metrics["clef_key_time_ok"]["gate"] is True
    # 多 track expected 对旧全局 actual：同样 pending。
    multi_expected = {"tracks": [_track("bass", clef="bass", fifths=-2),
                                 _track("vocal", clef="treble", fifths=0)],
                      "time_signatures": TIME_44}
    legacy_actual = _legacy_meta(key={"fifths": -2, "major": True}, key_changes=[])
    metrics = _metrics(multi_expected, legacy_actual)
    assert metrics["clef_ok"]["status"] == "pending"
    assert metrics["key_ok"]["status"] == "pending"
    assert "T30" in metrics["key_ok"]["detail"]


def test_compare_signature_meta_pure_interface() -> None:
    result = compare_signature_meta(
        {"clef": "bass", "key": {"fifths": 0}, "time_signatures": TIME_44,
         "clef_changes": [], "key_changes": []},
        {"clef": "bass", "key": {"fifths": 0, "major": True},
         "time_signatures": TIME_44, "clef_changes": [], "key_changes": []})
    assert result["mode"] == "legacy"
    assert result["clef"]["status"] == "pass"
    assert result["key"]["status"] == "pass"
    assert result["time"]["status"] == "pass"


# ---------------------------------------------------------------------------
# report / C6 / gate_summary 展示
# ---------------------------------------------------------------------------


def test_report_markdown_and_c6_show_signature_submetrics_and_gate_summary() -> None:
    expected = _legacy_meta(
        key={"fifths": -2, "major": True},
        key_changes=[{"measure": 33, "fifths": 2, "major": True},
                     {"measure": 69, "fifths": -4, "major": True}],
        clef_changes=[])
    actual = _legacy_meta(clef="bass", key={"fifths": -2, "major": True},
                          key_changes=[{"measure": 33, "fifths": 2, "major": True}])
    metrics = _metrics(expected, actual, gate=True)
    # key_ok fail 由 key_changes missing 引起；其他子项 pass，合并 gate fail。
    assert metrics["clef_ok"]["status"] == "pass"
    assert metrics["key_ok"]["status"] == "fail"
    assert metrics["time_ok"]["status"] == "pass"
    assert metrics["clef_changes"]["status"] == "pass"
    assert metrics["key_changes"]["status"] == "fail"
    unit = {
        "id": "demo", "class": "P", "status": "fail", "mode": "skeleton",
        "dev_only": False, "exit_code": 0, "review_dir": "assessment/review/P/demo",
        "pages": 1, "source": {"kind": "scan"}, "metrics": metrics,
        "failures": ["key_ok: missing m69 fifths=-4", "clef_key_time_ok: key_ok=fail"],
        "warnings": [], "events": [],
    }
    gate_summary = {"units": 1, "pass": 0, "fail": 1, "pending": 0, "error": 0,
                    "dev_only": 0}
    report = report_envelope([unit], until="skeleton", gate_summary=gate_summary)
    report["summary"] = dict(gate_summary)
    report["until"] = "skeleton"
    contract = report_c6.derive_c6(report, root=Path("/nonexistent"))
    report["metric_contract"] = contract
    entry = contract["units"]["P/demo"]
    structure = entry["structure"]
    assert structure["clef"]["status"] == "pass"
    assert structure["clef"]["matched"] == 1 and structure["clef"]["total"] == 1
    assert structure["key"]["status"] == "fail"
    assert structure["time_signature"]["status"] == "pass"
    assert structure["time_signature"]["matched"] == 1
    assert structure["clef_changes"]["status"] == "pass"
    assert structure["key_changes"]["status"] == "fail"
    assert structure["key_changes"]["matched"] == 1
    assert structure["key_changes"]["total"] == 2
    assert structure["key_changes"]["missing"] == [
        {"measure": 69, "fifths": -4}]
    # 定义是契约的一部分（新增子项口径可复算）。
    for name in ("clef_ok", "key_ok", "time_ok", "clef_changes", "key_changes"):
        assert name in contract["definitions"]
    signature = contract["summary"]["structure"]
    assert signature["clef"]["units_pass"] == 1
    assert signature["key"]["units_pass"] == 0
    assert signature["key_changes"]["units_fail"] == 1
    assert signature["clef_changes"]["units_pass"] == 1
    # C6 verdict 的 gate_summary 仍是原报告口径，不被子项改写。
    assert contract["verdict"]["gate_summary"] == gate_summary
    assert contract["verdict"]["gate_counts"]["fail"] == 1

    text = report_mod.render_markdown(report)
    header = next(line for line in text.splitlines() if line.startswith("| class | id |"))
    assert "clef_key_time_ok" in header and "clef_ok | key_ok | time_ok" in header
    assert "clef_changes | key_changes" in header
    row = next(line for line in text.splitlines() if line.startswith("| P | demo |"))
    cells = [cell.strip() for cell in row.strip().strip("|").split("|")]
    assert len(cells) == 21, cells
    assert cells[9:15] == ["fail", "pass", "fail", "pass", "pass", "fail"], cells
    assert "### 谱号 / 调号 / 拍号子项" in text
    assert "| `P/demo` | 1/1 pass | 1/1 fail | 1/1 pass | 0/0 pass | 1/2 fail |" in text
    assert "签名子项 gate pass" in text
    assert "clef_ok=1/1，key_ok=0/1，time_ok=1/1，clef_changes=1/1，key_changes=0/1" in text
    assert "汇总：gate（降级前）pass=0 pending=0 fail=1 error=0" in text


def test_c6_signature_fields_are_na_for_old_report_without_submetrics() -> None:
    # 旧 report 只有合并 clef_key_time_ok：新字段 N/A，不伪造通过/0。
    unit = {
        "id": "old", "class": "P", "status": "pass", "mode": "skeleton",
        "dev_only": False, "exit_code": 0, "pages": 1, "warnings": [], "events": [],
        "metrics": {"clef_key_time_ok": {"status": "pass", "gate": True,
                                         "detail": "old combined"}},
    }
    report = report_envelope([unit], until="skeleton")
    report["until"] = "skeleton"
    contract = report_c6.derive_c6(report, root=Path("/nonexistent"))
    structure = contract["units"]["P/old"]["structure"]
    for name in ("clef", "key", "clef_changes", "key_changes"):
        assert structure[name]["status"] == "N/A", name
        assert structure[name].get("reason"), name
    # 合并口径仍可回填 time_signature（旧行为兼容）。
    assert structure["time_signature"]["status"] == "pass"
    assert "clef_key_time_ok" in structure["time_signature"]["source"]
