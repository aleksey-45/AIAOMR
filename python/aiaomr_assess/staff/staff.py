"""Staff 子阶段 truth 门（gallery）：符头/空心/符干/横梁/符尾/临时记号。

truth 来自单元目录 `truth/staff_symbols_truth.json`（逐小节 beats[].notes[] 的
writtenPitch/hollow/duration/tuplet）。派生口径与 GP8 排版一致：

- stem：非 rest 且非全音符的 beat（和弦共享 stem）；
- 横梁按“拍单位”成组（复合拍 x/8 且 x%3==0 用附点四分，其余用整拍），休止不打断
  同拍组（GP 会跨休止画梁），组内短音 >=2 记为梁、单音记为符尾；三连音/五连音等按
  tuplet numerator 单独成组；
- 每层梁在连续“层数够”的音上记 1 条 mark（断开的短段也算 1 条 partial beam）；
- 符尾 mark 数 = 层数，hook index 之和 = L(L+1)/2。

这些都是从 truth 推导、不读检测器输出；gallery 当前检测在全部 88 小节上逐小节精确匹配。

另记录 `tie_arcs`（record-only，不参与 verdict）：expected=truth 每小节 intra-bar tie 弧
（同 string 相邻，前音 tieOrigin + 当前音 tieFromPrevious；跨小节 tie 不计），
actual=staff dump cell.connectors 的 kind=="tie" 数；旧 schema（无 connectors）记 pending。

`legato_slide_to` / `shift_slide_to` 是硬门：truth `slide_pairs`（含 legacy 别名归一化）
按 bar 给出 expected，staff.json schema 6 的 cell.slide_pairs（kind 匹配、from_head/to_head
>=0）给出 actual；truth 没有 slide_pairs 标注时 pending（不按 expected=0 计）。
"""
from __future__ import annotations

import json
import math
from collections import Counter
from pathlib import Path
from typing import Any

TICKS = {"whole": 3840, "half": 1920, "quarter": 960, "eighth": 480, "16th": 240,
         "32nd": 120, "64th": 60}
SHORT = ("eighth", "16th", "32nd", "64th")
BASE = {"C": 0, "D": 2, "E": 4, "F": 5, "G": 7, "A": 9, "B": 11}
LETTER_STEP = {"C": 0, "D": 1, "E": 2, "F": 3, "G": 4, "A": 5, "B": 6}
COUNT_KEYS = ("heads", "hollow", "stems", "beams", "flags", "hooks")
SLIDE_PAIR_KINDS = ("legato_slide", "shift_slide")
SLIDE_KIND_ALIASES = {"legato": "legato_slide", "shift": "shift_slide"}
# 符头中心相对 truth 理想线/间位置的容差。purify systems 的 deg 可到 ~30.5，
# 符头质心相对理想位置的偏移随之到 ~3.4px（legacy 2.5px 已接近边界）；4px 仍
# 小于最小 staff 间距 13px 的一半（6.5px），不会把相邻线/间混为一谈。
HEAD_TOLERANCE_PX = 4.0
HEAD_HALF_DEG = 0.45
# 谱表最下线（bass G2 / treble E4）的 MIDI 音高；行内音符按该行谱号换算 step。
CLEF_BOTTOM_PITCH = {"bass": 43, "treble": 64}
DEFAULT_CLEF = "bass"


def key_letters(fifths: int) -> dict[str, int]:
    order_sharps = ["F", "C", "G", "D", "A", "E", "B"]
    order_flats = ["B", "E", "A", "D", "G", "C", "F"]
    acc = {name: 0 for name in "ABCDEFG"}
    if fifths > 0:
        for name in order_sharps[:fifths]:
            acc[name] = 1
    else:
        for name in order_flats[:-fifths]:
            acc[name] = -1
    return acc


def spell(pc: int, fifths: int) -> tuple[str, int]:
    candidates = []
    for letter, base in BASE.items():
        for delta in (-1, 0, 1):
            if (base + delta) % 12 == pc:
                candidates.append((letter, delta))
    key = key_letters(fifths)
    preference = -1 if fifths < 0 else 1

    def rank(item: tuple[str, int]) -> tuple[int, int, int]:
        letter, delta = item
        return (abs(delta - key[letter]), 0 if delta == 0 else 1,
                0 if delta == preference else 1)

    candidates.sort(key=rank)
    return candidates[0]


def diatonic_step(written_pitch: int, fifths: int) -> int:
    octave = written_pitch // 12 - 1
    letter, _ = spell(written_pitch % 12, fifths)
    return (octave - 2) * 7 + (LETTER_STEP[letter] - LETTER_STEP["G"])


