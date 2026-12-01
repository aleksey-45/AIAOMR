"""skeleton dump 读取与规范化（从 skeleton.py 拆出）。"""
from __future__ import annotations

import hashlib
import json
import statistics
import struct
from dataclasses import dataclass, field
from pathlib import Path
from typing import Any

STATUS_PASS = "pass"


STATUS_FAIL = "fail"


STATUS_PENDING = "pending"


STATUS_ERROR = "error"


GATE_METRICS = (
    "measure_count",
    "structure_f1",
    "clef_key_time_ok",
    "multirest_exact",
    "crop_ok",
    "deterministic",
    "fatal_free",
)


RECORD_METRICS = ("system_count", "system_cells", "printed_coverage", "fatal_free_notes")


FALSE_CELL_DEG_RATIO = 3.0


class DumpError(RuntimeError):
    """skeleton dump 缺失/不可解析（工具或数据错误，退出码 2）。"""


@dataclass
class SkeletonDump:
    dump_dir: Path
    raw: dict[str, Any]
    systems: list[dict[str, Any]]
    measures: list[dict[str, Any]]
    meta: dict[str, Any]
    warnings: list[dict[str, Any]]
    wired: dict[str, bool] = field(default_factory=dict)
    pending: list[str] = field(default_factory=list)

    @property
    def marks(self) -> dict[str, Any]:
        return {
            "barlines": self.meta.get("barlines") or [],
            "repeat_counts": self.meta.get("repeat_counts") or [],
            "endings": self.meta.get("endings") or [],
            "multi_rests": self.meta.get("multi_rests") or [],
            "navigations": self.meta.get("navigations") or [],
        }


def _read_json(path: Path) -> Any:
    try:
        return json.loads(path.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError) as exc:
        raise DumpError(f"skeleton dump 读取失败: {path}: {exc}") from exc


def _as_list(value: Any) -> list[Any]:
    return value if isinstance(value, list) else []


def _as_dict(value: Any) -> dict[str, Any]:
    return value if isinstance(value, dict) else {}


def load_dump(dump_dir: Path) -> SkeletonDump | None:
    """读 <dump>/skeleton/skeleton.json；不存在返回 None。缺字段只记 pending。"""
    path = Path(dump_dir) / "skeleton.json"
    if not path.is_file():
        return None
    raw = _read_json(path)
    if not isinstance(raw, dict):
        raise DumpError(f"skeleton.json 顶层必须是 object: {path}")
    if raw.get("layer") not in (None, "skeleton"):
        raise DumpError(f"skeleton.json layer={raw.get('layer')!r} 不是 skeleton: {path}")

    systems = [system for system in _as_list(raw.get("systems")) if isinstance(system, dict)]
    measures = [measure for measure in _as_list(raw.get("measures")) if isinstance(measure, dict)]
    meta = _as_dict(raw.get("meta"))
    warnings = [warning for warning in _as_list(raw.get("warnings")) if isinstance(warning, dict)]

    raw_multi_rests = meta.get("multi_rests")
    wired = {
        "clef_key_time": (
            meta.get("clef") not in (None, "unknown")
            or meta.get("key") is not None
            or bool(_as_list(meta.get("time_signatures")))
            or bool(_as_list(meta.get("clef_changes")))
            or bool(_as_list(meta.get("key_changes")))
        ),
        "marks": any(bool(_as_list(meta.get(name))) for name in
                     ("barlines", "repeat_counts", "endings", "multi_rests", "navigations")),
        # 新 dump 即使没有多小节休止也会写 "multi_rests": []（字段已接线）；
        # 旧 dump 没有 meta，才判定为未接线。
        "multirest": (isinstance(raw_multi_rests, list)
                      or any(int(measure.get("multi_rest_count", 1) or 1) != 1
                             for measure in measures)),
        "printed": any(int(measure.get("printed", 0) or 0) != 0 for measure in measures),
        "header_clipped": any(bool(measure.get("header_clipped")) for measure in measures),
    }
    pending: list[str] = []
    if not wired["clef_key_time"]:
        pending.append(
            "clef_key_time_ok: dump meta 为默认值（clef=unknown/key=null/time_signatures=[]），"
            "C++ S4 未接线")
    if not wired["marks"]:
        pending.append(
            "structure_f1: dump meta.barlines/repeat_counts/endings/multi_rests/navigations 全空，"
            "C++ S3/S6 记号未接线")
    if not wired["multirest"]:
        pending.append(
            "multirest_exact: dump 所有 multi_rest_count=1，C++ S6 多小节休止未接线")
    if not wired["printed"]:
        pending.append(
            "printed_coverage: dump 所有 printed=0，C++ S5 印刷号链未接线（记录项，不硬门）")
    if not wired["header_clipped"]:
        pending.append(
            "crop_ok.header_clipped: C++ 未接 header 裁除（当前恒 false）；crop_ok 只校验非空/框合法")
    return SkeletonDump(dump_dir=Path(dump_dir), raw=raw, systems=systems, measures=measures,
                        meta=meta, warnings=warnings, wired=wired, pending=pending)


