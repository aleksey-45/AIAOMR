"""谱号/调号/拍号 meta 归一化与比较（T03；旧全局 meta fallback + 逐 staff/track）。

口径（docs/plan/20261222_multistaff_clef_acc_plan.md §3.8）：

- clef：逐 staff/track 有效谱号 + 全部 clef_changes；
- key：写谱 key 的 fifths（不评 major 准确率；生产端 major 恒 true 是已知 limitation）
  + 全部 key_changes；
- time：shared 的全部 time 条目（含首值；按序比较，不只比第一条）；
- key unknown（meta.key 缺失/null/无合法 fifths）是独立状态，绝不等于 0（0=C/Am）；
- courtesy 记录（courtesy=true 或 source 含 courtesy）不是 change，不进比较；
- change 语义：measure 必须为整数且按序递增；同一 measure 重复、与生效值相同的冗余记录、
  与初始值冲突的 measure=1 声明都失败；缺测/多余按 (measure,value) 多重集报缺失/多余；
- measure=1 且等于初始生效值的记录是“初始声明”，不是 change（旧 expected 有些单元把
  首调也写进 key_changes；这里归一化掉；T30 已把 expected 清成纯 change 列表）。

新 schema（T23 产出 dump / T30 迁移 expected，两边同形）：

    meta.tracks = [{"track": "<TrackId>", "staves": [
        {"staff": 0, "clef": "bass", "key": {"fifths": -2, "major": true},
         "clef_changes": [{"measure": 12, "clef": "treble"}],
         "key_changes": [{"measure": 33, "fifths": 2}]},
        ...
    ]}, ...]

也接受等价的扁平 `meta.staves = [{"track": ..., "staff": ..., ...}]`。track 是显式
TrackId（不按 instrument），staff 是轨道内 0 起索引；对齐键 = (track, staff)，与列表顺序
无关。`time_signatures` 始终是顶层 shared 序列（不按轨各存真值）。TAB 不是轨道，不进 tracks。

兼容：两边都没有 tracks/staves 时用旧全局 meta（meta.clef/key/clef_changes/key_changes）。
一边 per-track 一边 legacy 且 per-track 侧只有一个 scope 时按单轨等价比（T23 落地到 T30
迁移之间的过渡）；多 scope 对旧全局无法验证，返回 pending 并注明 T30 需补 per-track
expected（不静默通过）。expected 的 legacy meta 缺 key 字段视为「未冻结」不检查首调
（旧行为），显式 "key": null 视为未知；per-track 的 staff 缺 key 字段按未知处理。
"""

from __future__ import annotations

from collections import Counter
from typing import Any

KEY_KNOWN = "known"
KEY_UNKNOWN = "unknown"
KEY_ABSENT = "absent"

STATUS_PASS = "pass"
STATUS_FAIL = "fail"
STATUS_PENDING = "pending"

_CHANGE_FIELD = {"key": "fifths", "clef": "clef"}


def _as_int(value: Any) -> int | None:
    if isinstance(value, bool) or not isinstance(value, int):
        return None
    return value


def normalize_clef(value: Any) -> str:
    """有效谱号/变化值：缺省一律 unknown；非法字符串保留原值以便报 mismatch。"""
    if value is None:
        return "unknown"
    text = str(value).strip().lower()
    return text or "unknown"


def read_key_state(mapping: dict[str, Any], *, expected: bool) -> tuple[str, int | None]:
    """读 meta key：KNOWN(fifths) / UNKNOWN / ABSENT；unknown 与 0 严格分开。

    expected 侧缺 "key" 字段 → ABSENT（未冻结，不检查首调）；显式 null/非法 → UNKNOWN。
    actual 侧缺字段/null/非法 → UNKNOWN（绝不落到 0）。
    """
    if not isinstance(mapping, dict) or "key" not in mapping:
        return (KEY_ABSENT, None) if expected else (KEY_UNKNOWN, None)
    value = mapping.get("key")
    if isinstance(value, dict):
        fifths = _as_int(value.get("fifths"))
        if fifths is not None and -7 <= fifths <= 7:
            return KEY_KNOWN, fifths
    return KEY_UNKNOWN, None


def is_courtesy_change(entry: Any) -> bool:
    """courtesy/终止提醒记录不是换调/换谱号；真实变化才进 change 序列。"""
    if not isinstance(entry, dict):
        return False
    if entry.get("courtesy") is True:
        return True
    source = str(entry.get("source") or "").strip().lower()
    if "courtesy" in source:
        return True
    return str(entry.get("kind") or "").strip().lower() == "courtesy"


def _change_value(kind: str, entry: dict[str, Any]) -> Any:
    if kind == "key":
        fifths = _as_int(entry.get("fifths"))
        return fifths if fifths is not None and -7 <= fifths <= 7 else "unknown"
    if kind == "clef":
        return normalize_clef(entry.get("clef"))
    raise ValueError(f"unknown change kind: {kind}")


def _change_base(kind: str, base: Any) -> tuple[Any, bool]:
    """返回 (用于初始声明比对的生效值, 是否做冲突检查)。"""
    if kind == "key":
        state, fifths = base
        if state == KEY_KNOWN:
            return fifths, True
        if state == KEY_UNKNOWN:
            return "unknown", True
        return "unknown", False
    if kind == "clef":
        return normalize_clef(base), True
    raise ValueError(f"unknown change kind: {kind}")


