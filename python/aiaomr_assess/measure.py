"""measure 层 assessment：dump 解析 + plan §6.3 指标/门。

dump 契约见 include/aiaomr/measure/api.hpp 与 src/measure/api.cpp::to_json：

    <dump>/measure/measure.json = {
        schema_version, layer="measure",
        summary: {measures, beats, notes, abstained},
        measures: [{index, expanded_index, beats[], evidence[], abstain|null, warnings[]}]
    }
    beats[] = {tick, duration_ticks, rest, notes[{tick,duration_ticks,string,fret,tie_in,tie_out}]}

M3a 的桩会对合法裁片显式 abstain{not_implemented}；本 loader 对缺字段/旧 schema 保持容忍：
- 有 `abstain` 字段 → 视为已接线，弃权按覆盖/abstain_rate 记 FAIL/记录；
- 完全没有 beats/abstain 字段 → 判定字段未接线，相关指标标 pending（不崩、不造假）。
"""
from __future__ import annotations

import hashlib
import json
from dataclasses import dataclass, field
from pathlib import Path
from typing import Any

from . import measure_expected as measure_expected_loader
from . import measure_truth as measure_truth_loader
from . import skeleton as skeleton_mod

STATUS_PASS = "pass"
STATUS_FAIL = "fail"
STATUS_PENDING = "pending"
STATUS_ERROR = "error"

GATE_METRICS = (
    "note_f1",
    "bar_duration_ok",
    "measure_coverage",
    "fabrication",
    "multi_rest_expansion",
    "crop_ok",
    "deterministic",
    "fatal_free",
)
RECORD_METRICS = ("onset_f1", "abstain_rate", "beats", "notes")

# 计划 §6.3 的默认门；assessment/thresholds.toml [measure] 覆盖。
DEFAULT_THRESHOLDS: dict[str, Any] = {
    "note_f1": 0.95,
    "onset_f1": 0.0,          # 记录项，不设门
    "bar_duration_ok": 0.98,
    "measure_coverage": 1.0,
    "fabrication": 0,
    "multi_rest_expansion": "exact",
}
TICK_RATIO_CANDIDATES = (0.25, 0.5, 1.0, 2.0, 4.0)


class MeasureDumpError(RuntimeError):
    """measure dump 缺失/不可解析（工具或数据错误，退出码 2）。"""


@dataclass
class MeasureDump:
    dump_dir: Path
    raw: dict[str, Any]
    measures: list[dict[str, Any]] = field(default_factory=list)
    summary: dict[str, Any] = field(default_factory=dict)
    wired: dict[str, bool] = field(default_factory=dict)
    pending: list[str] = field(default_factory=list)

    def by_index(self) -> dict[int, dict[str, Any]]:
        return {int(measure["index"]): measure for measure in self.measures}


def _read_json(path: Path) -> Any:
    try:
        return json.loads(path.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError) as exc:
        raise MeasureDumpError(f"measure dump 读取失败: {path}: {exc}") from exc


def _as_list(value: Any) -> list[Any]:
    return value if isinstance(value, list) else []


def _as_dict(value: Any) -> dict[str, Any]:
    return value if isinstance(value, dict) else {}


def load_measure_thresholds(root: Path | None = None) -> dict[str, Any]:
    """读 assessment/thresholds.toml [measure]；缺省回退 DEFAULT_THRESHOLDS。"""
    base = Path(root) if root else Path(__file__).resolve().parents[2] / "assessment"
    path = base / "thresholds.toml"
    thresholds = dict(DEFAULT_THRESHOLDS)
    try:
        import tomli  # Python 3.10 无 tomllib
    except ImportError:  # pragma: no cover - venv 已装 tomli
        return thresholds
    try:
        data = tomli.loads(path.read_text(encoding="utf-8"))
    except (OSError, ValueError):
        return thresholds
    section = data.get("measure") if isinstance(data, dict) else None
    if isinstance(section, dict):
        for key, value in section.items():
            if key in thresholds:
                thresholds[key] = value
    return thresholds


