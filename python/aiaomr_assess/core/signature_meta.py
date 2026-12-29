"""谱号/调号/拍号 meta 归一化与比较（T03；逐 staff/track）。

口径（docs/archive/plan/20261222_multistaff_clef_acc_plan.md §3.8）：

- clef：逐 staff/track 有效谱号 + 全部 clef_changes；
- key：写谱 key 的 fifths（不评 major 准确率；生产端 major 恒 true 是已知 limitation）
  + 全部 key_changes；
- time：shared 的全部 time 条目（含首值；按序比较，不只比第一条）；
- key unknown（meta.key 缺失/null/无合法 fifths）是独立状态，绝不等于 0（0=C/Am）；
- courtesy 记录（courtesy=true 或 source 含 courtesy）不是 change，不进比较；
- change 语义：measure 必须为整数且按序递增；同一 measure 重复、与生效值相同的冗余记录、
  与初始值冲突的 measure=1 声明都失败；缺测/多余按 (measure,value) 多重集报缺失/多余；
 - measure=1 且等于初始生效值的记录是“初始声明”，不是 change；这里归一化掉。

schema（dump 与 expected 同形）：

    meta.tracks = [{"track": "<TrackId>", "staves": [
        {"staff": 0, "clef": "bass", "key": {"fifths": -2, "major": true},
         "clef_changes": [{"measure": 12, "clef": "treble"}],
         "key_changes": [{"measure": 33, "fifths": 2}]},
        ...
    ]}, ...]

track 是显式 TrackId（不按 instrument），staff 是轨道内 0 起索引；对齐键 = (track, staff)，
与列表顺序无关。`time_signatures` 始终是顶层 shared 序列（不按轨各存真值）。TAB 不是轨道，
不进 tracks。

"""

from __future__ import annotations

from collections import Counter
from typing import Any

KEY_KNOWN = "known"
KEY_UNKNOWN = "unknown"

from .results import STATUS_FAIL, STATUS_PASS, STATUS_PENDING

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


def read_key_state(mapping: dict[str, Any]) -> tuple[str, int | None]:
    """读 meta key：KNOWN(fifths) / UNKNOWN；缺字段/null/非法都当 unknown，绝不落到 0。"""
    if not isinstance(mapping, dict) or "key" not in mapping:
        return KEY_UNKNOWN, None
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


def normalize_scopes(meta: Any) -> dict[str, Any]:
    """把 meta 归一化为逐 staff scope；缺 tracks 时 mode=missing（不可比较）。"""
    meta_dict = meta if isinstance(meta, dict) else {}
    tracks = meta_dict.get("tracks")
    scopes: list[dict[str, Any]] = []
    duplicate_keys: list[str] = []
    if isinstance(tracks, list) and tracks:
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
                scopes.append(_scope_from_item(item, track=track_id, staff=staff))
                key = (track_id, staff)
                if key in seen:
                    duplicate_keys.append(_scope_label(track_id, staff))
                else:
                    seen.add(key)
    return {"mode": "per_track" if scopes else "missing",
            "scopes": scopes, "duplicate_keys": duplicate_keys}


def _scope_from_item(item: dict[str, Any], *, track: str, staff: int) -> dict[str, Any]:
    key_state = read_key_state(item)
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


def _key_summary(scope: dict[str, Any]) -> dict[str, Any]:
    state, fifths = scope["key_state"]
    return {"track": scope["track"], "staff": scope["staff"],
            "fifths": fifths if state == KEY_KNOWN else "unknown"}


def _clef_summary(scope: dict[str, Any]) -> dict[str, Any]:
    return {"track": scope["track"], "staff": scope["staff"],
            "clef": scope["clef"]}


def _key_compare(expected: dict[str, Any], actual: dict[str, Any]) -> tuple[bool, str]:
    """返回 (ok, problem)。"""
    e_state, e_fifths = expected["key_state"]
    a_state, a_fifths = actual["key_state"]
    if e_state == KEY_UNKNOWN:
        if a_state == KEY_UNKNOWN:
            return True, ""
        return False, (f"key expected=unknown actual=fifths={a_fifths} "
                       f"（unknown 不等于 {a_fifths}）")
    if a_state == KEY_UNKNOWN:
        return False, f"key expected=fifths={e_fifths} actual=unknown"
    if a_fifths != e_fifths:
        return False, f"key expected=fifths={e_fifths} actual=fifths={a_fifths}"
    return True, ""