def normalize_change_events(kind: str, entries: Any, base: Any) -> dict[str, Any]:
    """把原始 change 列表规范化为纯变化序列，并给出语义失败项。

    base：key 为 read_key_state 的 (state, fifths)；clef 为生效谱号字符串。
    """
    base_value, check_conflict = _change_base(kind, base)
    raw: list[dict[str, Any]] = []
    courtesy = 0
    invalid = 0
    for entry in entries if isinstance(entries, list) else ():
        if not isinstance(entry, dict):
            invalid += 1
            continue
        if is_courtesy_change(entry):
            courtesy += 1
            continue
        raw.append({"measure": _as_int(entry.get("measure")),
                    "value": _change_value(kind, entry)})

    measures = [item["measure"] for item in raw]
    raw_order_ok = all(item is not None for item in measures) and all(
        measures[index] <= measures[index + 1] for index in range(len(measures) - 1))

    initial = 0
    base_conflicts: list[dict[str, Any]] = []
    kept: list[dict[str, Any]] = []
    for item in raw:
        measure = item["measure"]
        if measure is not None and measure <= 1:
            initial += 1
            if check_conflict and item["value"] != base_value:
                base_conflicts.append({"measure": measure, "base": base_value,
                                       "value": item["value"]})
            continue  # measure=1 是初始声明，不是 change
        kept.append(item)

    seen: Counter = Counter()
    duplicates: list[int] = []
    for item in raw:
        measure = item["measure"]
        if measure is None:
            continue
        seen[measure] += 1
        if seen[measure] == 2:
            duplicates.append(measure)

    redundant: list[dict[str, Any]] = []
    effective = base_value
    for item in kept:
        if item["value"] == effective:
            redundant.append(item)
        effective = item["value"]

    return {
        "items": kept, "courtesy_ignored": courtesy, "initial_ignored": initial,
        "invalid": invalid, "order_ok": raw_order_ok,
        "base_conflicts": base_conflicts, "duplicates": duplicates,
        "redundant": redundant,
    }


def normalize_time_entries(entries: Any) -> dict[str, Any]:
    """共享 time 条目规范化；courtesy 不算；全部条目按 (measure,beats,beat_type) 比较。"""
    items: list[dict[str, Any]] = []
    courtesy = 0
    invalid = 0
    for entry in entries if isinstance(entries, list) else ():
        if not isinstance(entry, dict):
            invalid += 1
            continue
        if is_courtesy_change(entry):
            courtesy += 1
            continue
        items.append({
            "measure": _as_int(entry.get("measure")),
            "beats": _as_int(entry.get("beats")),
            "beat_type": _as_int(entry.get("beat_type")),
        })
    measures = [item["measure"] for item in items]
    order_ok = all(item is not None for item in measures) and all(
        measures[index] <= measures[index + 1] for index in range(len(measures) - 1))
    seen: Counter = Counter()
    duplicates: list[int] = []
    for measure in measures:
        if measure is None:
            continue
        seen[measure] += 1
        if seen[measure] == 2:
            duplicates.append(measure)
    redundant: list[dict[str, Any]] = []
    previous: tuple[int, int] | None = None
    for item in items:
        value = (item["beats"], item["beat_type"])
        if previous is not None and value == previous:
            redundant.append(item)
        previous = value
    return {"items": items, "courtesy_ignored": courtesy, "invalid": invalid,
            "order_ok": order_ok, "duplicates": duplicates, "redundant": redundant}


def _identity_change(item: dict[str, Any]) -> tuple[Any, Any]:
    return item["measure"], item["value"]


def _identity_time(item: dict[str, Any]) -> tuple[Any, Any, Any]:
    return item["measure"], item["beats"], item["beat_type"]


def _compare_sequences(expected: list[dict[str, Any]], actual: list[dict[str, Any]],
                       identity: Any) -> dict[str, Any]:
    """按 (measure,value) 多重集给出 missing/extra；序列不等但多重集相同判 order。"""
    expected_ids = [identity(item) for item in expected]
    actual_ids = [identity(item) for item in actual]
    actual_left = Counter(actual_ids)
    missing: list[dict[str, Any]] = []
    matched = 0
    for item, ident in zip(expected, expected_ids):
        if actual_left[ident] > 0:
            actual_left[ident] -= 1
            matched += 1
        else:
            missing.append(item)
    expected_left = Counter(expected_ids)
    extra: list[dict[str, Any]] = []
    for item, ident in zip(actual, actual_ids):
        if expected_left[ident] > 0:
            expected_left[ident] -= 1
        else:
            extra.append(item)
    sequences_equal = expected_ids == actual_ids
    same_multiset = not missing and not extra
    order_ok = sequences_equal or not same_multiset
    return {"matched": matched, "total": len(expected), "missing": missing,
            "extra": extra, "sequences_equal": sequences_equal, "order_ok": order_ok}


def _change_json(kind: str, item: dict[str, Any], *, scope: str | None = None) -> dict[str, Any]:
    payload = {"measure": item["measure"], "fifths" if kind == "key" else "clef": item["value"]}
    if scope is not None:
        payload["scope"] = scope
    return payload


def _value_text(kind: str, value: Any) -> str:
    if kind == "key":
        return f"fifths={value}"
    return f"clef={value}"


def _change_problems(kind: str, result: dict[str, Any], scope: str | None) -> list[str]:
    prefix = f"{scope}: " if scope else ""
    problems: list[str] = []
    for conflict in result["base_conflicts"]:
        problems.append(
            f"{prefix}initial_declaration_conflict measure={conflict['measure']} "
            f"base={_value_text(kind, conflict['base'])} "
            f"value={_value_text(kind, conflict['value'])}")
    if result["invalid"]:
        problems.append(f"{prefix}invalid_change_entries={result['invalid']}")
    if result["duplicates"]:
        problems.append(f"{prefix}duplicate_measure={sorted(result['duplicates'])}")
    if result["redundant"]:
        problems.append(
            f"{prefix}redundant_change="
            + ",".join(f"m{item['measure']}:{_value_text(kind, item['value'])}"
                       for item in result["redundant"]))
    seq = result["sequence"]
    if not result["order_ok"] or not seq["order_ok"]:
        problems.append(f"{prefix}order_mismatch")
    if seq["missing"]:
        problems.append(
            f"{prefix}missing="
            + ",".join(f"m{item['measure']}:{_value_text(kind, item['value'])}"
                       for item in seq["missing"]))
    if seq["extra"]:
        problems.append(
            f"{prefix}extra="
            + ",".join(f"m{item['measure']}:{_value_text(kind, item['value'])}"
                       for item in seq["extra"]))
    return problems