def _normalize_abstain(value: Any) -> str | None:
    if value is None:
        return None
    if isinstance(value, str):
        return value
    if isinstance(value, dict):
        return str(value.get("reason") or "abstain")
    return str(value)


def _normalize_notes(beat: dict[str, Any]) -> list[dict[str, Any]]:
    notes: list[dict[str, Any]] = []
    raw_notes = beat.get("notes")
    if isinstance(raw_notes, list):
        for item in raw_notes:
            if isinstance(item, dict):
                notes.append({
                    "string": int(item.get("string", 0) or 0),
                    "fret": int(item.get("fret", 0) or 0),
                    "tie_in": bool(item.get("tie_in")),
                    "tie_out": bool(item.get("tie_out")),
                    "tick": int(item.get("tick", 0) or 0),
                })
            elif isinstance(item, (list, tuple)) and len(item) >= 2:
                notes.append({"string": int(item[0]), "fret": int(item[1]),
                              "tie_in": False, "tie_out": False, "tick": 0})
    else:
        # 旧 stub 形态（Beat{strings,frets} 并行数组）容忍。
        strings = _as_list(beat.get("strings"))
        frets = _as_list(beat.get("frets"))
        for string, fret in zip(strings, frets):
            notes.append({"string": int(string), "fret": int(fret),
                          "tie_in": False, "tie_out": False, "tick": 0})
    return notes


def _normalize_beats(raw_beats: Any) -> list[dict[str, Any]]:
    beats: list[dict[str, Any]] = []
    for raw in _as_list(raw_beats):
        if not isinstance(raw, dict):
            continue
        beats.append({
            "tick": int(raw.get("tick", raw.get("onset_tick", 0)) or 0),
            "duration_ticks": int(raw.get("duration_ticks", raw.get("duration", 0)) or 0),
            "rest": bool(raw.get("rest")),
            "notes": _normalize_notes(raw),
        })
    beats.sort(key=lambda item: item["tick"])
    return beats


def _normalize_measure(raw: dict[str, Any], position: int) -> dict[str, Any]:
    index = raw.get("index")
    if index is None:
        index = position + 1
    return {
        "index": int(index),
        "expanded_index": int(raw.get("expanded_index", index) or index),
        "abstain": _normalize_abstain(raw.get("abstain")),
        "beats": _normalize_beats(raw.get("beats")),
        "evidence": [item for item in _as_list(raw.get("evidence")) if isinstance(item, dict)],
        "warnings": [item for item in _as_list(raw.get("warnings")) if isinstance(item, dict)],
        "raw": raw,
    }


def load_measure_dump(dump_dir: Path) -> MeasureDump | None:
    path = Path(dump_dir) / "measure.json"
    if not path.is_file():
        return None
    raw = _read_json(path)
    if isinstance(raw, list):
        raw = {"measures": raw}
    if not isinstance(raw, dict):
        raise MeasureDumpError(f"measure.json 顶层必须是 object/list: {path}")
    if raw.get("layer") not in (None, "measure"):
        raise MeasureDumpError(f"measure.json layer={raw.get('layer')!r} 不是 measure: {path}")
    raw_measures = _as_list(raw.get("measures"))
    measures: list[dict[str, Any]] = []
    for position, item in enumerate(raw_measures):
        if isinstance(item, dict):
            measures.append(_normalize_measure(item, position))
    if measures:
        # 0-based dump 容忍：整体平移成 1 起（跨页连续 index）。
        if min(measure["index"] for measure in measures) == 0:
            for measure in measures:
                measure["index"] += 1
                measure["expanded_index"] += 1
        measures.sort(key=lambda measure: (measure["index"], measure["expanded_index"]))
    has_abstain_field = any("abstain" in measure["raw"] for measure in measures)
    has_beats_field = any("beats" in measure["raw"] for measure in measures)
    wired = {
        # 显式 abstain 或 beats 字段存在即视为契约已接线（M3a 桩：全是 abstain）。
        "measure_dump": True,
        "fields": has_abstain_field or has_beats_field,
        "beats": any(bool(measure["beats"]) for measure in measures),
    }
    pending: list[str] = []
    if not wired["fields"]:
        pending.append(
            "measure.json 缺 abstain/beats 字段：measure 契约未接线（M3a），相关指标 pending")
    if measures and not wired["beats"] and not has_abstain_field:
        pending.append("measure.json 没有 beats 也没有 abstain：读谱结果不可判定")
    summary = _as_dict(raw.get("summary"))
    return MeasureDump(dump_dir=Path(dump_dir), raw=raw, measures=measures, summary=summary,
                       wired=wired, pending=pending)


