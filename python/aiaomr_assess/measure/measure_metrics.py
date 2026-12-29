"""TAB 指标与 dev-only smoke（从 measure.py 拆出）。"""
from __future__ import annotations

import hashlib
import json
from pathlib import Path
from typing import Any

from ..core.results import (
    STATUS_FAIL,
    STATUS_PASS,
    STATUS_PENDING,
)
from ..core.results import (
    metric as _metric,
)
from ..skeleton import skeleton as skeleton_mod
from ..staff import rests as rests_mod
from . import measure_expected as measure_expected_loader
from .measure_audit import audit_summary, load_audit_dump
from .measure_common import (
    SCHEMA_TAB,
    AuditDump,
    AuditDumpError,
    MeasureDump,
)
from .measure_dump import _as_list, canonical_digest, load_measure_dump


def expected_tab_cells(expected: dict[str, Any]) -> dict[int, dict[str, Any]]:
    """从 expected/measure.json 派生每格 TAB 期望：新弹响多重集 / tie 音 / 滑音 / 列（弦号）序列。"""
    cells: dict[int, dict[str, Any]] = {}
    for cell in measure_expected_loader.expected_cells(expected):
        index = int(cell.get("index", 0))
        multi_rest = int(cell.get("multi_rest_count", 1)) > 1
        new_notes: list[tuple[int, int]] = []
        tie_notes: list[tuple[int, int]] = []
        slides: list[tuple[int, int, str]] = []
        column_sequence: list[tuple[int, ...]] = []
        if not multi_rest:
            ticks: dict[int, list[dict[str, Any]]] = {}
            for beat in cell.get("beats") or []:
                tick = int(beat.get("tick", 0))
                ticks.setdefault(tick, []).extend(beat.get("notes") or [])
            for tick in sorted(ticks):
                notes = [note for note in ticks[tick]
                         if int(note.get("string", 0)) > 0]
                if not notes:
                    continue  # 休止 beat 在 TAB 上没有列
                strings = tuple(sorted(int(note.get("string", 0)) for note in notes))
                column_sequence.append(strings)
                for note in notes:
                    pair = (int(note.get("string", 0)), int(note.get("fret", 0)))
                    if bool(note.get("tie_in")):
                        tie_notes.append(pair)
                    else:
                        new_notes.append(pair)
                    for slide in _as_list(note.get("slides")):
                        if isinstance(slide, str) and slide:
                            slides.append((pair[0], pair[1], slide))
        cells[index] = {
            "printed": int(cell.get("printed", 0) or 0),
            "multi_rest_count": int(cell.get("multi_rest_count", 1)),
            "new_notes": new_notes,
            "tie_notes": tie_notes,
            "slides": slides,
            "column_sequence": tuple(column_sequence),
            "empty": multi_rest or not column_sequence,
        }
    return cells


def actual_tab_cells(dump: MeasureDump) -> dict[int, dict[str, Any]]:
    cells: dict[int, dict[str, Any]] = {}
    for measure in dump.measures:
        index = int(measure["index"])
        if measure["abstain"]:
            cells[index] = {"abstain": measure["abstain"], "new_notes": [],
                            "tie_notes": [], "slides": [], "column_sequence": (),
                            "columns": 0}
            continue
        new_notes: list[tuple[int, int]] = []
        tie_notes: list[tuple[int, int]] = []
        slides: list[tuple[int, int, str]] = []
        column_sequence: list[tuple[int, ...]] = []
        for column in measure["columns"]:
            strings = tuple(sorted(note["string"] for note in column["notes"]))
            column_sequence.append(strings)
            for note in column["notes"]:
                pair = (int(note["string"]), int(note["fret"]))
                if note["tied"]:
                    tie_notes.append(pair)
                else:
                    new_notes.append(pair)
                for side in ("slide_in", "slide_out"):
                    slide = note.get(side)
                    if slide:
                        slides.append((pair[0], pair[1], slide))
        cells[index] = {
            "abstain": None,
            "new_notes": new_notes,
            "tie_notes": tie_notes,
            "slides": slides,
            "column_sequence": tuple(column_sequence),
            "columns": len(measure["columns"]),
        }
    return cells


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
    return _metric(status, gate=True, actual=crop_count, expected=len(measures), detail=detail)