def compare_change_lists(kind: str, expected_entries: Any, actual_entries: Any,
                         expected_base: Any, actual_base: Any,
                         *, scope: str | None = None) -> dict[str, Any]:
    """单个 staff/track scope 的 change 比较（expected/actual 各自按自己的 base 归一化）。"""
    expected = normalize_change_events(kind, expected_entries, expected_base)
    actual = normalize_change_events(kind, actual_entries, actual_base)
    seq = _compare_sequences(expected["items"], actual["items"], _identity_change)
    expected_result = dict(expected, sequence=seq)
    actual_result = dict(actual, sequence=seq)
    problems = list(dict.fromkeys(
        _change_problems(kind, expected_result, scope)
        + _change_problems(kind, actual_result, scope)))
    ok = (seq["sequences_equal"] and expected["order_ok"] and actual["order_ok"]
          and not expected["base_conflicts"] and not actual["base_conflicts"]
          and not expected["duplicates"] and not actual["duplicates"]
          and not expected["redundant"] and not actual["redundant"]
          and not expected["invalid"] and not actual["invalid"])
    return {
        "ok": ok, "status": STATUS_PASS if ok else STATUS_FAIL,
        "expected_items": expected["items"], "actual_items": actual["items"],
        "expected": [_change_json(kind, item, scope=scope) for item in expected["items"]],
        "actual": [_change_json(kind, item, scope=scope) for item in actual["items"]],
        "missing": [_change_json(kind, item, scope=scope) for item in seq["missing"]],
        "extra": [_change_json(kind, item, scope=scope) for item in seq["extra"]],
        "base_conflicts": expected["base_conflicts"] + actual["base_conflicts"],
        "duplicates": sorted(expected["duplicates"] + actual["duplicates"]),
        "redundant": expected["redundant"] + actual["redundant"],
        "order_ok": expected["order_ok"] and actual["order_ok"] and seq["order_ok"],
        "matched": seq["matched"], "total": seq["total"],
        "courtesy_ignored": {"expected": expected["courtesy_ignored"],
                             "actual": actual["courtesy_ignored"]},
        "initial_ignored": {"expected": expected["initial_ignored"],
                            "actual": actual["initial_ignored"]},
        "invalid": {"expected": expected["invalid"], "actual": actual["invalid"]},
        "problems": problems, "scope": scope,
        "_expected_order": expected["order_ok"], "_actual_order": actual["order_ok"],
    }


def normalize_scopes(meta: Any, *, expected: bool) -> dict[str, Any]:
    """把 meta 归一化为 scope 列表（legacy/global 或 tracks/staves 逐 staff）。"""
    meta_dict = meta if isinstance(meta, dict) else {}
    tracks = meta_dict.get("tracks")
    scopes: list[dict[str, Any]] = []
    duplicate_keys: list[str] = []
    mode = "legacy"
    if isinstance(tracks, list) and tracks:
        mode = "per_track"
        seen: set[tuple[str, int]] = set()
        for track_index, track in enumerate(tracks):
            if not isinstance(track, dict):
                continue
            track_id_raw = track.get("track", track.get("id"))
            track_id = "" if track_id_raw is None else str(track_id_raw)
            staves = track.get("staves")
            items = staves if isinstance(staves, list) and staves else [track]
            for staff_index, item in enumerate(items):
                if not isinstance(item, dict):
                    continue
                staff = _as_int(item.get("staff"))
                staff = staff_index if staff is None else staff
                scopes.append(_scope_from_item(item, track=track_id, staff=staff,
                                               expected=expected, per_track=True))
                key = (track_id, staff)
                if key in seen:
                    duplicate_keys.append(_scope_label(track_id, staff))
                else:
                    seen.add(key)
    else:
        staves = meta_dict.get("staves")
        if isinstance(staves, list) and staves:
            mode = "per_track"
            seen = set()
            for staff_index, item in enumerate(staves):
                if not isinstance(item, dict):
                    continue
                track_id = str(item.get("track", "") or "")
                staff = _as_int(item.get("staff"))
                staff = staff_index if staff is None else staff
                scopes.append(_scope_from_item(item, track=track_id, staff=staff,
                                               expected=expected, per_track=True))
                key = (track_id, staff)
                if key in seen:
                    duplicate_keys.append(_scope_label(track_id, staff))
                else:
                    seen.add(key)
        else:
            scopes.append(_scope_from_item(meta_dict, track="", staff=0,
                                           expected=expected, per_track=False))
    return {"mode": mode, "scopes": scopes, "duplicate_keys": duplicate_keys}


def _scope_from_item(item: dict[str, Any], *, track: str, staff: int, expected: bool,
                     per_track: bool) -> dict[str, Any]:
    key_state = read_key_state(item, expected=expected)
    if expected and per_track and key_state[0] == KEY_ABSENT:
        key_state = (KEY_UNKNOWN, None)  # per-track staff 缺 key 字段按未知，不静默跳过
    raw_key = item.get("key")
    key_major_present = isinstance(raw_key, dict) and "major" in raw_key
    return {
        "track": track, "staff": staff,
        "clef": normalize_clef(item.get("clef")),
        "key_state": key_state,
        "key_major": raw_key.get("major") if isinstance(raw_key, dict) else None,
        "key_major_present": key_major_present,
        "clef_changes": item.get("clef_changes") if isinstance(
            item.get("clef_changes"), list) else [],
        "key_changes": item.get("key_changes") if isinstance(
            item.get("key_changes"), list) else [],
    }


def _scope_label(track: str, staff: int) -> str:
    if track:
        return f"track={track} staff={staff}"
    return f"staff={staff}"


def _scope_key(scope: dict[str, Any]) -> str:
    return _scope_label(scope["track"], scope["staff"])


def _key_summary(scope: dict[str, Any], *, include_scope: bool) -> dict[str, Any]:
    state, fifths = scope["key_state"]
    if state == KEY_KNOWN:
        value: Any = fifths
    elif state == KEY_ABSENT:
        value = "not_frozen"
    else:
        value = "unknown"
    payload: dict[str, Any] = {}
    if include_scope:
        payload["track"] = scope["track"]
        payload["staff"] = scope["staff"]
    payload["fifths"] = value
    return payload


def _clef_summary(scope: dict[str, Any], *, include_scope: bool) -> dict[str, Any]:
    payload: dict[str, Any] = {}
    if include_scope:
        payload["track"] = scope["track"]
        payload["staff"] = scope["staff"]
    payload["clef"] = scope["clef"]
    return payload


