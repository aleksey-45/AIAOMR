"""expected meta（谱号/调号/拍号）预校验：形状、纯 change 语义与 truth 对账。

从 signature_meta.py 拆出的 expected 侧校验（单向依赖 signature_meta 的归一化/比较原语）。
"""

from __future__ import annotations

from typing import Any

from .signature_meta import (
    _CHANGE_FIELD,
    KEY_ABSENT,
    KEY_KNOWN,
    KEY_UNKNOWN,
    _as_int,
    _compare_sequences,
    _identity_time,
    _scope_label,
    _value_text,
    compare_change_lists,
    normalize_change_events,
    normalize_scopes,
    normalize_time_entries,
)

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

__all__ = ["validate_expected_signature_meta"]