def _deterministic(dump: MeasureDump, second_dump_dir: Path | None,
                   enabled: bool) -> dict[str, Any]:
    """两跑 hash 对比：measure.json 必有；rests.json 两边都可解析时一并纳入（C5）。"""
    first = canonical_digest(dump.dump_dir)
    if not enabled:
        return _metric(STATUS_PENDING, gate=True, value=first,
                       detail="--no-deterministic：跳过第二跑 hash 对比")
    if second_dump_dir is None:
        return _metric(STATUS_PENDING, gate=True, value=first,
                       detail="没有第二跑 measure dump")
    second = canonical_digest(second_dump_dir)
    first_rests = _rests_digest(dump.dump_dir)
    second_rests = _rests_digest(second_dump_dir)
    rests_compared = first_rests is not None and second_rests is not None
    rests_match = (first_rests == second_rests) if rests_compared else True
    measure_match = first["combined_sha256"] == second["combined_sha256"]
    value = dict(first)
    value["rests_sha256"] = first_rests["sha256"] if first_rests else None
    value["rests_compared"] = rests_compared
    if not rests_compared:
        rests_note = "rests.json 未双跑可比（缺文件/不可解析），本次只比 measure.json"
    elif rests_match:
        rests_note = f"rests hash 一致 rests={first_rests['sha256'][:16]}…"
    else:
        rests_note = (f"rests hash 不一致: run1={first_rests['sha256'][:16]}… "
                      f"run2={second_rests['sha256'][:16]}…")
    if measure_match and rests_match:
        return _metric(
            STATUS_PASS, gate=True, value=value,
            detail=(f"两跑 hash 一致 combined={first['combined_sha256'][:16]}…；"
                    f"{rests_note}"))
    return _metric(
        STATUS_FAIL, gate=True, actual={**second, "rests_sha256": (
            second_rests["sha256"] if second_rests else None)}, expected=value,
        detail=(f"两跑 hash 不一致: run1={first['combined_sha256'][:16]}… "
                f"run2={second['combined_sha256'][:16]}…；{rests_note}"))


def _rests_digest(dump_dir: Path) -> dict[str, str] | None:
    """rests.json 规范 JSON sha256；缺失/不可解析返回 None（不把坏残片当确定性证据）。"""
    path = Path(dump_dir) / "rests.json"
    if not path.is_file():
        return None
    try:
        raw = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError):
        return None
    canonical = json.dumps(raw, sort_keys=True, separators=(",", ":"),
                           ensure_ascii=False)
    return {"sha256": hashlib.sha256(canonical.encode()).hexdigest()}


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


def smoke_measure_dump(dump_dir: Path, min_cells: int = 1) -> dict[str, Any]:
    """dev-only smoke（无 truth）：只校验 schema + 记录计数，不评准确率。"""
    dump = load_measure_dump(dump_dir)
    problems: list[str] = []
    if dump is None:
        return {"ok": False, "problems": ["measure.json 缺失"], "schema": "missing",
                "cells": 0, "columns": 0, "notes": 0, "abstained": 0,
                "audit": audit_summary(None)}
    if dump.schema != SCHEMA_TAB:
        problems.append(f"measure.json schema={dump.schema}（期望 {SCHEMA_TAB}）")
    if len(dump.measures) < min_cells:
        problems.append(f"measures={len(dump.measures)} < {min_cells}")
    columns = sum(len(measure.get("columns") or []) for measure in dump.measures)
    notes = sum(len(column["notes"]) for measure in dump.measures
                for column in measure.get("columns") or [])
    abstained = sum(1 for measure in dump.measures if measure["abstain"])
    if not dump.measures:
        problems.append("measures=0")
    rest_dump = None
    try:
        rest_dump = rests_mod.load_rest_dump(dump.dump_dir)
    except rests_mod.RestDumpError as exc:
        problems.append(f"rests.json 不可解析: {exc}")
    rests = sum(len(cell["rests"]) for cell in rest_dump.cells) if rest_dump else 0
    rest_abstained = (sum(1 for cell in rest_dump.cells if cell["abstain"])
                      if rest_dump else 0)
    audit: AuditDump | None = None
    audit_error = ""
    try:
        audit = load_audit_dump(dump.dump_dir)
    except AuditDumpError as exc:
        audit_error = str(exc)
    return {
        "ok": not problems,
        "problems": problems,
        "schema": dump.schema,
        "cells": len(dump.measures),
        "columns": columns,
        "notes": notes,
        "abstained": abstained,
        "rests": rests,
        "rest_abstained": rest_abstained,
        "rest_dump_present": rest_dump is not None,
        "rest_schema_version": rest_dump.schema_version if rest_dump else None,
        "audit": audit_summary(audit, audit_error),
    }