def _key_compare(expected: dict[str, Any], actual: dict[str, Any]) -> tuple[bool, bool, str]:
    """返回 (ok, skipped, problem)。"""
    e_state, e_fifths = expected["key_state"]
    a_state, a_fifths = actual["key_state"]
    if e_state == KEY_ABSENT:
        return True, True, ""
    if e_state == KEY_UNKNOWN:
        if a_state == KEY_UNKNOWN:
            return True, False, ""
        return False, False, (f"key expected=unknown actual=fifths={a_fifths} "
                              f"（unknown 不等于 {a_fifths}）")
    if a_state == KEY_UNKNOWN:
        return False, False, f"key expected=fifths={e_fifths} actual=unknown"
    if a_fifths != e_fifths:
        return False, False, f"key expected=fifths={e_fifths} actual=fifths={a_fifths}"
    return True, False, ""


def _pair_scopes(expected_scopes: list[dict[str, Any]],
                 actual_scopes: list[dict[str, Any]],
                 mode: str) -> tuple[list[dict[str, Any]], str | None]:
    """按 (track,staff) 对齐；返回 pairs（含 missing/extra）和 schema 问题。"""
    if mode == "legacy":
        return [{"expected": expected_scopes[0], "actual": actual_scopes[0],
                 "label": "", "issue": None}], None
    header = "schema mismatch: "
    if mode == "per_track":
        expected_map = {_scope_key(scope): scope for scope in expected_scopes}
        actual_map = {_scope_key(scope): scope for scope in actual_scopes}
        pairs: list[dict[str, Any]] = []
        for key, scope in expected_map.items():
            if key in actual_map:
                pairs.append({"expected": scope, "actual": actual_map[key],
                              "label": key, "issue": None})
            else:
                pairs.append({"expected": scope, "actual": None, "label": key,
                              "issue": "missing"})
        for key, scope in actual_map.items():
            if key not in expected_map:
                pairs.append({"expected": None, "actual": scope, "label": key,
                              "issue": "extra"})
        return pairs, None
    if len(expected_scopes) == 1 and len(actual_scopes) == 1:
        return [{"expected": expected_scopes[0], "actual": actual_scopes[0],
                 "label": "", "issue": None}], None
    problem = (f"{header}expected={mode}({len(expected_scopes)} scopes), "
               f"actual={mode}({len(actual_scopes)} scopes); "
               "多 track/staff 需 T30 per-track expected 与 T23 per-track dump 对齐")
    return [], problem


def _aggregate_changes(kind: str, pairs: list[dict[str, Any]], mode: str) -> dict[str, Any]:
    include_scope = mode == "per_track"
    expected: list[dict[str, Any]] = []
    actual: list[dict[str, Any]] = []
    missing: list[dict[str, Any]] = []
    extra: list[dict[str, Any]] = []
    problems: list[str] = []
    duplicates: list[Any] = []
    redundant: list[dict[str, Any]] = []
    conflicts: list[dict[str, Any]] = []
    order_ok = True
    matched = total = 0
    courtesy = {"expected": 0, "actual": 0}
    initial = {"expected": 0, "actual": 0}
    invalid = {"expected": 0, "actual": 0}
    ok = True
    for pair in pairs:
        expected_scope = pair["expected"]
        actual_scope = pair["actual"]
        scope = pair["label"] if include_scope else None
        if kind == "key":
            expected_base = expected_scope["key_state"] if expected_scope is not None \
                else (KEY_UNKNOWN, None)
            actual_base = actual_scope["key_state"] if actual_scope is not None \
                else (KEY_UNKNOWN, None)
        else:
            expected_base = expected_scope["clef"] if expected_scope is not None else "unknown"
            actual_base = actual_scope["clef"] if actual_scope is not None else "unknown"
        result = compare_change_lists(
            kind,
            expected_scope[kind + "_changes"] if expected_scope is not None else [],
            actual_scope[kind + "_changes"] if actual_scope is not None else [],
            expected_base, actual_base, scope=scope)
        expected.extend(result["expected"])
        actual.extend(result["actual"])
        missing.extend(result["missing"])
        extra.extend(result["extra"])
        matched += result["matched"]
        total += result["total"]
        order_ok = order_ok and result["order_ok"]
        for side in ("expected", "actual"):
            courtesy[side] += result["courtesy_ignored"][side]
            initial[side] += result["initial_ignored"][side]
            invalid[side] += result["invalid"][side]
        for conflict in result["base_conflicts"]:
            conflicts.append({**conflict, "scope": scope} if scope else conflict)
        for measure in result["duplicates"]:
            duplicates.append({"scope": scope, "measure": measure} if scope else measure)
        for item in result["redundant"]:
            value = item["value"]
            entry: dict[str, Any] = {"measure": item["measure"],
                                     _CHANGE_FIELD[kind]: value}
            if scope:
                entry["scope"] = scope
            redundant.append(entry)
        problems.extend(result["problems"])
        ok = ok and result["ok"]
    status = STATUS_PASS if ok else STATUS_FAIL
    if ok:
        detail = (f"changes expected={len(expected)} actual={len(actual)} "
                  f"matched={matched}/{total} order_ok=yes")
    else:
        detail = "; ".join(problems[:12])
    return {"status": status, "ok": ok, "expected": expected, "actual": actual,
            "missing": missing, "extra": extra, "matched": matched, "total": total,
            "order_ok": order_ok, "duplicates": duplicates, "redundant": redundant,
            "base_conflicts": conflicts, "invalid": invalid,
            "courtesy_ignored": courtesy, "initial_ignored": initial,
            "problems": problems, "detail": detail}