def _png_size(path: Path) -> tuple[int, int] | None:
    try:
        with path.open("rb") as stream:
            header = stream.read(26)
    except OSError:
        return None
    if len(header) < 26 or header[:8] != b"\x89PNG\r\n\x1a\n":
        return None
    width, height = struct.unpack(">II", header[16:24])
    return int(width), int(height)


def canonical_digest(dump_dir: Path) -> dict[str, Any]:
    """稳定 hash：skeleton.json 规范化 JSON + 全部裁片字节；用于 deterministic 门。"""
    dump_dir = Path(dump_dir)
    skeleton_path = dump_dir / "skeleton.json"
    if not skeleton_path.is_file():
        raise DumpError(f"skeleton.json 不存在: {skeleton_path}")
    raw = _read_json(skeleton_path)
    canonical = json.dumps(raw, sort_keys=True, separators=(",", ":"), ensure_ascii=False)
    digest = hashlib.sha256(canonical.encode("utf-8")).hexdigest()
    crops: list[tuple[str, str]] = []
    for crop in sorted(dump_dir.glob("measure_*.crop.png")):
        crops.append((crop.name, hashlib.sha256(crop.read_bytes()).hexdigest()))
    crops_digest = hashlib.sha256(
        "\n".join(f"{name}:{value}" for name, value in crops).encode("utf-8")).hexdigest()
    return {
        "skeleton_json_sha256": digest,
        "crops_sha256": crops_digest,
        "crop_count": len(crops),
        "combined_sha256": hashlib.sha256(
            f"{digest}\n{crops_digest}".encode()).hexdigest(),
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


def _measures_by_system(dump: SkeletonDump) -> dict[int, list[dict[str, Any]]]:
    grouped: dict[int, list[dict[str, Any]]] = {}
    for measure in sorted(dump.measures, key=lambda item: int(item.get("index", 0))):
        grouped.setdefault(int(measure.get("system", 0)), []).append(measure)
    return grouped


def _width(box: list[Any] | tuple[Any, ...] | None) -> int:
    if not isinstance(box, (list, tuple)) or len(box) != 4:
        return 0
    try:
        return max(0, int(box[2]) - int(box[0]))
    except (TypeError, ValueError):
        return 0


def _system_deg(dump: SkeletonDump) -> dict[int, float]:
    deg: dict[int, float] = {}
    for system in dump.systems:
        try:
            deg[int(system.get("index"))] = float(system.get("deg", 0.0) or 0.0)
        except (TypeError, ValueError):
            continue
    return deg


def system_cell_table(dump: SkeletonDump) -> list[dict[str, Any]]:
    """每系统实际格数 + 假格候选（宽度 < k*deg 的碎格）。"""
    grouped = _measures_by_system(dump)
    deg = _system_deg(dump)
    table: list[dict[str, Any]] = []
    for system in dump.systems:
        index = int(system.get("index", 0))
        measures = grouped.get(index, [])
        widths = [_width(measure.get("box")) for measure in measures]
        system_deg = deg.get(index) or (
            float(measures[0].get("deg", 0.0) or 0.0) if measures else 0.0)
        threshold = FALSE_CELL_DEG_RATIO * system_deg if system_deg > 0 else 0.0
        suspect = [
            {"measure_index": int(measure.get("index", 0)), "width": width}
            for measure, width in zip(measures, widths)
            if threshold > 0 and width < threshold
        ]
        table.append({
            "system": index,
            "page": int(system.get("page", 0)) + 1,
            "cells": len(measures),
            "widths": widths,
            "median_width": int(statistics.median(widths)) if widths else 0,
            "deg": round(system_deg, 2),
            "suspect_cells": suspect,
        })
    return table
