"""staff truth 关系标记评分（从 staff.py 拆出）：tie/slur 弧、slide pairs、单侧 slide、truth-marks。

独立于 staff.py 的结构/计数/符头门；evaluate 汇总这里产出的 metric dict（键/取整/截断口径不变）。
"""

from __future__ import annotations

from typing import Any

SLIDE_PAIR_KINDS = ("legato_slide", "shift_slide")
SLIDE_KIND_ALIASES = {"legato": "legato_slide", "shift": "shift_slide"}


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


def _truth_marks_metric(expected_measure: dict[str, Any] | None,
                      staff_dump: dict[str, Any]) -> dict[str, Any]:
    """truth expected/measure.json -> staff slide/tie 记录指标。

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
    # 只比较 truth_scope 覆盖的显示格；staff 图/记谱范围可能比 truth 的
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
    detail = ("expected 由 truth 的 slides / tie 字段 派生；实际 slides 取 "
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