def _aggregate_effective(pairs: list[dict[str, Any]], *, mode: str,
                         expected_scopes: list[dict[str, Any]],
                         actual_scopes: list[dict[str, Any]], kind: str) -> dict[str, Any]:
    include_scope = mode != "legacy"
    expected = ([_clef_summary(scope, include_scope=include_scope)
                 if kind == "clef" else _key_summary(scope, include_scope=include_scope)
                 for scope in expected_scopes])
    actual = ([_clef_summary(scope, include_scope=include_scope)
               if kind == "clef" else _key_summary(scope, include_scope=include_scope)
               for scope in actual_scopes])
    mismatches: list[str] = []
    matched = total = 0

    def single_value(scope: dict[str, Any]) -> Any:
        if kind == "clef":
            return _clef_summary(scope, include_scope=False)["clef"]
        return _key_summary(scope, include_scope=False)["fifths"]

    for pair in pairs:
        expected_scope = pair["expected"]
        actual_scope = pair["actual"]
        label = pair["label"]
        if expected_scope is None:
            total += 1
            mismatches.append(f"extra scope {label} (actual={single_value(actual_scope)})")
            continue
        if actual_scope is None:
            total += 1
            mismatches.append(f"missing scope {label} (expected={single_value(expected_scope)})")
            continue
        if kind == "clef":
            total += 1
            if expected_scope["clef"] == actual_scope["clef"]:
                matched += 1
            else:
                prefix = f"{label}: " if label else ""
                mismatches.append(f"{prefix}clef expected={expected_scope['clef']} "
                                  f"actual={actual_scope['clef']}")
        else:
            ok, skipped, problem = _key_compare(expected_scope, actual_scope)
            if skipped:
                continue
            total += 1
            if ok:
                matched += 1
            else:
                prefix = f"{label}: " if label else ""
                mismatches.append(f"{prefix}{problem}")
    status = STATUS_PASS if not mismatches else STATUS_FAIL
    if status == STATUS_PASS:
        detail = f"effective matched={matched}/{total}"
    else:
        detail = "; ".join(mismatches[:12])
    return {"status": status, "matched": matched, "total": total,
            "mismatches": mismatches, "actual": actual, "expected": expected,
            "detail": detail}


def _compare_time(expected_meta: dict[str, Any], actual_meta: dict[str, Any]) -> dict[str, Any]:
    expected_present = isinstance(expected_meta.get("time_signatures"), list)
    actual_items = normalize_time_entries(actual_meta.get("time_signatures"))
    actual = [{"measure": item["measure"], "beats": item["beats"],
               "beat_type": item["beat_type"]} for item in actual_items["items"]]
    if not expected_present:
        return {"status": STATUS_PASS, "checked": False, "matched": 0, "total": 0,
                "missing": [], "extra": [], "order_ok": True, "duplicates": [],
                "redundant": [], "actual": actual, "expected": [],
                "detail": "expected meta 无 time_signatures（未冻结）；不比较时间条目"}
    expected_items = normalize_time_entries(expected_meta.get("time_signatures"))
    expected = [{"measure": item["measure"], "beats": item["beats"],
                 "beat_type": item["beat_type"]} for item in expected_items["items"]]
    seq = _compare_sequences(expected_items["items"], actual_items["items"], _identity_time)
    duplicates = sorted(set(expected_items["duplicates"] + actual_items["duplicates"]))
    redundant = expected_items["redundant"] + actual_items["redundant"]
    order_ok = expected_items["order_ok"] and actual_items["order_ok"] and seq["order_ok"]
    invalid = expected_items["invalid"] + actual_items["invalid"]
    ok = (seq["sequences_equal"] and order_ok and not duplicates and not redundant
          and not invalid)
    problems: list[str] = []
    if not order_ok:
        problems.append("order_mismatch")
    if duplicates:
        problems.append(f"duplicate_measure={duplicates}")
    if redundant:
        problems.append("redundant_time=" + ",".join(
            f"m{item['measure']}:{item['beats']}/{item['beat_type']}" for item in redundant))
    if invalid:
        problems.append(f"invalid_time_entries={invalid}")
    if seq["missing"]:
        problems.append("missing=" + ",".join(
            f"m{item['measure']}:{item['beats']}/{item['beat_type']}" for item in seq["missing"]))
    if seq["extra"]:
        problems.append("extra=" + ",".join(
            f"m{item['measure']}:{item['beats']}/{item['beat_type']}" for item in seq["extra"]))
    status = STATUS_PASS if ok else STATUS_FAIL
    detail = "time entries matched={}/{} order_ok=yes".format(seq["matched"], seq["total"]) \
        if ok else "; ".join(problems[:12])
    return {"status": status, "checked": True, "matched": seq["matched"],
            "total": seq["total"],
            "missing": [{"measure": item["measure"], "beats": item["beats"],
                         "beat_type": item["beat_type"]} for item in seq["missing"]],
            "extra": [{"measure": item["measure"], "beats": item["beats"],
                       "beat_type": item["beat_type"]} for item in seq["extra"]],
            "order_ok": order_ok, "duplicates": duplicates, "redundant": redundant,
            "actual": actual, "expected": expected, "detail": detail}