def canonical_digest(dump_dir: Path) -> dict[str, Any]:
    """稳定 hash：measure.json 规范化 JSON + 全部 overlay PNG 字节。"""
    dump_dir = Path(dump_dir)
    path = dump_dir / "measure.json"
    if not path.is_file():
        raise MeasureDumpError(f"measure.json 不存在: {path}")
    raw = _read_json(path)
    canonical = json.dumps(raw, sort_keys=True, separators=(",", ":"), ensure_ascii=False)
    digest = hashlib.sha256(canonical.encode("utf-8")).hexdigest()
    overlays: list[tuple[str, str]] = []
    for overlay in sorted(dump_dir.glob("measure_*.overlay.png")):
        overlays.append((overlay.name, hashlib.sha256(overlay.read_bytes()).hexdigest()))
    overlay_digest = hashlib.sha256(
        "\n".join(f"{name}:{value}" for name, value in overlays).encode("utf-8")).hexdigest()
    return {
        "measure_json_sha256": digest,
        "overlays_sha256": overlay_digest,
        "overlay_count": len(overlays),
        "combined_sha256": hashlib.sha256(
            f"{digest}\n{overlay_digest}".encode()).hexdigest(),
    }


def _metric(status: str, *, gate: bool, actual: Any = None, expected: Any = None,
            detail: str = "", value: Any = None) -> dict[str, Any]:
    payload: dict[str, Any] = {"status": status, "gate": gate, "detail": detail}
    if actual is not None or expected is not None:
        payload["actual"] = actual
        payload["expected"] = expected
    if value is not None:
        payload["value"] = value
    return payload