def _pair_scopes(expected_scopes: list[dict[str, Any]],
                 actual_scopes: list[dict[str, Any]]) -> list[dict[str, Any]]:
    """按 (track,staff) 对齐；返回 pairs（含 missing/extra）。"""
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
    return pairs


def _aggregate_changes(kind: str, pairs: list[dict[str, Any]]) -> dict[str, Any]:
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
        scope = pair["label"]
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
            conflicts.append({**conflict, "scope": scope})
        for measure in result["duplicates"]:
            duplicates.append({"scope": scope, "measure": measure})
        for item in result["redundant"]:
            value = item["value"]
            redundant.append({"measure": item["measure"],
                              _CHANGE_FIELD[kind]: value, "scope": scope})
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


def _aggregate_effective(pairs: list[dict[str, Any]], *,
                         expected_scopes: list[dict[str, Any]],
                         actual_scopes: list[dict[str, Any]], kind: str) -> dict[str, Any]:
    expected = ([_clef_summary(scope)
                 if kind == "clef" else _key_summary(scope)
                 for scope in expected_scopes])
    actual = ([_clef_summary(scope)
               if kind == "clef" else _key_summary(scope)
               for scope in actual_scopes])
    mismatches: list[str] = []
    matched = total = 0

    def single_value(scope: dict[str, Any]) -> Any:
        if kind == "clef":
            return _clef_summary(scope)["clef"]
        return _key_summary(scope)["fifths"]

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
                mismatches.append(f"{label}: clef expected={expected_scope['clef']} "
                                  f"actual={actual_scope['clef']}")
        else:
            ok, problem = _key_compare(expected_scope, actual_scope)
            total += 1
            if ok:
                matched += 1
            else:
                mismatches.append(f"{label}: {problem}")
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


def _pending_changes(detail: str) -> dict[str, Any]:
    return {"status": STATUS_PENDING, "ok": None, "expected": [], "actual": [],
            "missing": [], "extra": [], "matched": 0, "total": 0, "order_ok": True,
            "duplicates": [], "redundant": [], "base_conflicts": [],
            "invalid": {"expected": 0, "actual": 0},
            "courtesy_ignored": {"expected": 0, "actual": 0},
            "initial_ignored": {"expected": 0, "actual": 0},
            "problems": [], "detail": detail}


def compare_signature_meta(expected_meta: Any, actual_meta: Any) -> dict[str, Any]:
    """比较 expected/actual meta，返回 clef/key/time 及 changes 的子项结果。"""
    expected_meta_dict = expected_meta if isinstance(expected_meta, dict) else {}
    actual_meta_dict = actual_meta if isinstance(actual_meta, dict) else {}
    expected = normalize_scopes(expected_meta_dict)
    actual = normalize_scopes(actual_meta_dict)
    e_mode = expected["mode"]
    a_mode = actual["mode"]
    schema_problem: str | None = None
    if e_mode == "per_track" and a_mode == "per_track":
        mode = "per_track"
        pairs = _pair_scopes(expected["scopes"], actual["scopes"])
    else:
        mode = "schema_mismatch"
        pairs = []
        schema_problem = (
            f"schema mismatch: expected={e_mode}({len(expected['scopes'])} scopes), "
            f"actual={a_mode}({len(actual['scopes'])} scopes); 需要 per-track meta.tracks")

    empty_detail = schema_problem or "no comparable scopes"
    clef_changes = (_aggregate_changes("clef", pairs) if pairs
                    else _pending_changes(empty_detail))
    key_changes = (_aggregate_changes("key", pairs) if pairs
                   else _pending_changes(empty_detail))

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
    clef_eff = _aggregate_effective(pairs, expected_scopes=expected["scopes"],
                                    actual_scopes=actual["scopes"], kind="clef")
    key_eff = _aggregate_effective(pairs, expected_scopes=expected["scopes"],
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


__all__ = [
    "KEY_KNOWN", "KEY_UNKNOWN",
    "STATUS_FAIL", "STATUS_PASS", "STATUS_PENDING",
    "compare_change_lists", "compare_signature_meta", "is_courtesy_change",
    "normalize_change_events", "normalize_clef", "normalize_scopes",
    "normalize_time_entries", "read_key_state",
]