def compare_signature_meta(expected_meta: Any, actual_meta: Any) -> dict[str, Any]:
    """比较 expected/actual meta，返回 clef/key/time 及 changes 的子项结果。"""
    expected_meta_dict = expected_meta if isinstance(expected_meta, dict) else {}
    actual_meta_dict = actual_meta if isinstance(actual_meta, dict) else {}
    expected = normalize_scopes(expected_meta_dict, expected=True)
    actual = normalize_scopes(actual_meta_dict, expected=False)
    e_mode = expected["mode"]
    a_mode = actual["mode"]
    if e_mode == "legacy" and a_mode == "legacy":
        mode = "legacy"
    elif e_mode == "per_track" and a_mode == "per_track":
        mode = "per_track"
    else:
        # 一边 per-track 一边 legacy：仅当两侧都只有 1 个 scope 时可按单轨等价比；
        # 多 scope 对旧全局无法验证（T23 落地到 T30 迁移之间的过渡）。
        if len(expected["scopes"]) == 1 and len(actual["scopes"]) == 1:
            mode = "single_scope_compat"
        else:
            mode = "schema_mismatch"

    schema_problem: str | None = None
    pairs: list[dict[str, Any]] = []
    if mode == "schema_mismatch":
        schema_problem = (
            "schema mismatch: expected="
            f"{e_mode}({len(expected['scopes'])} scopes), actual="
            f"{a_mode}({len(actual['scopes'])} scopes); "
            "多 track/staff 需 T30 per-track expected 与 T23 per-track dump 对齐")
    else:
        pairs, schema_problem = _pair_scopes(expected["scopes"], actual["scopes"], mode)

    clef_changes = _aggregate_changes("clef", pairs, mode) if pairs else {
        "status": STATUS_PENDING, "ok": None, "expected": [], "actual": [],
        "missing": [], "extra": [], "matched": 0, "total": 0, "order_ok": True,
        "duplicates": [], "redundant": [], "base_conflicts": [],
        "invalid": {"expected": 0, "actual": 0},
        "courtesy_ignored": {"expected": 0, "actual": 0},
        "initial_ignored": {"expected": 0, "actual": 0},
        "problems": [], "detail": schema_problem or "no comparable scopes",
    }
    key_changes = _aggregate_changes("key", pairs, mode) if pairs else {
        "status": STATUS_PENDING, "ok": None, "expected": [], "actual": [],
        "missing": [], "extra": [], "matched": 0, "total": 0, "order_ok": True,
        "duplicates": [], "redundant": [], "base_conflicts": [],
        "invalid": {"expected": 0, "actual": 0},
        "courtesy_ignored": {"expected": 0, "actual": 0},
        "initial_ignored": {"expected": 0, "actual": 0},
        "problems": [], "detail": schema_problem or "no comparable scopes",
    }

    if schema_problem is not None:
        clef: dict[str, Any] = {
            "status": STATUS_PENDING, "matched": 0, "total": 0, "mismatches": [schema_problem],
            "actual": [], "expected": [], "detail": schema_problem,
        }
        key = dict(clef)
        time_result = _compare_time(expected_meta_dict, actual_meta_dict)
        return {"mode": mode, "clef": clef, "key": key, "time": time_result,
                "clef_changes": clef_changes, "key_changes": key_changes}

    duplicates_problem: list[str] = []
    if expected["duplicate_keys"]:
        duplicates_problem.append(
            "duplicate expected scope " + ",".join(expected["duplicate_keys"]))
    if actual["duplicate_keys"]:
        duplicates_problem.append(
            "duplicate actual scope " + ",".join(actual["duplicate_keys"]))
    clef_eff = _aggregate_effective(pairs, mode=mode, expected_scopes=expected["scopes"],
                                    actual_scopes=actual["scopes"], kind="clef")
    key_eff = _aggregate_effective(pairs, mode=mode, expected_scopes=expected["scopes"],
                                   actual_scopes=actual["scopes"], kind="key")
    # 重复 scope 也计入检查数并判失败（不静默通过）。
    dup_count = len(expected["duplicate_keys"]) + len(actual["duplicate_keys"])

    def _effective(kind: str, eff: dict[str, Any], changes: dict[str, Any]) -> dict[str, Any]:
        problems = list(duplicates_problem) + list(eff["mismatches"])
        ok = not problems and changes["status"] == STATUS_PASS
        if not changes["ok"]:
            problems.extend(changes["problems"])
        status = STATUS_PASS if ok else STATUS_FAIL
        total = eff["total"] + dup_count
        matched = eff["matched"]
        if ok:
            detail = (f"scope_mode={mode} effective={matched}/{total} "
                      f"{kind}_changes={changes['status']} "
                      f"({changes['matched']}/{changes['total']})")
        else:
            detail = "; ".join(dict.fromkeys(problems))[:1000] or changes["detail"]
        return {"status": status, "matched": matched, "total": total,
                "mismatches": problems, "actual": eff["actual"], "expected": eff["expected"],
                "detail": detail}

    clef = _effective("clef", clef_eff, clef_changes)
    key = _effective("key", key_eff, key_changes)
    time_result = _compare_time(expected_meta_dict, actual_meta_dict)
    return {"mode": mode, "clef": clef, "key": key, "time": time_result,
            "clef_changes": clef_changes, "key_changes": key_changes}


_ALLOWED_CLEFS = ("bass", "treble", "unknown")
_ALLOWED_CLEF_CHANGE_VALUES = ("bass", "treble")


def _format_change_items(kind: str, items: list[dict[str, Any]]) -> str:
    return ",".join(
        f"m{item['measure']}:{_value_text(kind, item['value'])}" for item in items)


def _format_change_json(kind: str, items: list[dict[str, Any]]) -> str:
    field = _CHANGE_FIELD[kind]
    return ",".join(f"m{item.get('measure')}:{field}={item.get(field)}" for item in items)


def _expected_change_errors(label: str, name: str, norm: dict[str, Any],
                            kind: str) -> list[str]:
    """expected 侧 change 必须是纯变化：无初始声明/courtesy/重复/冗余/乱序/初值冲突。"""
    errors: list[str] = []
    if norm["initial_ignored"]:
        errors.append(
            f"{label}: {name} 含 {norm['initial_ignored']} 条 measure=1 初始声明；"
            "expected 应清理为纯 change（初始值用初始 clef/key 表示）")
    if norm["courtesy_ignored"]:
        errors.append(
            f"{label}: {name} 含 {norm['courtesy_ignored']} 条 courtesy 记录；"
            "courtesy 不算 change，expected 不应保留")
    if norm["invalid"]:
        errors.append(f"{label}: {name} 有 {norm['invalid']} 条非法条目（必须是 object）")
    if norm["duplicates"]:
        errors.append(f"{label}: {name} measure 重复: {sorted(norm['duplicates'])}")
    if norm["redundant"]:
        errors.append(f"{label}: {name} 冗余（与生效值相同）: "
                      f"{_format_change_items(kind, norm['redundant'])}")
    for conflict in norm["base_conflicts"]:
        errors.append(
            f"{label}: {name} measure=1 与初始值冲突: "
            f"base={_value_text(kind, conflict['base'])} "
            f"value={_value_text(kind, conflict['value'])}")
    if not norm["order_ok"]:
        errors.append(f"{label}: {name} measure 必须为整数且按升序排列")
    return errors