def _snap_ratio(ratios: list[float]) -> tuple[float, bool]:
    ratios = [ratio for ratio in ratios if ratio > 0]
    if not ratios:
        return 1.0, False
    ratios.sort()
    median = ratios[len(ratios) // 2]
    for candidate in TICK_RATIO_CANDIDATES:
        if abs(median - candidate) <= max(0.05, candidate * 0.1):
            return candidate, abs(median - candidate) <= 1e-9
    return round(median, 4), False


def infer_tick_ratio(dump: MeasureDump,
                     expected: dict[str, Any]) -> tuple[float | None, str]:
    """反推 C++ tick 分辨率 / expected tick 分辨率（默认 480）的比值。

    C++ MeasureContext.ticks_per_beat 可能用 480/960 等；measure.json 不序列化该值，
    用「可读小节 sum(duration_ticks) vs expected bar_ticks」反推并 snap 到常见比值。
    没有可读小节可反推时返回 None（不假装 1.0）。
    """
    bars = measure_expected_loader.expected_bar_ticks(expected)
    actual = dump.by_index()
    ratios: list[float] = []
    for index, bar_ticks in bars.items():
        measure = actual.get(index)
        if measure is None or measure["abstain"] or not measure["beats"]:
            continue
        total = sum(int(beat["duration_ticks"]) for beat in measure["beats"])
        if total > 0 and bar_ticks > 0:
            ratios.append(total / bar_ticks)
    if not ratios:
        return None, "无可读小节反推 tick 分辨率（ratio=None；M3a 桩全 abstain 属预期）"
    ratio, exact = _snap_ratio(ratios)
    detail = (f"tick 比值={ratio}（C++ tpb / expected tpb）"
              + ("" if exact else "，非标准分辨率（按样本中位数归一化）"))
    return ratio, detail


def _scaled_tick(tick: int, ratio: float | None) -> int:
    if not ratio:
        return int(tick)
    return round(int(tick) / ratio)


def _actual_note_set(dump: MeasureDump, ratio: float | None,
                     scope: set[int] | None = None) -> set[tuple[int, int, int, int]]:
    notes: set[tuple[int, int, int, int]] = set()
    for measure in dump.measures:
        if scope is not None and int(measure["index"]) not in scope:
            continue
        if measure["abstain"]:
            continue
        for beat in measure["beats"]:
            for note in beat["notes"]:
                tick = int(note.get("tick", 0) or 0) or int(beat["tick"])
                notes.add((int(measure["index"]), _scaled_tick(tick, ratio),
                           int(note["string"]), int(note["fret"])))
    return notes


def _actual_onset_set(dump: MeasureDump, ratio: float | None,
                      scope: set[int] | None = None) -> set[tuple[int, int]]:
    onsets: set[tuple[int, int]] = set()
    for measure in dump.measures:
        if scope is not None and int(measure["index"]) not in scope:
            continue
        if measure["abstain"]:
            continue
        for beat in measure["beats"]:
            onsets.add((int(measure["index"]), _scaled_tick(int(beat["tick"]), ratio)))
    return onsets


def _prf(expected: set[Any], actual: set[Any]) -> tuple[float, int, int, int]:
    matched = expected & actual
    tp = len(matched)
    fn = len(expected - matched)
    fp = len(actual - matched)
    denominator = 2 * tp + fp + fn
    f1 = (2.0 * tp / denominator) if denominator else 1.0
    return f1, tp, fp, fn


def _check_crops(skeleton_dump: skeleton_mod.SkeletonDump | None,
                 expected: dict[str, Any]) -> dict[str, Any]:
    cells = measure_expected_loader.expected_cells(expected)
    if skeleton_dump is None:
        return _metric(STATUS_FAIL, gate=True,
                       detail="skeleton dump 缺失，无法校验 measure 输入裁片")
    problems: list[str] = []
    measures = sorted(skeleton_dump.measures, key=lambda item: int(item.get("index", 0)))
    if len(measures) < len(cells):
        problems.append(f"skeleton measures={len(measures)} < expected cells={len(cells)}")
    crop_count = 0
    for measure in measures:
        index = int(measure.get("index", 0))
        crop = skeleton_dump.dump_dir / f"measure_{index}.crop.png"
        if not crop.is_file():
            problems.append(f"measure {index}: 缺裁片 {crop.name}")
            continue
        size = skeleton_mod._png_size(crop)
        if size is None or size[0] <= 0 or size[1] <= 0:
            problems.append(f"measure {index}: 裁片非空图校验失败")
            continue
        box = measure.get("box")
        if not isinstance(box, (list, tuple)) or len(box) != 4:
            problems.append(f"measure {index}: box 非法 {box!r}")
            continue
        try:
            x0, y0, x1, y1 = (int(value) for value in box)
        except (TypeError, ValueError):
            problems.append(f"measure {index}: box 非整数 {box!r}")
            continue
        if x1 <= x0 or y1 <= y0:
            problems.append(f"measure {index}: box 为空 {box!r}")
        crop_count += 1
    status = STATUS_PASS if not problems else STATUS_FAIL
    detail = (f"skeleton 裁片 {crop_count}/{len(measures)} 非空/框合法，"
              f"覆盖 expected cells {len(cells)}"
              if not problems else "; ".join(problems[:6]))
    return _metric(status, gate=True, actual=crop_count, expected=len(measures),
                   detail=detail)


def _deterministic(dump: MeasureDump, second_dump_dir: Path | None,
                   enabled: bool) -> dict[str, Any]:
    first = canonical_digest(dump.dump_dir)
    if not enabled:
        return _metric(STATUS_PENDING, gate=True, value=first,
                       detail="--no-deterministic：跳过第二跑 hash 对比")
    if second_dump_dir is None:
        return _metric(STATUS_PENDING, gate=True, value=first,
                       detail="没有第二跑 measure dump")
    second = canonical_digest(second_dump_dir)
    if first["combined_sha256"] == second["combined_sha256"]:
        return _metric(STATUS_PASS, gate=True, value=first,
                       detail=f"两跑 hash 一致 combined={first['combined_sha256'][:16]}…")
    return _metric(STATUS_FAIL, gate=True, actual=second, expected=first,
                   detail=f"两跑 hash 不一致: run1={first['combined_sha256'][:16]}… "
                          f"run2={second['combined_sha256'][:16]}…")


def _fatal_free(dump: MeasureDump, exit_code: int,
                events: list[dict[str, Any]]) -> dict[str, Any]:
    problems: list[str] = []
    if exit_code != 0:
        problems.append(f"CLI exit={exit_code}")
    failed = [event for event in events if event.get("event") == "run.failed"]
    if failed:
        codes = [str((event.get("data") or {}).get("code")) for event in failed]
        problems.append(f"run.failed {codes}")
    if not dump.measures:
        problems.append("measure.json measures=0")
    status = STATUS_PASS if not problems else STATUS_FAIL
    return _metric(status, gate=True, actual=exit_code, expected=0,
                   detail="无 E_MEASURE_FAILED/崩溃" if status == STATUS_PASS
                   else "; ".join(problems))


def _truth_scope_measure_count(expected: dict[str, Any]) -> int:
    cells = measure_expected_loader.expected_cells(expected)
    if not cells:
        return 0
    first = int(cells[0]["source_measures"][0])
    last = int(cells[-1]["source_measures"][1])
    return last - first + 1


def evaluate_measure(expected: dict[str, Any],
                     measure_truth: measure_truth_loader.MeasureTruth, *,
                     dump: MeasureDump,
                     skeleton_dump: skeleton_mod.SkeletonDump | None,
                     second_dump_dir: Path | None,
                     deterministic_enabled: bool,
                     exit_code: int,
                     events: list[dict[str, Any]],
                     thresholds: dict[str, Any] | None = None) -> dict[str, Any]:
    """计算 plan §6.3 measure 指标与门。"""
    thresholds = thresholds or load_measure_thresholds()
    record_only = measure_expected_loader.record_only(expected)
    cells = measure_expected_loader.expected_cells(expected)
    total_cells = len(cells)
    # truth_scope 单元（old_man 印刷 1–38）只比较 scope 内的显示格：
    # dump 会包含整页 58 格，scope 外的音不能算进 note_f1/fabrication/abstain。
    scope_indices = {int(cell["index"]) for cell in cells}
    actual = {index: measure for index, measure in dump.by_index().items()
              if index in scope_indices}
    expected_notes = measure_expected_loader.expected_note_set(expected)
    expected_onsets = measure_expected_loader.expected_onset_set(expected)
    expected_bars = measure_expected_loader.expected_bar_ticks(expected)
    ratio, ratio_detail = infer_tick_ratio(dump, expected)
    actual_notes = _actual_note_set(dump, ratio, scope_indices)
    actual_onsets = _actual_onset_set(dump, ratio, scope_indices)

    readable = {index: measure for index, measure in actual.items()
                if not measure["abstain"]}
    abstained = {index: measure for index, measure in actual.items() if measure["abstain"]}

    metrics: dict[str, dict[str, Any]] = {}

    # -- note_f1 / onset_f1 / fabrication -------------------------------------
    if not dump.wired["fields"]:
        metrics["note_f1"] = _metric(STATUS_PENDING, gate=False,
                                     detail="measure.json 缺字段（M3a 未接线），note_f1 无法计算")
        metrics["onset_f1"] = _metric(STATUS_PENDING, gate=False, detail="同上")
        metrics["fabrication"] = _metric(STATUS_PENDING, gate=False, detail="同上")
    else:
        if ratio is None and actual_notes:
            metrics["note_f1"] = _metric(
                STATUS_PENDING, gate=not record_only,
                detail="actual 有音符但无法反推 tick 分辨率，note_f1 不可比")
            metrics["onset_f1"] = _metric(STATUS_PENDING, gate=False, detail="同上")
            metrics["fabrication"] = _metric(STATUS_PENDING, gate=not record_only,
                                             detail="同上")
            note_f1 = 0.0
            tp = fp = fn = 0
            expected_precision = expected_recall = 0.0
        else:
            note_f1, tp, fp, fn = _prf(expected_notes, actual_notes)
        if ratio is None and actual_notes:
            pass  # 上面已标 pending
        else:
            expected_precision = tp / (tp + fp) if (tp + fp) else 1.0
            expected_recall = tp / (tp + fn) if (tp + fn) else 1.0
            note_status = STATUS_PASS if note_f1 >= float(thresholds["note_f1"]) else STATUS_FAIL
            metrics["note_f1"] = _metric(
                note_status, gate=not record_only,
                value=round(note_f1, 4), actual=tp, expected=len(expected_notes),
                detail=(f"note_f1={note_f1:.3f} P={expected_precision:.3f} "
                        f"R={expected_recall:.3f} tp={tp} fp={fp} fn={fn}；{ratio_detail}"
                        f"{'（V record-only）' if record_only else ''}"))
            onset_f1, onset_tp, onset_fp, onset_fn = _prf(expected_onsets, actual_onsets)
            metrics["onset_f1"] = _metric(
                STATUS_PASS if onset_f1 >= 1.0 - 1e-9 else STATUS_FAIL, gate=False,
                value=round(onset_f1, 4), actual=onset_tp, expected=len(expected_onsets),
                detail=f"onset_f1={onset_f1:.3f} tp={onset_tp} fp={onset_fp} "
                       f"fn={onset_fn}（记录项）")
            fabrication = len(actual_notes - expected_notes)
            fabric_status = STATUS_PASS if fabrication <= int(thresholds["fabrication"]) \
                else STATUS_FAIL
            metrics["fabrication"] = _metric(
                fabric_status, gate=not record_only,
                actual=fabrication, expected=int(thresholds["fabrication"]),
                detail=f"假音数={fabrication}（truth 无而实际有）"
                       f"{'（V record-only）' if record_only else ''}")

    # -- bar_duration_ok -------------------------------------------------------
    bar_ok = 0
    bar_total = 0
    bar_bad: list[int] = []
    for index, bar_ticks in expected_bars.items():
        measure = readable.get(index)
        if measure is None:
            continue
        bar_total += 1
        total = sum(int(beat["duration_ticks"]) for beat in measure["beats"])
        normalized = round(total / ratio) if ratio else total
        if normalized == bar_ticks:
            bar_ok += 1
        else:
            bar_bad.append(index)
    bar_value = (bar_ok / bar_total) if bar_total else 0.0
    bar_status = STATUS_PASS if bar_value >= float(thresholds["bar_duration_ok"]) else STATUS_FAIL
    expected_bar_cells = len(expected_bars)
    if not dump.wired["fields"]:
        metrics["bar_duration_ok"] = _metric(
            STATUS_PENDING, gate=not record_only,
            detail="measure.json 缺字段（M3a 未接线），bar 时值自洽无法计算")
    else:
        metrics["bar_duration_ok"] = _metric(
            bar_status, gate=not record_only,
            value=round(bar_value, 4), actual=f"{bar_ok}/{bar_total}",
            expected=f">={thresholds['bar_duration_ok']}",
            detail=(f"可读小节 {bar_total}/{expected_bar_cells} 时值自洽 {bar_ok}/{bar_total}"
                    + (f"；不自洽小节 {bar_bad[:8]}" if bar_bad else "")
                    + f"；{ratio_detail}" + ("（V record-only）" if record_only else "")))

    # -- measure_coverage / abstain_rate --------------------------------------
    covered = 0
    for cell in cells:
        index = int(cell["index"])
        measure = readable.get(index)
        if measure is None:
            continue
        if measure["beats"] or int(cell.get("multi_rest_count", 1)) > 1 or not cell.get("beats"):
            covered += 1
    coverage = (covered / total_cells) if total_cells else 0.0
    coverage_status = STATUS_PASS if coverage >= float(thresholds["measure_coverage"]) \
        else STATUS_FAIL
    if not dump.wired["fields"]:
        metrics["measure_coverage"] = _metric(
            STATUS_PENDING, gate=not record_only,
            detail="measure.json 缺字段（M3a 未接线），coverage 无法计算")
    else:
        metrics["measure_coverage"] = _metric(
            coverage_status, gate=not record_only,
            value=round(coverage, 4), actual=covered, expected=total_cells,
            detail=(f"有 beats（或空多小节格）且非 abstain 的显示格 {covered}/{total_cells}"
                    f"{'（V record-only）' if record_only else ''}"))
    abstain_count = sum(1 for index in actual if index in {int(c["index"]) for c in cells}
                        and index in abstained)
    abstain_rate = (abstain_count / total_cells) if total_cells else 0.0
    reasons: dict[str, int] = {}
    for index, measure in abstained.items():
        if index not in {int(c["index"]) for c in cells}:
            continue
        reason = measure["abstain"] or "unknown"
        reasons[reason] = reasons.get(reason, 0) + 1
    if not dump.wired["fields"]:
        metrics["abstain_rate"] = _metric(
            STATUS_PENDING, gate=False,
            detail="measure.json 缺字段（M3a 未接线），abstain_rate 无法计算")
    else:
        metrics["abstain_rate"] = _metric(
            STATUS_PENDING if reasons.get("not_implemented") and abstain_count == total_cells
            else (STATUS_PASS if abstain_rate <= 0.05 else STATUS_FAIL),
            gate=False, value=round(abstain_rate, 4),
            actual=abstain_count, expected=total_cells,
            detail=(f"abstain={abstain_count}/{total_cells}（{abstain_rate:.1%}）"
                    + (f"；原因 {dict(sorted(reasons.items()))}" if reasons else "")
                    + "；计划 >5% 视为退化（记录项）"))

    # -- multi_rest_expansion --------------------------------------------------
    truth_measures = _truth_scope_measure_count(expected)
    expected_expanded = measure_expected_loader.expected_expanded_sum(expected)
    multirest_cells = [cell for cell in cells if int(cell.get("multi_rest_count", 1)) > 1]
    multirest_violations: list[int] = []
    multirest_unknown: list[int] = []
    for cell in multirest_cells:
        index = int(cell["index"])
        measure = actual.get(index)
        if measure is None:
            multirest_violations.append(index)
            continue
        if measure["abstain"]:
            multirest_unknown.append(index)
            continue
        if measure["beats"]:
            multirest_violations.append(index)
    truth_side_ok = expected_expanded == truth_measures
    if not dump.wired["fields"]:
        metrics["multi_rest_expansion"] = _metric(
            STATUS_PENDING, gate=not record_only,
            detail="measure.json 缺字段（M3a 未接线），多小节展开无法校验")
    elif multirest_violations:
        metrics["multi_rest_expansion"] = _metric(
            STATUS_FAIL, gate=not record_only,
            actual=multirest_violations, expected="多小节格应 beats=[]",
            detail=f"多小节休止格 {len(multirest_cells)} 个；违规格 {multirest_violations[:8]}；"
                   f"truth 展开 {expected_expanded}/{truth_measures}")
    elif not multirest_cells:
        metrics["multi_rest_expansion"] = _metric(
            STATUS_PASS if truth_side_ok else STATUS_FAIL, gate=not record_only,
            actual=0, expected=0,
            detail=f"本单元无多小节休止格；truth 展开 {expected_expanded}/{truth_measures} "
                   f"一致={truth_side_ok}")
    elif multirest_unknown:
        metrics["multi_rest_expansion"] = _metric(
            STATUS_PENDING, gate=not record_only,
            actual=len(multirest_unknown),
            detail=f"多小节格 {len(multirest_cells)} 个中 {len(multirest_unknown)} 个 abstain"
                   f"（M3a 桩），无法验证展开；truth 展开 {expected_expanded}/{truth_measures}")
    else:
        metrics["multi_rest_expansion"] = _metric(
            STATUS_PASS, gate=not record_only, actual=len(multirest_cells),
            expected=expected_expanded,
            detail=f"多小节格 {len(multirest_cells)} 个全部 beats=[]；"
                   f"truth 展开 {expected_expanded}/{truth_measures}")

    # -- crop / deterministic / fatal -----------------------------------------
    metrics["crop_ok"] = _check_crops(skeleton_dump, expected)
    metrics["deterministic"] = _deterministic(dump, second_dump_dir, deterministic_enabled)
    metrics["fatal_free"] = _fatal_free(dump, exit_code, events)
    metrics["beats"] = _metric(
        STATUS_PASS if dump.summary.get("beats") else STATUS_PENDING, gate=False,
        actual=int(dump.summary.get("beats", 0) or 0),
        detail="dump summary.beats（记录项）")
    metrics["notes"] = _metric(
        STATUS_PASS if dump.summary.get("notes") else STATUS_PENDING, gate=False,
        actual=int(dump.summary.get("notes", 0) or 0),
        detail="dump summary.notes（记录项）")

    failures: list[str] = []
    pending: list[str] = []
    for name, metric in metrics.items():
        if not metric.get("gate"):
            continue
        status = metric.get("status")
        if status == STATUS_FAIL:
            failures.append(
                f"{name}: actual={metric.get('actual', metric.get('value'))} "
                f"expected={metric.get('expected')} :: {metric.get('detail', '')}")
        elif status == STATUS_PENDING:
            pending.append(f"{name}: {metric.get('detail', '')}")
    if failures:
        status = STATUS_FAIL
    elif pending:
        status = STATUS_PENDING
    else:
        status = STATUS_PASS

    # 前 5 个差异小节（note 维度），供 report.md
    diff_cells: list[int] = []
    for cell in cells:
        index = int(cell["index"])
        expected_cell_notes = {(tick, string, fret) for (cell_index, tick, string, fret)
                               in expected_notes if cell_index == index}
        actual_cell_notes = {(tick, string, fret) for (cell_index, tick, string, fret)
                             in actual_notes if cell_index == index}
        if expected_cell_notes != actual_cell_notes:
            diff_cells.append(index)
    diff_cells = diff_cells[:5]

    return {
        "status": status,
        "metrics": metrics,
        "failures": failures,
        "pending": pending + list(dump.pending),
        "record_only": record_only,
        "ticks_ratio": ratio,
        "ticks_ratio_detail": ratio_detail,
        "expected_cells": total_cells,
        "expected_notes": len(expected_notes),
        "actual_notes": len(actual_notes),
        "abstained": abstain_count,
        "abstain_reasons": dict(sorted(reasons.items())),
        "diff_cells": diff_cells,
        "summary": dict(dump.summary),
        "readable_cells": len(readable),
    }


__all__ = [
    "DEFAULT_THRESHOLDS",
    "GATE_METRICS",
    "MeasureDump",
    "MeasureDumpError",
    "canonical_digest",
    "evaluate_measure",
    "infer_tick_ratio",
    "load_measure_dump",
    "load_measure_thresholds",
]
