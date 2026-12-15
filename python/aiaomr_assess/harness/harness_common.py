"""eval harness 公共常量、拆分/域判定与 hash 工具（从 eval_harness.py 拆出）。"""
from __future__ import annotations

import re
from pathlib import Path
from typing import Any

ROOT = Path(__file__).resolve().parents[3]


ASSESSMENT = ROOT / "assessment"


HOLDOUT_UNITS = ("da_shi_sui_xiong_kou", "stay_with_me", "yuai")


DEV_UNITS = ("kletka", "night_dancer", "old_man_and_sea", "staff_gallery",
             "hanabi", "parade")


# C2：DEV/HOLDOUT 必须显式互斥；不能让 split_of 的“holdout 优先”隐式掩盖重叠。
_SPLIT_OVERLAP = sorted(set(DEV_UNITS) & set(HOLDOUT_UNITS))
if _SPLIT_OVERLAP:
    raise RuntimeError(
        f"DEV_UNITS 与 HOLDOUT_UNITS 必须互斥，当前重叠: {_SPLIT_OVERLAP}")


HARNESS_SCHEMA_VERSION = 1


_MERGE_RE = re.compile(
    r"merged partial row frame (\d+) band (\d+) .*?\+ frame (\d+) band (\d+)")


_COVERED_RE = re.compile(
    r"partial row frame (\d+) band (\d+) covered by complete row frame (\d+) band (\d+)")


_DUPLICATE_RE = re.compile(
    r"frame (\d+) band (\d+) duplicate of frame (\d+) band (\d+)")


_UNMERGED_RE = re.compile(r"unmerged partial row frame (\d+) band (\d+)")


def split_of(unit: str) -> str:
    """单元 split：holdout 清单优先；重叠已由模块级断言禁止，未登记单元默认 dev。"""
    return "holdout" if unit in HOLDOUT_UNITS else "dev"


def all_units() -> list[str]:
    """默认评测单元：holdout 在前、dev 在后，按名称去重。"""
    return list(dict.fromkeys([*HOLDOUT_UNITS, *DEV_UNITS]))


def select_units(units: list[str] | None = None, split: str = "all") -> list[str]:
    """按 `--split` 选单元：dev/holdout/all；显式 `--units` 也按 split 过滤。"""
    if split not in ("all", "dev", "holdout"):
        raise ValueError(f"unknown split: {split!r}")
    candidates = list(dict.fromkeys(units)) if units else all_units()
    if split == "all":
        return candidates
    return [unit for unit in candidates if split_of(unit) == split]


def domain_of(unit_manifest: dict[str, Any] | None,
              purify_report: dict[str, Any] | None) -> str:
    """评估域：P scan / V video（按帧序拼接）/ V row（视频行模式）。"""
    cls = str((unit_manifest or {}).get("class") or "")
    if cls == "P":
        return "P_scan"
    codes = {str(warning.get("code")) for warning in
             (purify_report or {}).get("warnings") or []}
    if any(code.startswith("row_") for code in codes):
        return "V_row"
    return "V_video"


def _iou(left: list[int], right: list[int]) -> float:
    if len(left) != 4 or len(right) != 4:
        return 0.0
    x0 = max(left[0], right[0])
    y0 = max(left[1], right[1])
    x1 = min(left[2], right[2])
    y1 = min(left[3], right[3])
    if x1 <= x0 or y1 <= y0:
        return 0.0
    inter = (x1 - x0) * (y1 - y0)
    area_left = max(1, (left[2] - left[0]) * (left[3] - left[1]))
    area_right = max(1, (right[2] - right[0]) * (right[3] - right[1]))
    return inter / float(area_left + area_right - inter)


def _ratio(numerator: int, denominator: int) -> float | None:
    return (numerator / denominator) if denominator else None


def _f1(precision: float | None, recall: float | None) -> float | None:
    if precision is None or recall is None or (precision + recall) == 0:
        return None
    return 2 * precision * recall / (precision + recall)


def _sha256_file(path: Path) -> str | None:
    try:
        import hashlib
        return hashlib.sha256(Path(path).read_bytes()).hexdigest()
    except OSError:
        return None


def dump_hashes(dump_dir: Path, kind: str) -> dict[str, Any]:
    """固定 detection dump 身份：相关文件的 sha256 + 合并 hash（M3 只比较 dump 差异）。"""
    dump_dir = Path(dump_dir)
    files = ["measure/measure.json", "skeleton/skeleton.json", "staff/staff.json"]
    if kind == "audit":
        files.append("measure/audit.json")
    else:
        files.extend(["purify/report.json", "purify/stitch_assembly.json"])
    hashes: dict[str, str] = {}
    for relative in files:
        digest = _sha256_file(dump_dir / relative)
        if digest is not None:
            hashes[relative] = digest
    canonical = "\n".join(f"{name}:{digest}" for name, digest in sorted(hashes.items()))
    combined = None
    if canonical:
        import hashlib
        combined = hashlib.sha256(canonical.encode()).hexdigest()
    return {"sha256": combined, "files": hashes}