def _validate_tracks_shape(meta: dict[str, Any], errors: list[str]) -> None:
    tracks = meta.get("tracks")
    if not isinstance(tracks, list) or not tracks:
        errors.append("meta.tracks 必须是非空 list（per-track expected 形状：track+staves）")
        return
    seen_tracks: set[str] = set()
    seen_scopes: set[tuple[str, int]] = set()
    for track_index, track in enumerate(tracks):
        if not isinstance(track, dict):
            errors.append(f"meta.tracks[{track_index}] 必须是 object")
            continue
        raw_track = track.get("track")
        if not isinstance(raw_track, str) or not raw_track.strip():
            errors.append(f"meta.tracks[{track_index}].track 必须是非空字符串（TrackId）")
            track_id = str(raw_track or "")
        else:
            track_id = raw_track
            if track_id in seen_tracks:
                errors.append(f"meta.tracks track {track_id!r} 重复")
            seen_tracks.add(track_id)
        staves = track.get("staves")
        if not isinstance(staves, list) or not staves:
            errors.append(f"meta.tracks[{track_index}].staves 必须是非空 list")
            continue
        for staff_index, item in enumerate(staves):
            prefix = f"meta.tracks[{track_index}].staves[{staff_index}]"
            if not isinstance(item, dict):
                errors.append(f"{prefix} 必须是 object")
                continue
            staff = _as_int(item.get("staff"))
            if staff is None or staff < 0:
                errors.append(f"{prefix}.staff 必须是非负整数")
                staff = staff_index
            if (track_id, staff) in seen_scopes:
                errors.append(f"meta scope track={track_id} staff={staff} 重复")
            seen_scopes.add((track_id, staff))
            for field in ("clef", "key", "clef_changes", "key_changes"):
                if field not in item:
                    errors.append(f"{prefix} 缺字段 {field}")


def _validate_staves_shape(meta: dict[str, Any], errors: list[str]) -> None:
    staves = meta.get("staves")
    if not isinstance(staves, list) or not staves:
        errors.append("meta.staves 必须是非空 list")
        return
    seen_scopes: set[tuple[str, int]] = set()
    for staff_index, item in enumerate(staves):
        prefix = f"meta.staves[{staff_index}]"
        if not isinstance(item, dict):
            errors.append(f"{prefix} 必须是 object")
            continue
        raw_track = item.get("track")
        if not isinstance(raw_track, str) or not raw_track.strip():
            errors.append(f"{prefix}.track 必须是非空字符串（TrackId）")
            track_id = str(raw_track or "")
        else:
            track_id = raw_track
        staff = _as_int(item.get("staff"))
        if staff is None or staff < 0:
            errors.append(f"{prefix}.staff 必须是非负整数")
            staff = staff_index
        if (track_id, staff) in seen_scopes:
            errors.append(f"meta scope track={track_id} staff={staff} 重复")
        seen_scopes.add((track_id, staff))
        for field in ("clef", "key", "clef_changes", "key_changes"):
            if field not in item:
                errors.append(f"{prefix} 缺字段 {field}")


def _truth_key_state(truth_entries: list[Any]) -> tuple[str, int | None] | None:
    if not truth_entries or not isinstance(truth_entries[0], dict):
        return None
    fifths = _as_int(truth_entries[0].get("fifths"))
    if fifths is None or not -7 <= fifths <= 7:
        return None
    return KEY_KNOWN, fifths


def _truth_change_major(truth_entries: list[Any],
                        base_state: tuple[str, int | None] | None) -> dict[Any, Any]:
    mapping: dict[Any, Any] = {}
    for entry in truth_entries:
        if not isinstance(entry, dict):
            continue
        measure = _as_int(entry.get("measure"))
        fifths = _as_int(entry.get("fifths"))
        if measure is None or fifths is None:
            continue
        if measure <= 1 and base_state == (KEY_KNOWN, fifths):
            continue
        mapping[(measure, fifths)] = entry.get("major")
    return mapping


