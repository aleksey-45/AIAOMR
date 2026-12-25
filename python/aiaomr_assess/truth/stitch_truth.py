"""stitch_truth：V 视频行模式（row mode）拼接 truth 的加载/校验（small-set）。

truth 文件：`assessment/<class>/<instrument>/<unit>/truth/stitch_truth.json`。

schema_version=1：
{
  "schema_version": 1, "layer": "purify_stitch",
  "unit": "da_shi_sui_xiong_kou", "class": "V", "domain": "V_row",
  "relation_pairs": [
    {"relation": "duplicate", "a": {"frame": 0, "band": 1},
     "b": {"frame": 1, "band": 0}, "evidence": "相邻帧覆盖同一行，内容一致"},
    {"relation": "merged", "a": {"frame": 6, "band": 3}, "b": {"frame": 7, "band": 0},
     "evidence": "上帧底部被切 staff 行 + 下帧顶部被切 TAB 行，拼成完整行"},
    {"relation": "covered", "a": {"frame": 3, "band": 3}, "b": {"frame": 4, "band": 2},
     "evidence": "partial 行被另一帧完整行覆盖，应丢弃 partial"}
  ],
  "unmerged": [{"frame": 7, "band": 4, "reason": "..."}],
  "expected_unique_rows": 45,
  "notes": "抽样范围/标注口径"
}
relation：duplicate（应去重）/ merged（应上下合并）/ covered（partial 应被完整行覆盖）。
frame 用 0 基（与 purify report warning 一致）。
"""
from __future__ import annotations

import json
from pathlib import Path
from typing import Any

SCHEMA_VERSION = 1
LAYER = "purify_stitch"
RELATIONS = ("duplicate", "merged", "covered")


class StitchTruthError(RuntimeError):
    """stitch truth 缺失/格式错误（数据错误）。"""


def stitch_truth_path(unit_path: Path) -> Path:
    return unit_path / "truth" / "stitch_truth.json"


def load_stitch_truth(unit_path: Path) -> dict[str, Any] | None:
    path = stitch_truth_path(unit_path)
    if not path.is_file():
        return None
    try:
        data = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError) as exc:
        raise StitchTruthError(f"stitch truth 读取失败: {path}: {exc}") from exc
    errors = validate_stitch_truth(data)
    if errors:
        raise StitchTruthError(f"stitch truth 校验失败: {path}: " + "; ".join(errors[:8]))
    return data


def _ref_errors(value: Any, where: str) -> list[str]:
    if not isinstance(value, dict):
        return [f"{where} 必须是 {{frame:int, band:int}}"]
    frame, band = value.get("frame"), value.get("band")
    if not isinstance(frame, int) or frame < 0:
        return [f"{where}.frame 必须是非负 int"]
    if not isinstance(band, int) or band < 0:
        return [f"{where}.band 必须是非负 int"]
    return []


def validate_stitch_truth(data: Any) -> list[str]:
    errors: list[str] = []
    if not isinstance(data, dict):
        return ["顶层必须是 object"]
    if data.get("schema_version") != SCHEMA_VERSION:
        errors.append(f"schema_version={data.get('schema_version')!r} != {SCHEMA_VERSION}")
    if data.get("layer") != LAYER:
        errors.append(f"layer={data.get('layer')!r} != {LAYER}")
    for key in ("unit", "class", "domain"):
        if not isinstance(data.get(key), str) or not data.get(key):
            errors.append(f"{key} 必须是非空字符串")
    pairs = data.get("relation_pairs")
    if not isinstance(pairs, list):
        errors.append("relation_pairs 必须是列表")
        pairs = []
    for position, item in enumerate(pairs):
        where = f"relation_pairs[{position}]"
        if not isinstance(item, dict):
            errors.append(f"{where} 必须是 object")
            continue
        if item.get("relation") not in RELATIONS:
            errors.append(f"{where}.relation={item.get('relation')!r} 不在 {RELATIONS}")
        errors.extend(_ref_errors(item.get("a"), f"{where}.a"))
        errors.extend(_ref_errors(item.get("b"), f"{where}.b"))
        if not isinstance(item.get("evidence"), str) or not item["evidence"]:
            errors.append(f"{where}.evidence 必须是非空字符串（标注依据）")
    unmerged = data.get("unmerged") or []
    if not isinstance(unmerged, list):
        errors.append("unmerged 必须是列表")
        unmerged = []
    for position, item in enumerate(unmerged):
        errors.extend(_ref_errors(item, f"unmerged[{position}]"))
    unique = data.get("expected_unique_rows")
    if unique is not None and (not isinstance(unique, int) or unique < 0):
        errors.append("expected_unique_rows 必须是非负 int")
    return errors


__all__ = ["RELATIONS", "SCHEMA_VERSION", "StitchTruthError",
           "load_stitch_truth", "stitch_truth_path", "validate_stitch_truth"]