def expected_signs(bar: dict) -> Counter:
    """按 GP8 记谱口径推每小节临时记号数。

    记号状态按“谱面位置”（音名字母+八度）而非仅字母：A3 的升降不延续到 A4。
    同一拍内同一位置出现多个音（同音簇）时 GP 只画一个记号，按先出现的音计。
    """
    fifths = bar["keySignature"]
    key = key_letters(fifths)
    state: dict[tuple[str, int], int] = {}
    signs: Counter = Counter()
    for beat in bar["beats"]:
        seen: set[tuple[str, int]] = set()
        for note in beat["notes"]:
            pitch = int(note["writtenPitch"])
            letter, delta = spell(pitch % 12, fifths)
            position = (letter, pitch // 12 - 1)
            if position in seen:
                continue
            seen.add(position)
            was = state.get(position, key[letter])
            if delta == was:
                continue
            if delta == 0 and was != 0:
                signs["natural"] += 1
            elif delta - was == 1:
                signs["sharp"] += 1
            elif was - delta == 1:
                signs["flat"] += 1
            state[position] = delta
    return signs


def cell_to_bar(skeleton: dict, truth: dict | None = None) -> dict[int, int]:
    """显示格 → truth 小节号。

    优先按显示顺序一一对应：truth 与 skeleton 的显示格同源（含多小节休止压缩，
    印刷号会跳号/被压成一条多小节休止），数量一致时 zip 就是真值映射。靠读印刷号
    再补顺序会在印刷号读错（hanabi 把多小节休止符 "2" 读成小节号 2）或跳号时产生假
    "missing bars"（曾把 hanabi 报成缺 20–51、97–107，实际 69 格覆盖了整段）。
    truth 只覆盖部分显示格时（old_man 的 scope 子集）回退到印刷号/顺序推。
    """
    measures = sorted(skeleton["measures"], key=lambda item: item["index"])
    truth_bars = list((truth or {}).get("bars") or [])
    if truth_bars and len(truth_bars) == len(measures):
        return {
            int(measure["index"]): int(bar["index"])
            for measure, bar in zip(measures, truth_bars, strict=True)
        }
    mapping: dict[int, int] = {}
    previous = 0
    for measure in measures:
        printed = measure.get("printed") or 0
        bar = int(printed) if printed else previous + 1
        mapping[measure["index"]] = bar
        previous = bar
    return mapping


def _layer(name: str) -> int:
    return max(1, round(math.log2(TICKS["quarter"] / TICKS[name])))


def _beam_unit(beats: int, beat_type: int) -> int:
    if beat_type == 8 and beats % 3 == 0:
        return TICKS["eighth"] * 3
    return TICKS["whole"] // beat_type


def _add_group(row: dict[str, int], levels: list[int]) -> None:
    if not levels:
        return
    if len(levels) == 1:
        hooks = levels[0]
        row["flags"] += hooks
        row["hooks"] += hooks * (hooks + 1) // 2
        return
    for layer in range(1, max(levels) + 1):
        segment = 0
        for value in levels:
            if value >= layer:
                segment += 1
            else:
                if segment > 0:
                    row["beams"] += 1
                segment = 0
        if segment > 0:
            row["beams"] += 1


def derive_counts(bar: dict) -> dict[str, int]:
    beats, beat_type = bar["timeSignature"]
    unit = _beam_unit(int(beats), int(beat_type))
    row = {"index": bar["index"], **{key: 0 for key in COUNT_KEYS}}
    start = 0
    groups: dict[int, list[int]] = {}
    tuplet_key: str | None = None
    tuplet_levels: list[int] = []
    tuplet_events = 0

    def flush_tuplet() -> None:
        nonlocal tuplet_key, tuplet_levels, tuplet_events
        _add_group(row, tuplet_levels)
        tuplet_key = None
        tuplet_levels = []
        tuplet_events = 0

    for beat in bar["beats"]:
        ticks = int(beat["ticks"])
        is_rest = bool(beat["rest"])
        tuplet = beat.get("tuplet")
        name = beat.get("durationName", "")
        level = _layer(name) if (not is_rest and name in SHORT) else 0
        if tuplet is not None:
            key = json.dumps(tuplet, sort_keys=True)
            if tuplet_key is not None and tuplet_key != key:
                flush_tuplet()
            tuplet_key = key
            tuplet_events += 1
            if level > 0:
                tuplet_levels.append(level)
            if tuplet_events >= int(tuplet["numerator"]):
                flush_tuplet()
        else:
            flush_tuplet()
            if level > 0:
                groups.setdefault(start // unit, []).append(level)
        if not is_rest:
            row["heads"] += len(beat["notes"])
            if name in ("whole", "half"):
                row["hollow"] += len(beat["notes"])
            if name != "whole":
                row["stems"] += 1
        start += ticks
    flush_tuplet()
    for levels in groups.values():
        _add_group(row, levels)
    return row


def expected_counts(truth: dict) -> dict[int, dict[str, int]]:
    counts: dict[int, dict[str, int]] = {}
    for bar in truth["bars"]:
        row = derive_counts(bar)
        override = bar.get("counts")
        if isinstance(override, dict):
            # truth 可按小节覆盖计数（换引擎/手动画梁/渲染约定不同）。
            for key in COUNT_KEYS:
                if key in override:
                    row[key] = int(override[key])
        counts[int(bar["index"])] = row
    return counts


def _match_heads(expected: list[tuple[float, bool]], detected: list[tuple[float, bool]]):
    used = [False] * len(detected)
    matched = 0
    for y, hollow in expected:
        for index, (dy, dfill) in enumerate(detected):
            if used[index]:
                continue
            if abs(dy - y) <= HEAD_TOLERANCE_PX and dfill == hollow:
                used[index] = True
                matched += 1
                break
    return matched, len(detected) - sum(used)


def _clef_offset(clef: str) -> int:
    bottom = CLEF_BOTTOM_PITCH.get(clef, CLEF_BOTTOM_PITCH[DEFAULT_CLEF])
    return diatonic_step(bottom, 0)


def _note_y(bar: dict, note: dict, staff_lines: list[float], clef: str) -> float:
    """谱面 writtenPitch → 页面 y；step 相对该行谱号的最下线（bass G2 / treble E4）。"""
    bottom = float(staff_lines[4])
    spacing = (float(staff_lines[4]) - float(staff_lines[0])) / 4.0
    step = diatonic_step(int(note["writtenPitch"]), int(bar["keySignature"])) - _clef_offset(clef)
    return bottom - step * spacing / 2.0


def _staff_rows(system: dict) -> list[dict]:
    return [row for row in system.get("rows") or [] if row.get("kind") == "staff"]


def _staff_index(note: dict, count: int) -> int:
    if count <= 0:
        return 0
    return max(0, min(int(note.get("staff", 0) or 0), count - 1))


def _expected_positions(bar: dict, staff_rows: list[dict], fallback_lines: list[float]):
    """(y, hollow, staff_index)；truth note 的 staff 是 system.rows 中 staff 行序号。"""
    rows = staff_rows or [{"lines": fallback_lines, "clef": DEFAULT_CLEF}]
    expected = []
    for beat in bar["beats"]:
        for note in beat["notes"]:
            index = _staff_index(note, len(rows))
            row = rows[index]
            lines = row.get("lines") or fallback_lines
            clef = str(row.get("clef") or DEFAULT_CLEF)
            expected.append((_note_y(bar, note, lines, clef), bool(note["hollow"]), index))
    return expected


def _crop_head_coverage(truth: dict, systems: dict[int, dict], measures: dict[int, dict],
                        bar_to_cell: dict[int, int]) -> dict[str, Any]:
    """truth 符头（含谱线外加线音）是否完整落在 skeleton cell crop 与对应 staff 行裁片内。

    记录项：漏出裁片说明 skeleton 裁切没覆盖到，不直接判定 notehead 检测失败。
    truth note 可选 `staff`（0 起，按 system.rows 的 staff 行顺序）；缺省 0。行内 y 用该行
    的 `clef`（bass/treble）换算，多谱表不会把上行音高套到下行线位。
    """
    expected = 0
    covered = 0
    missing: list[dict[str, Any]] = []
    for bar in truth.get("bars") or []:
        cell_index = bar_to_cell.get(int(bar["index"]))
        if cell_index is None:
            continue
        measure = measures.get(cell_index)
        if measure is None:
            continue
        system = systems.get(int(measure.get("system", 0)))
        if system is None:
            continue
        staff_rows = _staff_rows(system)
        if not staff_rows:
            continue
        measure_staff_rows = [row for row in measure.get("rows") or []
                              if row.get("kind") == "staff"]
        deg = float(measure.get("deg") or system.get("deg") or 1.0)
        half = HEAD_HALF_DEG * deg
        box = measure.get("box") or [0, 0, 0, 0]
        crop_top = float(box[1])
        crop_bottom = float(box[3])
        for y, _hollow, staff_index in _expected_positions(
                bar, staff_rows, staff_rows[0].get("lines") or []):
            expected += 1
            row_box = (measure_staff_rows[staff_index].get("box")
                       if staff_index < len(measure_staff_rows) else None)
            row_top, row_bottom = ((float(row_box[1]), float(row_box[3]))
                                   if row_box else (crop_top, crop_bottom))
            inside = (y - half >= crop_top and y + half <= crop_bottom
                      and y - half >= row_top and y + half <= row_bottom)
            if inside:
                covered += 1
            elif len(missing) < 20:
                missing.append({"bar": int(bar["index"]), "staff": staff_index,
                                "y": round(y, 2),
                                "crop_top": crop_top, "crop_bottom": crop_bottom,
                                "row_top": row_top, "row_bottom": row_bottom})
    value = covered / expected if expected else 1.0
    return {"actual": covered, "expected": expected, "value": value,
            "status": "pass" if covered == expected else "record",
            "missing": missing}


def _count_actual(staff_cell: dict) -> dict[str, int]:
    heads = staff_cell.get("noteheads") or []
    flags = staff_cell.get("flags") or []
    return {
        "heads": len(heads),
        "hollow": sum(1 for head in heads if head.get("fill") == "hollow"),
        "stems": len(staff_cell.get("stems") or []),
        "beams": len(staff_cell.get("beams") or []),
        "flags": len(flags),
        "hooks": sum(int(flag.get("hook_index", 0)) for flag in flags),
    }


def expected_tie_arcs(truth: dict) -> dict[int, int]:
    """每小节 intra-bar tie 弧数：同一 string 上相邻音，前音 tieOrigin、当前音 tieFromPrevious。

    用 truth 的 bars/beats/notes 顺序推；跨小节 tie（前音在上一小节）不计。
    """
    arcs: dict[int, int] = {}
    for bar in truth["bars"]:
        last_by_string: dict[Any, dict[str, Any]] = {}
        count = 0
        for beat in bar["beats"]:
            for note in beat["notes"]:
                key = note.get("string")
                previous = last_by_string.get(key)
                if previous is not None and previous.get("tieOrigin") \
                        and note.get("tieFromPrevious"):
                    count += 1
                last_by_string[key] = note
        arcs[int(bar["index"])] = count
    return arcs


def truth_has_tie_marks(truth: dict) -> bool:
    """staff truth 是否带 tie 标注（tieOrigin/tieFromPrevious）；无标注的单元不能按 0 计。"""
    for bar in truth.get("bars") or []:
        for beat in bar.get("beats") or []:
            for note in beat.get("notes") or []:
                if note.get("tieOrigin") or note.get("tieFromPrevious"):
                    return True
    return False


def actual_tie_arcs(staff_dump: dict, bar_to_cell: dict[int, int]) -> dict[int, int] | None:
    """每小节 actual intra-bar tie 弧数（dump connectors kind=="tie"）。

    只数两端都在本格的弧；跨小节弧挂在 tie_in 所在格、另一端为 -1，与 expected 的
    intra-bar 口径不同，混进来会让 gallery bar54→55 多出 1 条。
    """
    cells = {int(cell["index"]): cell for cell in staff_dump.get("cells") or []}
    if not any("connectors" in cell for cell in cells.values()):
        return None  # schema <4 / C++ 弧检测未接线：pending，不伪造 0
    actual: dict[int, int] = {}
    for bar, cell_index in bar_to_cell.items():
        cell = cells.get(cell_index) or {}
        actual[int(bar)] = sum(
            1 for connector in (cell.get("connectors") or [])
            if isinstance(connector, dict) and connector.get("kind") == "tie"
            and int(connector.get("from_head", -1)) >= 0
            and int(connector.get("to_head", -1)) >= 0)
    return actual


def _tie_arcs_metric(truth: dict, staff_dump: dict,
                     bar_to_cell: dict[int, int]) -> dict[str, Any]:
    """tie 弧记录指标（record-only，不参与 verdict）：actual/expected/matched/diff_bars。"""
    expected_by_bar = expected_tie_arcs(truth)
    actual_by_bar = actual_tie_arcs(staff_dump, bar_to_cell)
    expected_total = sum(expected_by_bar.values())
    expected_nonzero = {bar: count for bar, count in expected_by_bar.items() if count}
    if actual_by_bar is None:
        return {
            "status": "record",
            "observed": "pending",
            "actual": None,
            "expected": expected_total,
            "matched": None,
            "expected_by_bar": expected_nonzero,
            "actual_by_bar": {},
            "diff_bars": [],
            "detail": ("staff dump 无 connectors 字段（旧 schema / C++ 弧检测未接线）："
                       "tie 弧记录 pending；expected 仅 intra-bar tie（跨小节 tie 不计）"),
        }
    if not truth_has_tie_marks(truth):
        # truth 没有 tie 标注的单元（kletka/night_dancer/hanabi 等）expected 恒 0；
        # 拿实际弧数对比会恒 fail，改成 pending，等 truth 补 tie 标注后再比较。
        return {
            "status": "record",
            "observed": "pending",
            "actual": sum(actual_by_bar.values()),
            "expected": 0,
            "matched": None,
            "expected_by_bar": {},
            "actual_by_bar": {bar: count for bar, count in actual_by_bar.items() if count},
            "diff_bars": [],
            "detail": ("staff truth 无 tie 标注（tieOrigin/tieFromPrevious 全缺）："
                       "expected 不可用，tie 弧记录 pending；actual 只数本格内弧"),
        }
    bars = sorted(set(expected_by_bar) | set(actual_by_bar))
    diff_bars = [
        {"bar": bar, "expected": expected_by_bar.get(bar, 0),
         "actual": actual_by_bar.get(bar, 0)}
        for bar in bars
        if expected_by_bar.get(bar, 0) != actual_by_bar.get(bar, 0)
    ]
    matched = sum(min(expected_by_bar.get(bar, 0), actual_by_bar.get(bar, 0))
                  for bar in bars)
    actual_total = sum(actual_by_bar.values())
    observed = "pass" if not diff_bars else "fail"
    detail = (f"tie 弧记录 actual={actual_total} expected={expected_total} "
              f"matched={matched}；expected 仅 intra-bar tie（同 string 相邻，前音 tieOrigin + "
              f"当前音 tieFromPrevious；跨小节 tie 不计）；弧检测先记录，稳定后再开硬门")
    if diff_bars:
        detail += "；diff bars=" + ", ".join(
            f"{item['bar']}:{item['actual']}/{item['expected']}" for item in diff_bars[:12])
    return {
        "status": "record",
        "observed": observed,
        "actual": actual_total,
        "expected": expected_total,
        "matched": matched,
        "expected_by_bar": expected_nonzero,
        "actual_by_bar": {bar: count for bar, count in actual_by_bar.items() if count},
        "diff_bars": diff_bars[:50],
        "detail": detail,
    }


def expected_slur_arcs(truth: dict) -> dict[int, int]:
    """每小节 intra-bar slur 弧数；truth 的 slur_ranges 是显式人工/GP 标注。

    只有 kind 缺省或为 "slur" 的独立 slur 计入；hammer / legato_slide 是另一类
    （H/P 或 sl. 的隐式弧），不能冒充独立 slur。
    """
    arcs: dict[int, int] = {int(bar["index"]): 0 for bar in truth.get("bars") or []}
    for item in truth.get("slur_ranges") or []:
        if isinstance(item, dict):
            if str(item.get("kind", "slur")) != "slur":
                continue
            bar = int(item.get("bar", 0))
        else:
            bar = int(item)
        arcs[bar] = arcs.get(bar, 0) + 1
    return arcs


def actual_slur_arcs(staff_dump: dict,
                     bar_to_cell: dict[int, int]) -> dict[int, int] | None:
    """每小节 actual intra-bar slur 弧数（dump connectors kind=="slur"）。"""
    cells = {int(cell["index"]): cell for cell in staff_dump.get("cells") or []}
    if not any("connectors" in cell for cell in cells.values()):
        return None
    actual: dict[int, int] = {}
    for bar, cell_index in bar_to_cell.items():
        cell = cells.get(cell_index) or {}
        actual[int(bar)] = sum(
            1 for connector in (cell.get("connectors") or [])
            if isinstance(connector, dict) and connector.get("kind") == "slur"
            and int(connector.get("from_head", -1)) >= 0
            and int(connector.get("to_head", -1)) >= 0)
    return actual


def _slur_arcs_metric(truth: dict, staff_dump: dict,
                      bar_to_cell: dict[int, int]) -> dict[str, Any]:
    """slur 弧记录指标（record-only，不参与 verdict）；truth 需显式 slur_ranges。"""
    if "slur_ranges" not in truth:
        return {"status": "record", "observed": "pending", "actual": None,
                "expected": None, "matched": None, "expected_by_bar": {},
                "actual_by_bar": {}, "diff_bars": [],
                "detail": "staff truth 无 slur_ranges；slur 弧记录 pending"}
    expected_by_bar = expected_slur_arcs(truth)
    actual_by_bar = actual_slur_arcs(staff_dump, bar_to_cell)
    if actual_by_bar is None:
        return {"status": "record", "observed": "pending", "actual": None,
                "expected": sum(expected_by_bar.values()), "matched": None,
                "expected_by_bar": {k: v for k, v in expected_by_bar.items() if v},
                "actual_by_bar": {}, "diff_bars": [],
                "detail": "staff dump 无 connectors（旧 schema）；slur 弧记录 pending"}
    # truth 只覆盖部分印刷小节（如 old_man 1–38 的 17 格）：范围外的检测弧不参与对比。
    actual_by_bar = {bar: count for bar, count in actual_by_bar.items()
                     if bar in expected_by_bar}
    bars = sorted(set(expected_by_bar) | set(actual_by_bar))
    diff_bars = [
        {"bar": bar, "expected": expected_by_bar.get(bar, 0),
         "actual": actual_by_bar.get(bar, 0)}
        for bar in bars
        if expected_by_bar.get(bar, 0) != actual_by_bar.get(bar, 0)
    ]
    expected_total = sum(expected_by_bar.values())
    actual_total = sum(actual_by_bar.values())
    matched = sum(min(expected_by_bar.get(bar, 0), actual_by_bar.get(bar, 0))
                  for bar in bars)
    detail = (f"slur 弧记录 actual={actual_total} expected={expected_total} "
              f"matched={matched}；expected 来自 truth.slur_ranges；record-only")
    if diff_bars:
        detail += "；diff bars=" + ", ".join(
            f"{item['bar']}:{item['actual']}/{item['expected']}" for item in diff_bars[:12])
    return {"status": "record", "observed": "pass" if not diff_bars else "fail",
            "actual": actual_total, "expected": expected_total, "matched": matched,
            "expected_by_bar": {k: v for k, v in expected_by_bar.items() if v},
            "actual_by_bar": {k: v for k, v in actual_by_bar.items() if v},
            "diff_bars": diff_bars[:50], "detail": detail}


def _optional_int(value: Any) -> int | None:
    return None if value is None else int(value)


def _normalize_slide_kind(kind: Any) -> str:
    value = str(kind or "").strip()
    return SLIDE_KIND_ALIASES.get(value, value)


def _slide_pair_from_raw(raw: Any) -> dict[str, Any] | None:
    """truth 的一条 slide pair -> 规范 dict（0-based beat；缺 string/fret 为 None）。

    - dict：{bar, from_beat, to_beat, from_string, from_fret, to_string, to_fret, kind}
      （legacy alias 来自 slur_ranges 时只有 bar/from_beat/to_beat/kind）；
    - legacy list：[[from_bar, from_beat], [to_bar, to_beat], kind]（v4 truth 的 beat 是
      1-based，归一化成 0-based）。
    """
    if isinstance(raw, dict):
        bar = int(raw.get("bar", 0))
        return {
            "bar": bar,
            "from_bar": int(raw.get("from_bar", bar)),
            "to_bar": int(raw.get("to_bar", bar)),
            "from_beat": _optional_int(raw.get("from_beat")),
            "to_beat": _optional_int(raw.get("to_beat")),
            "from_string": _optional_int(raw.get("from_string")),
            "from_fret": _optional_int(raw.get("from_fret")),
            "to_string": _optional_int(raw.get("to_string")),
            "to_fret": _optional_int(raw.get("to_fret")),
            "kind": _normalize_slide_kind(raw.get("kind")),
        }
    if isinstance(raw, (list, tuple)) and len(raw) >= 3:
        start, end = raw[0], raw[1]
        if not (isinstance(start, (list, tuple)) and isinstance(end, (list, tuple))
                and len(start) >= 2 and len(end) >= 2):
            return None
        return {
            "bar": int(start[0]),
            "from_bar": int(start[0]),
            "to_bar": int(end[0]),
            "from_beat": int(start[1]) - 1,
            "to_beat": int(end[1]) - 1,
            "from_string": None,
            "from_fret": None,
            "to_string": None,
            "to_fret": None,
            "kind": _normalize_slide_kind(raw[2]),
        }
    return None


def _slide_pair_key(entry: dict[str, Any]) -> tuple:
    base = (entry["kind"], entry["from_bar"], entry["from_beat"],
            entry["to_bar"], entry["to_beat"])
    if entry["from_string"] is None and entry["to_string"] is None:
        return base
    return base + (entry["from_string"], entry["from_fret"],
                   entry["to_string"], entry["to_fret"])


def _same_slide_pair(left: dict[str, Any], right: dict[str, Any]) -> bool:
    """同一 pair：kind/小节/beat 相同；一端缺 string/fret 时按已有坐标匹配。"""
    if (left["kind"] != right["kind"] or left["from_bar"] != right["from_bar"]
            or left["to_bar"] != right["to_bar"]):
        return False
    for field in ("from_beat", "to_beat"):
        a, b = left[field], right[field]
        if a is not None and b is not None and a != b:
            return False
    if left["from_string"] is not None and right["from_string"] is not None:
        return _slide_pair_key(left) == _slide_pair_key(right)
    return True


def normalized_slide_pairs(truth: dict) -> list[dict[str, Any]]:
    """归一化 truth.slide_pairs，并把 slur_ranges 的 legato/shift 旧别名并入（去重）。

    - kind 别名：legato -> legato_slide、shift -> shift_slide；
    - 旧单元 `slur_ranges kind:"legato_slide"` 归一化成 slide pair；若同一 pair 同时在
      `slide_pairs` 与 slur_ranges 出现，只保留一条，不双计；
    - 跨小节 pair 保留在列表里，由 expected_slide_pairs 排除。
    """
    pairs: list[dict[str, Any]] = []

    def add(raw: Any) -> None:
        entry = _slide_pair_from_raw(raw)
        if entry is None or entry["kind"] not in SLIDE_PAIR_KINDS:
            return
        if any(_same_slide_pair(entry, other) for other in pairs):
            return
        pairs.append(entry)

    for raw in truth.get("slide_pairs") or []:
        add(raw)
    for raw in truth.get("slur_ranges") or []:
        if isinstance(raw, dict):
            add(raw)
    return pairs


def expected_slide_pairs(truth: dict, kind: str) -> dict[int, int]:
    """每小节 intra-bar SlideTo 期望数；跨小节 pair（from_bar != to_bar）不计。"""
    counts: dict[int, int] = {int(bar["index"]): 0 for bar in truth.get("bars") or []}
    for entry in normalized_slide_pairs(truth):
        if entry["kind"] != kind or entry["from_bar"] != entry["to_bar"]:
            continue
        bar = int(entry["from_bar"])
        counts[bar] = counts.get(bar, 0) + 1
    return counts


def actual_slide_pairs(staff_dump: dict, bar_to_cell: dict[int, int],
                       kind: str) -> dict[int, int] | None:
    """每小节 actual SlideTo 数（cell.slide_pairs，kind 匹配且两端 head>=0）。"""
    cells = {int(cell["index"]): cell for cell in staff_dump.get("cells") or []}
    if not any("slide_pairs" in cell for cell in cells.values()):
        return None  # schema <6 / exe 未产出融合 slide pairs：pending，不伪造 0
    actual: dict[int, int] = {}
    for bar, cell_index in bar_to_cell.items():
        cell = cells.get(cell_index) or {}
        actual[int(bar)] = sum(
            1 for pair in cell.get("slide_pairs") or []
            if isinstance(pair, dict)
            and _normalize_slide_kind(pair.get("kind")) == kind
            and int(pair.get("from_head", -1)) >= 0
            and int(pair.get("to_head", -1)) >= 0)
    return actual


def _slide_pairs_metric(truth: dict, staff_dump: dict, bar_to_cell: dict[int, int],
                        kind: str) -> dict[str, Any]:
    """legato/shift SlideTo 指标（truth 覆盖即硬门；按 bar 计数 + P/R/F1）。"""
    entries = normalized_slide_pairs(truth)
    covered = "slide_pairs" in truth or any(entry["kind"] == kind for entry in entries)
    if not covered:
        return {
            "status": "pending", "observed": "pending", "gate": False,
            "actual": None, "expected": None, "matched": None,
            "precision": None, "recall": None, "f1": None,
            "expected_by_bar": {}, "actual_by_bar": {}, "diff_bars": [],
            "detail": (f"staff truth 无 slide_pairs 标注（kind={kind}）：SlideTo 记录 pending；"
                       "expected 未知，不按 0 计"),
        }
    expected_by_bar = expected_slide_pairs(truth, kind)
    expected_total = sum(expected_by_bar.values())
    expected_nonzero = {bar: count for bar, count in expected_by_bar.items() if count}
    actual_by_bar = actual_slide_pairs(staff_dump, bar_to_cell, kind)
    if actual_by_bar is None:
        return {
            "status": "pending", "observed": "pending", "gate": True,
            "actual": None, "expected": expected_total, "matched": None,
            "precision": None, "recall": None, "f1": None,
            "expected_by_bar": expected_nonzero, "actual_by_bar": {}, "diff_bars": [],
            "detail": (f"staff dump 无 slide_pairs 字段（旧 schema，exe 未产出融合 SlideTo）："
                       f"{kind} 评分 pending；expected={expected_total}；不伪造 actual=0"),
        }
    # 只比较 truth 覆盖的 bars（truth 只覆盖部分小节时，范围外的检测 pair 不计）。
    actual_by_bar = {bar: count for bar, count in actual_by_bar.items()
                     if bar in expected_by_bar}
    bars = sorted(set(expected_by_bar) | set(actual_by_bar))
    diff_bars = [
        {"bar": bar, "expected": expected_by_bar.get(bar, 0),
         "actual": actual_by_bar.get(bar, 0)}
        for bar in bars
        if expected_by_bar.get(bar, 0) != actual_by_bar.get(bar, 0)
    ]
    matched = sum(min(expected_by_bar.get(bar, 0), actual_by_bar.get(bar, 0))
                  for bar in bars)
    actual_total = sum(actual_by_bar.values())
    precision = matched / actual_total if actual_total else 1.0
    recall = matched / expected_total if expected_total else 1.0
    f1 = (2 * precision * recall / (precision + recall)
          if (precision + recall) else 0.0)
    status = "pass" if not diff_bars else "fail"
    detail = (f"{kind} SlideTo actual={actual_total} expected={expected_total} "
              f"matched={matched} P/R/F1={precision:.3f}/{recall:.3f}/{f1:.3f}；"
              "expected 来自 truth.slide_pairs（按 bar 计，legato/shift 分开）；硬门")
    if diff_bars:
        detail += "；diff bars=" + ", ".join(
            f"{item['bar']}:{item['actual']}/{item['expected']}" for item in diff_bars[:12])
    return {
        "status": status, "observed": status, "gate": True,
        "actual": actual_total, "expected": expected_total, "matched": matched,
        "precision": round(precision, 4), "recall": round(recall, 4), "f1": round(f1, 4),
        "expected_by_bar": expected_nonzero,
        "actual_by_bar": {bar: count for bar, count in actual_by_bar.items() if count},
        "diff_bars": diff_bars[:50], "detail": detail,
    }


def _is_single_raw_slide(slide: Any) -> bool:
    """raw slide 是否单侧/同 head（非 pair 候选）；已融合 pair 的 raw slide 不算。"""
    if not isinstance(slide, dict):
        return False
    from_head = int(slide.get("from_head", -1))
    to_head = int(slide.get("to_head", -1))
    return from_head < 0 or to_head < 0 or from_head == to_head


def expected_single_slides(truth: dict) -> dict[int, int] | None:
    """truth.single_slides（v4: {bar, beat, flag}）按 bar 计数；无该 key 返回 None。"""
    if "single_slides" not in truth:
        return None
    counts: dict[int, int] = {int(bar["index"]): 0 for bar in truth.get("bars") or []}
    for item in truth.get("single_slides") or []:
        bar = int(item.get("bar", 0)) if isinstance(item, dict) else int(item)
        counts[bar] = counts.get(bar, 0) + 1
    return counts


def actual_single_slides(staff_dump: dict,
                         bar_to_cell: dict[int, int]) -> dict[int, int] | None:
    """每小节 actual 单侧斜线数（raw slides 中 from_head==to_head 或一侧 <0）。"""
    cells = {int(cell["index"]): cell for cell in staff_dump.get("cells") or []}
    if not any("slides" in cell for cell in cells.values()):
        return None
    actual: dict[int, int] = {}
    for bar, cell_index in bar_to_cell.items():
        cell = cells.get(cell_index) or {}
        actual[int(bar)] = sum(1 for slide in cell.get("slides") or []
                               if _is_single_raw_slide(slide))
    return actual


def _single_slides_metric(truth: dict, staff_dump: dict,
                          bar_to_cell: dict[int, int]) -> dict[str, Any]:
    """单侧 slide 记录指标（record-only，不进 failures/verdict）。"""
    expected_by_bar = expected_single_slides(truth)
    if expected_by_bar is None:
        return {
            "status": "record", "observed": "pending", "gate": False,
            "actual": None, "expected": None, "matched": None,
            "precision": None, "recall": None, "f1": None,
            "expected_by_bar": {}, "actual_by_bar": {}, "diff_bars": [],
            "detail": "staff truth 无 single_slides；单侧 slide 记录 pending",
        }
    expected_total = sum(expected_by_bar.values())
    expected_nonzero = {bar: count for bar, count in expected_by_bar.items() if count}
    actual_by_bar = actual_single_slides(staff_dump, bar_to_cell)
    if actual_by_bar is None:
        return {
            "status": "record", "observed": "pending", "gate": False,
            "actual": None, "expected": expected_total, "matched": None,
            "precision": None, "recall": None, "f1": None,
            "expected_by_bar": expected_nonzero, "actual_by_bar": {}, "diff_bars": [],
            "detail": "staff dump 无 slides 字段（旧 schema）；单侧 slide 记录 pending",
        }
    actual_by_bar = {bar: count for bar, count in actual_by_bar.items()
                     if bar in expected_by_bar}
    bars = sorted(set(expected_by_bar) | set(actual_by_bar))
    diff_bars = [
        {"bar": bar, "expected": expected_by_bar.get(bar, 0),
         "actual": actual_by_bar.get(bar, 0)}
        for bar in bars
        if expected_by_bar.get(bar, 0) != actual_by_bar.get(bar, 0)
    ]
    matched = sum(min(expected_by_bar.get(bar, 0), actual_by_bar.get(bar, 0))
                  for bar in bars)
    actual_total = sum(actual_by_bar.values())
    precision = matched / actual_total if actual_total else 1.0
    recall = matched / expected_total if expected_total else 1.0
    f1 = (2 * precision * recall / (precision + recall)
          if (precision + recall) else 0.0)
    detail = (f"单侧 slide 记录 actual={actual_total} expected={expected_total} "
              f"matched={matched} P/R/F1={precision:.3f}/{recall:.3f}/{f1:.3f}；"
              "expected 来自 truth.single_slides；actual 为 raw slides 中 from_head==to_head "
              "或一侧<0 的斜线（不含已融合 pair 斜线）；record-only，不进 verdict")
    if diff_bars:
        detail += "；diff bars=" + ", ".join(
            f"{item['bar']}:{item['actual']}/{item['expected']}" for item in diff_bars[:12])
    return {
        "status": "record", "observed": "pass" if not diff_bars else "fail", "gate": False,
        "actual": actual_total, "expected": expected_total, "matched": matched,
        "precision": round(precision, 4), "recall": round(recall, 4), "f1": round(f1, 4),
        "expected_by_bar": expected_nonzero,
        "actual_by_bar": {bar: count for bar, count in actual_by_bar.items() if count},
        "diff_bars": diff_bars[:50], "detail": detail,
    }


def _gp5_marks_metric(expected_measure: dict[str, Any] | None,
                      staff_dump: dict[str, Any]) -> dict[str, Any]:
    """GP5 expected/measure.json -> staff slide/tie 记录指标。

    expected 的 slide 来自 `note.effect.slides`，tie 来自 `NoteType.tie` 的 `tie_in`；
    这里是 record-only：staff 侧 slide 与 tie 弧的显示数量尚未完成坐标级校准，不参与 verdict。
    """
    if not expected_measure:
        return {"status": "record", "observed": "pending", "detail": "无 expected/measure.json"}
    expected_by_cell: dict[int, dict[str, int]] = {}
    for cell in expected_measure.get("cells") or []:
        index = int(cell.get("index", 0))
        slides = 0
        ties = 0
        for beat in cell.get("beats") or []:
            for note in beat.get("notes") or []:
                slides += len(note.get("slides") or [])
                if note.get("tie_in") or note.get("tieFromPrevious"):
                    ties += 1
        expected_by_cell[index] = {"slides": slides, "ties": ties}
    actual_by_cell: dict[int, dict[str, int]] = {}
    dump_cells = {int(cell.get("index", 0)): cell for cell in staff_dump.get("cells") or []}
    # 只比较 truth_scope 覆盖的显示格；staff 图/记谱范围可能比 GP5 truth 的
    # printed_from..printed_to 更长，truth 外的小节不应被误算成误报。
    for index in expected_by_cell:
        cell = dump_cells.get(index) or {}
        # 语义 slide 数 = 融合 slide_pairs（legato/shift，一条只算一次）+ raw 单侧/同 head
        # 斜线；raw slides 里属于 pair 候选的斜线不重复计。
        pair_slides = sum(
            1 for pair in cell.get("slide_pairs") or []
            if isinstance(pair, dict)
            and int(pair.get("from_head", -1)) >= 0
            and int(pair.get("to_head", -1)) >= 0)
        single_slides = sum(1 for slide in cell.get("slides") or []
                            if _is_single_raw_slide(slide))
        actual_by_cell[index] = {
            "slides": pair_slides + single_slides,
            "ties": sum(1 for connector in (cell.get("connectors") or [])
                        if isinstance(connector, dict) and connector.get("kind") == "tie"),
        }
    cells = sorted(expected_by_cell)
    expected_slides = sum(item["slides"] for item in expected_by_cell.values())
    expected_ties = sum(item["ties"] for item in expected_by_cell.values())
    actual_slides = sum(item["slides"] for item in actual_by_cell.values())
    actual_ties = sum(item["ties"] for item in actual_by_cell.values())
    diff = [
        {"cell": cell,
         "slides": [actual_by_cell.get(cell, {}).get("slides", 0),
                    expected_by_cell.get(cell, {}).get("slides", 0)],
         "ties": [actual_by_cell.get(cell, {}).get("ties", 0),
                  expected_by_cell.get(cell, {}).get("ties", 0)]}
        for cell in cells
        if actual_by_cell.get(cell, {}).get("slides", 0) !=
           expected_by_cell.get(cell, {}).get("slides", 0)
        or actual_by_cell.get(cell, {}).get("ties", 0) !=
           expected_by_cell.get(cell, {}).get("ties", 0)
    ]
    # V 的 GP truth 转写不带 slide（与 tab_slide_notes 同口径）：只记录，不因 slide 差异判 fail。
    slides_record_only = str(expected_measure.get("class") or "") == "V"
    slides_ok = actual_slides == expected_slides
    ties_ok = actual_ties == expected_ties
    observed = "pass" if ties_ok and (slides_ok or slides_record_only) else "fail"
    detail = ("expected 由 GP5 effect.slides / NoteType.tie 派生；实际 slides 取 "
              "staff.json slide_pairs（legato/shift，一条只算一次）+ raw 单侧/同 head 斜线 "
              "(from_head==to_head 或一侧<0)，raw pair 候选不重复计；ties 取 "
              "connectors(kind=tie)。跨小节 tie 挂在右格（tie_in 所在小节），"
              "逐格会有归属差；当前 record-only，不参与 verdict")
    if slides_record_only and not slides_ok:
        detail += "；V truth 无 slide 记录（GP 转写缺），staff slide 只记录"
    return {
        "status": "record",
        "observed": observed,
        "slides": {"expected": expected_slides, "actual": actual_slides,
                   "matched": min(expected_slides, actual_slides)},
        "ties": {"expected": expected_ties, "actual": actual_ties,
                 "matched": min(expected_ties, actual_ties)},
        "slides_record_only": slides_record_only,
        "diff_cells": diff[:50],
        "detail": detail,
    }


def _relation_truth_bars(truth: dict) -> list[dict]:
    """relation_only 的 truth 兼容：v4 truth.json 用 measures[] 与 tie/tieFromPrevious 命名。

    只保留关系评分需要的 index/beats/notes 与 tie 标记；不读 detector 输出。
    """
    bars = truth.get("bars")
    if bars is not None:
        return bars
    result: list[dict] = []
    for measure in truth.get("measures") or []:
        beats = []
        for beat in measure.get("beats") or []:
            notes = []
            for note in beat.get("notes") or []:
                item = dict(note)
                item["tieOrigin"] = bool(note.get("tieOrigin", note.get("tie")))
                item["tieFromPrevious"] = bool(note.get("tieFromPrevious"))
                notes.append(item)
            beats.append({**beat, "notes": notes})
        result.append({"index": int(measure["index"]), "beats": beats})
    return result


def evaluate(truth: dict, staff_dump: dict, skeleton_dump: Any,
             accidental_bars: tuple[int, int] | None = (60, 66),
             gated_counts: bool = True,
             expected_measure: dict[str, Any] | None = None,
             relation_only: bool = False) -> dict[str, Any]:
    """staff truth 门。

    relation_only=True 时只评关系项（legato/shift SlideTo 硬门 + tie/slur/single/gp5
    记录），跳过符头/空心/符干横梁计数/临时记号/缺小节等结构门：P/slur_tie_slide_stress
    的 truth 以 measures[] 记关系（notes 无 writtenPitch/hollow），且 skeleton 缺 bar 48
    是已知缺陷。结构门口径不变。
    """
    if hasattr(skeleton_dump, "systems") and hasattr(skeleton_dump, "measures"):
        skeleton = {"systems": skeleton_dump.systems, "measures": skeleton_dump.measures}
    else:
        skeleton = skeleton_dump
    systems = {int(system["index"]): system for system in skeleton["systems"]}
    measures = {int(measure["index"]): measure for measure in skeleton["measures"]}
    cells = {int(cell["index"]): cell for cell in staff_dump["cells"]}
    truth_bars = _relation_truth_bars(truth) if relation_only else list(truth["bars"])
    truth_view = dict(truth, bars=truth_bars)
    bars = cell_to_bar(skeleton, truth_view)
    bar_to_cell = {bar: cell for cell, bar in bars.items()}
    expected_by_bar = {} if relation_only else expected_counts(truth)

    failures: list[str] = []
    pending: list[str] = []
    head_recall_expected = 0
    head_recall_matched = 0
    head_extra = 0
    hollow_expected = 0
    hollow_matched = 0
    count_mismatch: list[dict[str, Any]] = []
    accidental_checks: list[dict[str, Any]] = []
    missing_bars: list[int] = []
    actual_totals = {key: 0 for key in COUNT_KEYS}

    if not relation_only:
        for bar in truth_bars:
            number = int(bar["index"])
            cell_index = bar_to_cell.get(number)
            if cell_index is None:
                missing_bars.append(number)
                head_recall_expected += sum(len(beat["notes"]) for beat in bar["beats"])
                continue
            cell = cells.get(cell_index) or {}
            measure = measures[cell_index]
            system = systems[int(measure["system"])]
            system_staff_rows = _staff_rows(system)
            lines = system["rows"][0]["lines"]
            expected_heads = [(y, hollow) for y, hollow, _staff in
                              _expected_positions(bar, system_staff_rows, lines)]
            detected_heads = [
                (float(measure["box"][1]) + float(head["cy"]),
                 head.get("fill") == "hollow")
                for head in (cell.get("noteheads") or [])
            ]
            matched, extra = _match_heads(expected_heads, detected_heads)
            head_recall_expected += len(expected_heads)
            head_recall_matched += matched
            head_extra += extra
            hollow_expected += sum(1 for _, hollow in expected_heads if hollow)
            expected = expected_by_bar[number]
            # truth 可显式覆盖某小节的符干/横梁/符尾计数（换引擎、手动画梁/断梁时用）。
            override = bar.get("counts")
            if isinstance(override, dict):
                expected = {key: int(override.get(key, expected[key])) for key in COUNT_KEYS}
            actual = _count_actual(cell)
            for key in COUNT_KEYS:
                actual_totals[key] += int(actual[key])
            for key in COUNT_KEYS:
                if int(expected[key]) != int(actual[key]):
                    count_mismatch.append({"bar": number, "key": key,
                                           "expected": int(expected[key]),
                                           "actual": int(actual[key])})
            if accidental_bars is not None and accidental_bars[0] <= number <= accidental_bars[1]:
                signs_expected = expected_signs(bar)
                detected = Counter(accidental["kind"]
                                   for accidental in (cell.get("accidentals") or []))
                ok = signs_expected == detected
                accidental_checks.append({"bar": number, "expected": dict(signs_expected),
                                          "detected": dict(detected), "ok": ok})
                if not ok:
                    failures.append(f"bar {number}: accidental mismatch "
                                    f"expected={dict(signs_expected)} detected={dict(detected)}")

        # hollow 正确匹配：用同一贪心对重新统计（hollow 匹配数 = 匹配上的空心符头）。
        hollow_matched = 0
        for bar in truth_bars:
            number = int(bar["index"])
            cell_index = bar_to_cell.get(number)
            if cell_index is None:
                continue
            cell = cells.get(cell_index) or {}
            measure = measures[cell_index]
            system = systems[int(measure["system"])]
            system_staff_rows = _staff_rows(system)
            lines = system["rows"][0]["lines"]
            expected_heads = [(y, hollow) for y, hollow, _staff in
                              _expected_positions(bar, system_staff_rows, lines)]
            detected_heads = [
                (float(measure["box"][1]) + float(head["cy"]),
                 head.get("fill") == "hollow")
                for head in (cell.get("noteheads") or [])
            ]
            used = [False] * len(detected_heads)
            for y, hollow in expected_heads:
                for index, (dy, dfill) in enumerate(detected_heads):
                    if used[index] or abs(dy - y) > HEAD_TOLERANCE_PX or dfill != hollow:
                        continue
                    used[index] = True
                    if hollow:
                        hollow_matched += 1
                    break

        missing = head_recall_expected - head_recall_matched
        bars_expected = len(truth_bars)
        bars_present = len(bars)
        if missing_bars:
            failures.append("missing bars: " + ", ".join(str(bar) for bar in missing_bars))
        if missing or head_extra:
            failures.append(f"heads missing={missing} extra={head_extra}")
        if hollow_matched != hollow_expected:
            failures.append(f"hollow matched={hollow_matched} expected={hollow_expected}")
        if gated_counts:
            for item in count_mismatch[:40]:
                failures.append(f"bar {item['bar']}: {item['key']} expected={item['expected']} "
                                f"actual={item['actual']}")
        checks = {
            "exit_ok": True,
            "staff_dump_present": True,
            "review_page_review": True,
            "staff_bars_present": bars_present >= bars_expected and not missing_bars,
            "staff_heads_exact": missing == 0 and head_extra == 0,
            "staff_hollow_exact": hollow_matched == hollow_expected,
            "staff_counts_exact": (not count_mismatch) if gated_counts else None,
            "staff_counts_recorded": not count_mismatch,
            "staff_accidentals_scope_exact": (
                all(item["ok"] for item in accidental_checks) if accidental_bars is not None
                else None),
        }
        head_metrics = {
            "head_recall": {"actual": head_recall_matched,
                            "expected": head_recall_expected,
                            "value": head_recall_matched / max(1, head_recall_expected),
                            "status": "pass" if missing == 0 else "fail"},
            "head_precision_extra": {"actual": head_extra, "status":
                                     "pass" if head_extra == 0 else "fail"},
            "hollow": {"actual": hollow_matched, "expected": hollow_expected,
                       "status": "pass" if hollow_matched == hollow_expected else "fail"},
            "counts_mismatch_bars": {"actual": len({item["bar"] for item in count_mismatch}),
                                     "value": len(count_mismatch),
                                     "status": ("pass" if not count_mismatch
                                                else "fail" if gated_counts else "record")},
            "accidentals": {"bars": len(accidental_checks),
                            "failed": sum(1 for item in accidental_checks
                                          if not item["ok"]),
                            "status": ("record" if accidental_bars is None else
                                       "pass" if all(item["ok"] for item in
                                                     accidental_checks) else "fail")},
            "crop_head_coverage": _crop_head_coverage(truth_view, systems, measures,
                                                      bar_to_cell),
            "expected_totals": {
                key: sum((bar.get("counts") or {}).get(key, bar[key])
                         for bar in expected_by_bar.values())
                for key in COUNT_KEYS},
            "actual_totals": actual_totals,
        }
    else:
        bars_expected = len(truth_bars)
        bars_present = len(bars)
        checks = {
            "exit_ok": True,
            "staff_dump_present": True,
            "review_page_review": True,
            "staff_bars_present": None,
            "staff_heads_exact": None,
            "staff_hollow_exact": None,
            "staff_counts_exact": None,
            "staff_counts_recorded": None,
            "staff_accidentals_scope_exact": None,
        }
        head_metrics = {
            "head_recall": {"actual": None, "expected": None, "value": None,
                            "status": "record"},
            "head_precision_extra": {"actual": None, "status": "record"},
            "hollow": {"actual": None, "expected": None, "status": "record"},
            "counts_mismatch_bars": {"actual": None, "value": None, "status": "record"},
            "accidentals": {"bars": 0, "failed": 0, "status": "record"},
            "crop_head_coverage": {"actual": None, "expected": None, "value": None,
                                   "status": "record", "missing": []},
            "expected_totals": {key: 0 for key in COUNT_KEYS},
            "actual_totals": {key: 0 for key in COUNT_KEYS},
        }

    legato_metric = _slide_pairs_metric(truth_view, staff_dump, bar_to_cell, "legato_slide")
    shift_metric = _slide_pairs_metric(truth_view, staff_dump, bar_to_cell, "shift_slide")
    relation_metrics = {
        "tie_arcs": _tie_arcs_metric(truth_view, staff_dump, bar_to_cell),
        "slur_arcs": _slur_arcs_metric(truth_view, staff_dump, bar_to_cell),
        "legato_slide_to": legato_metric,
        "shift_slide_to": shift_metric,
        "single_slides": _single_slides_metric(truth_view, staff_dump, bar_to_cell),
        "gp5_marks": _gp5_marks_metric(expected_measure, staff_dump),
    }
    for name, metric in (("legato_slide_to", legato_metric),
                         ("shift_slide_to", shift_metric)):
        if metric.get("status") == "fail":
            failures.append(
                f"{name} actual={metric['actual']} expected={metric['expected']} "
                f"matched={metric['matched']} diff bars=" + ", ".join(
                    f"{item['bar']}:{item['actual']}/{item['expected']}"
                    for item in metric.get("diff_bars") or []))
        elif metric.get("status") == "pending" and metric.get("gate"):
            pending.append(metric.get("detail", f"{name} pending"))

    if failures:
        status = "fail"
    elif pending:
        status = "pending"
    else:
        status = "pass"
    return {
        "status": status,
        "gated_counts": gated_counts,
        "relation_only": relation_only,
        "checks": checks,
        "metrics": {
            **head_metrics,
            **relation_metrics,
            "bars": {"expected": bars_expected, "present": bars_present},
        },
        "failures": failures,
        "pending": pending,
        "count_mismatch": count_mismatch[:100],
        "accidental_checks": accidental_checks,
    }


def load_truth(unit_path: Path, manifest: dict) -> dict:
    relative = (manifest.get("staff_truth") or {}).get("truth")
    if not relative:
        raise ValueError(f"manifest 缺 staff_truth.truth: {unit_path}")
    path = unit_path / relative
    return json.loads(path.read_text(encoding="utf-8"))