def validate_expected_signature_meta(expected_meta: Any, *,
                                     truth_key_changes: Any = None,
                                     truth_time_signatures: Any = None,
                                     truth_tracks_available: int = 1,
                                     truth_track_count: int | None = None) -> list[str]:
    """校验 expected meta（per-track `tracks` 或旧全局 legacy）与 truth 对账。

    - expected 必须按 T23 形状填 `meta.tracks=[{track, staves:[{staff, clef, key,
      clef_changes, key_changes}]}]`；旧全局 meta（clef/key/clef_changes/key_changes）
      仍兼容读取（legacy expected 文件），但新文件应迁到 tracks；
    - key：初始 fifths 与 truth 首调一致、key_changes 全量核对（缺失/多余/顺序/重复/
      冗余/初值冲突/unknown/非法）；expected 的 key_changes/clef_changes 必须是纯 change
      （measure=1 初始声明、courtesy 记录都应清掉）；expected 携带的 `major` 若存在必须
      与 truth 一致（major 只冻结 truth，不参与 T03 准确率；缺省允许）；
    - clef：校验取值/变化列表的语义（纯 change、有效谱号、无重复/冗余/乱序/初值冲突）；
      truth.py 当前不提供逐小节 clef_changes，所以 clef changes 无法与 truth 对账（缺口显式）；
    - time：校验 shared time_signatures 结构并与 truth 全量比较；
    - truth 当前只读单轨（track 0）：expected scope 数 > truth_tracks_available 时显式报错，
      不把多轨/其它轨 truth 当作已验证。

    返回错误列表（空 = 可解释）；`validate_expected` 把它并入 expected errors。
    """
    meta = expected_meta if isinstance(expected_meta, dict) else {}
    errors: list[str] = []
    if "tracks" in meta:
        _validate_tracks_shape(meta, errors)
    elif "staves" in meta:
        _validate_staves_shape(meta, errors)
    normalized = normalize_scopes(meta, expected=True)
    scopes = normalized["scopes"]
    per_track = normalized["mode"] == "per_track"
    if per_track and len(scopes) > truth_tracks_available:
        extra = ""
        if (isinstance(truth_track_count, int)
                and truth_track_count > truth_tracks_available):
            extra = f"（truth 共 {truth_track_count} 轨，loader 只读 track 0）"
        errors.append(
            f"expected meta 有 {len(scopes)} 个 track/staff scope，但 truth 仅 "
            f"{truth_tracks_available} 轨{extra}（truth.py 当前只读 track 0）；"
            "多轨 truth 对齐缺口显式，暂不对账 key/clef changes")

    truth_entries = truth_key_changes if isinstance(truth_key_changes, list) else []
    truth_base = _truth_key_state(truth_entries) if truth_entries else None
    truth_change_major = (_truth_change_major(truth_entries, truth_base)
                          if truth_base is not None else {})
    truth_initial_major = (
        truth_entries[0].get("major")
        if truth_entries and isinstance(truth_entries[0], dict) else None)

    for scope in scopes:
        label = _scope_label(scope["track"], scope["staff"]) if per_track else "meta(legacy)"
        if per_track and not scope["track"]:
            errors.append(f"{label}: staff scope 缺 track（TrackId）")

        # --- clef ---
        clef = scope["clef"]
        if clef not in _ALLOWED_CLEFS:
            errors.append(f"{label}: clef 非法 {clef!r}（允许 bass/treble/unknown）")
        norm_clef = normalize_change_events("clef", scope["clef_changes"], clef)
        errors.extend(_expected_change_errors(label, "clef_changes", norm_clef, "clef"))
        for item in norm_clef["items"]:
            if item["value"] not in _ALLOWED_CLEF_CHANGE_VALUES:
                errors.append(
                    f"{label}: clef_changes 含非真实谱号 {item['value']!r} "
                    f"@m{item['measure']}（expected change 只允许 bass/treble）")

        # --- key ---
        key_state = scope["key_state"]
        if scope.get("key_major_present") and not isinstance(scope.get("key_major"), bool):
            errors.append(
                f"{label}: key.major 必须是 bool（major 只冻结 truth，不参与 T03 准确率）")
        norm_key = normalize_change_events("key", scope["key_changes"], key_state)
        errors.extend(_expected_change_errors(label, "key_changes", norm_key, "key"))
        for item in norm_key["items"]:
            if item["value"] == "unknown":
                errors.append(
                    f"{label}: key_changes 含 unknown 变化值 @m{item['measure']}；"
                    "expected 需写明确 fifths（unknown≠0）")
        if len(scopes) != 1:
            continue  # truth 单轨缺口已报；多 scope 只做结构校验，不把 truth 套到每个 scope
        if truth_base is None:
            if key_state[0] == KEY_KNOWN or norm_key["items"]:
                errors.append(
                    f"{label}: truth 无 key_changes，无法核 expected key/key_changes")
            continue
        if scope.get("key_major_present") and isinstance(scope.get("key_major"), bool) \
                and isinstance(truth_initial_major, bool) \
                and scope["key_major"] != truth_initial_major:
            errors.append(
                f"{label}: key.major expected={scope['key_major']} "
                f"truth={truth_initial_major}"
                "（major 只冻结 truth，不参与 T03 准确率）")
        if key_state[0] == KEY_ABSENT:
            errors.append(
                f"{label}: expected 未提供 key，truth 首调 fifths={truth_base[1]}"
                "（legacy expected 也需填 key）")
        elif key_state[0] == KEY_UNKNOWN:
            errors.append(
                f"{label}: expected key=unknown，但 truth 首调 fifths={truth_base[1]}；"
                "unknown 不得当 0 或通过")
        elif key_state[1] != truth_base[1]:
            errors.append(
                f"{label}: key.fifths expected={key_state[1]} truth={truth_base[1]}（m1 首调）")
        compared = compare_change_lists(
            "key", truth_entries, scope["key_changes"], truth_base, key_state)
        if compared["missing"]:
            errors.append(
                f"{label}: key_changes 缺 truth 变化: "
                + _format_change_json("key", compared["missing"]))
        if compared["extra"]:
            errors.append(
                f"{label}: key_changes 多出 truth 无的变化: "
                + _format_change_json("key", compared["extra"]))
        if not compared["order_ok"]:
            errors.append(f"{label}: key_changes 顺序与 truth 不一致（需按 measure 升序）")
        for entry in scope["key_changes"]:
            if not isinstance(entry, dict) or "major" not in entry:
                continue
            measure = _as_int(entry.get("measure"))
            fifths = _as_int(entry.get("fifths"))
            major = entry.get("major")
            if not isinstance(major, bool):
                errors.append(f"{label}: key_changes @m{measure} major 必须是 bool")
                continue
            if measure is None or fifths is None:
                continue
            if measure <= 1 and key_state == (KEY_KNOWN, fifths):
                continue
            truth_major = truth_change_major.get((measure, fifths))
            if isinstance(truth_major, bool) and major != truth_major:
                errors.append(
                    f"{label}: key_changes @m{measure} fifths={fifths} "
                    f"major expected={major} truth={truth_major}"
                    "（major 只冻结 truth，不参与 T03 准确率）")

    # --- shared time (top-level; not per-track) ---
    raw_times = meta.get("time_signatures")
    if not isinstance(raw_times, list):
        errors.append("meta.time_signatures 必须是 list（shared time）")
    else:
        expected_times = normalize_time_entries(raw_times)
        if expected_times["invalid"]:
            errors.append(
                f"meta.time_signatures 有 {expected_times['invalid']} 条非法条目（必须是 object）")
        if expected_times["courtesy_ignored"]:
            errors.append(
                f"meta.time_signatures 含 {expected_times['courtesy_ignored']} 条 courtesy 记录；"
                "courtesy 不算 change，expected 不应保留")
        if expected_times["duplicates"]:
            errors.append(
                f"meta.time_signatures measure 重复: {sorted(expected_times['duplicates'])}")
        if expected_times["redundant"]:
            errors.append("meta.time_signatures 含冗余条目（与生效拍号相同）")
        if not expected_times["order_ok"]:
            errors.append("meta.time_signatures measure 必须为整数且按升序排列")
        if truth_time_signatures is not None:
            truth_times = normalize_time_entries(truth_time_signatures)

            def _fmt_time(entries: list[dict[str, Any]]) -> str:
                return ",".join(
                    f"m{item['measure']}:{item['beats']}/{item['beat_type']}"
                    for item in entries)

            seq = _compare_sequences(
                truth_times["items"], expected_times["items"], _identity_time)
            if seq["missing"]:
                errors.append(
                    "meta.time_signatures 缺 truth 条目: " + _fmt_time(seq["missing"]))
            if seq["extra"]:
                errors.append(
                    "meta.time_signatures 多出 truth 无的条目: " + _fmt_time(seq["extra"]))
            if not seq["order_ok"]:
                errors.append("meta.time_signatures 顺序与 truth 不一致")
    return errors


__all__ = [
    "KEY_ABSENT", "KEY_KNOWN", "KEY_UNKNOWN",
    "STATUS_FAIL", "STATUS_PASS", "STATUS_PENDING",
    "compare_change_lists", "compare_signature_meta", "is_courtesy_change",
    "normalize_change_events", "normalize_clef", "normalize_scopes",
    "normalize_time_entries", "read_key_state", "validate_expected_signature_meta",
]
