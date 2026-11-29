"""audit_truth：残差审计 truth 标注的加载/校验（small-set，按抽样 cell）。

truth 文件：`assessment/<class>/<unit>/truth/audit_truth.json`
（dev-only 单元也允许，放在 truth/ 下，不参与 note/staff 的 expected 门）。

schema_version=1：
{
  "schema_version": 1, "layer": "measure_audit",
  "unit": "da_shi_sui_xiong_kou", "class": "V", "domain": "V_row",
  "sampled_cells": [3, 16, ...],
  "annotations": [
    {"cell": 56, "candidate_ref": {"cell": 56, "ordinal": 0},
     "label": "true_miss", "kind": "arc",
     "bbox": [293, 151, 340, 170],
     "evidence": "staff band 上可见 tie/slur 弧；staff.json connectors=[]"},
    ...
  ],
  "audit_missed": [
    {"cell": 84, "kind": "arc", "bbox": [...], "evidence": "可见弧但审计未出候选"}
  ],
  "notes": "抽样范围/标注口径"
}

label：true_miss（真实印刷内容漏检，需修算法）/ benign（UI/结构/压缩噪声，审计应过滤）/
unknown（无法判定，排除出 precision 分母）。
kind：head/rest/tab_digit/arc/other。
"""
from __future__ import annotations

import json
from pathlib import Path
from typing import Any

SCHEMA_VERSION = 1
LAYER = "measure_audit"
LABELS = ("true_miss", "benign", "unknown")
KINDS = ("head", "rest", "tab_digit", "arc", "other")
BENIGN_KINDS = ("ui", "structural", "compression")


class AuditTruthError(RuntimeError):
    """audit truth 缺失/格式错误（数据错误）。"""


def audit_truth_path(unit_path: Path) -> Path:
    return unit_path / "truth" / "audit_truth.json"


def load_audit_truth(unit_path: Path) -> dict[str, Any] | None:
    path = audit_truth_path(unit_path)
    if not path.is_file():
        return None
    try:
        data = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError) as exc:
        raise AuditTruthError(f"audit truth 读取失败: {path}: {exc}") from exc
    errors = validate_audit_truth(data)
    if errors:
        raise AuditTruthError(f"audit truth 校验失败: {path}: " + "; ".join(errors[:8]))
    return data


def _pair(value: Any) -> list[int] | None:
    if isinstance(value, (list, tuple)) and len(value) == 4:
        try:
            return [int(item) for item in value]
        except (TypeError, ValueError):
            return None
    return None


def validate_audit_truth(data: Any) -> list[str]:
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
    sampled = data.get("sampled_cells")
    if not isinstance(sampled, list) or not all(isinstance(cell, int) for cell in sampled):
        errors.append("sampled_cells 必须是 int 列表")
        sampled = []
    annotations = data.get("annotations")
    if not isinstance(annotations, list):
        errors.append("annotations 必须是列表")
        annotations = []
    for position, item in enumerate(annotations):
        where = f"annotations[{position}]"
        if not isinstance(item, dict):
            errors.append(f"{where} 必须是 object")
            continue
        cell = item.get("cell")
        if not isinstance(cell, int) or cell not in sampled:
            errors.append(f"{where}.cell 必须是 sampled_cells 内的 int")
        # label（新）或 verdict（旧命名）二选一；benign 不计 FP 的 label-aware 口径依赖它。
        label = item.get("label", item.get("verdict"))
        if label not in LABELS:
            errors.append(f"{where}.label/verdict={label!r} 不在 {LABELS}")
        if item.get("kind") not in KINDS:
            errors.append(f"{where}.kind={item.get('kind')!r} 不在 {KINDS}")
        if label == "benign" and item.get("benign_kind") not in BENIGN_KINDS:
            errors.append(f"{where}.benign_kind 必须是 {BENIGN_KINDS} 之一")
        content = item.get("content")
        if content is not None:
            if not isinstance(content, dict):
                errors.append(f"{where}.content 必须是 object")
            else:
                if content.get("guess") is not None \
                        and not isinstance(content.get("guess"), str):
                    errors.append(f"{where}.content.guess 必须是字符串")
                if content.get("area") is not None:
                    try:
                        float(content["area"])
                    except (TypeError, ValueError):
                        errors.append(f"{where}.content.area 必须是数字")
        ref = item.get("candidate_ref")
        if ref is not None:
            if not isinstance(ref, dict) or not isinstance(ref.get("cell"), int) \
                    or not isinstance(ref.get("ordinal"), int):
                errors.append(f"{where}.candidate_ref 必须是 {{cell:int, ordinal:int}}")
        elif _pair(item.get("bbox")) is None:
            errors.append(f"{where} 需要 bbox（推荐）或 candidate_ref（已弃用）")
        if not isinstance(item.get("evidence"), str) or not item["evidence"]:
            errors.append(f"{where}.evidence 必须是非空字符串（标注依据）")
    missed = data.get("audit_missed") or []
    if not isinstance(missed, list):
        errors.append("audit_missed 必须是列表")
        missed = []
    for position, item in enumerate(missed):
        where = f"audit_missed[{position}]"
        if not isinstance(item, dict):
            errors.append(f"{where} 必须是 object")
            continue
        if not isinstance(item.get("cell"), int) or item.get("cell") not in sampled:
            errors.append(f"{where}.cell 必须是 sampled_cells 内的 int")
        if item.get("kind") not in KINDS:
            errors.append(f"{where}.kind={item.get('kind')!r} 不在 {KINDS}")
        if not isinstance(item.get("evidence"), str) or not item["evidence"]:
            errors.append(f"{where}.evidence 必须是非空字符串")
    return errors


__all__ = [
    "KINDS",
    "LABELS",
    "SCHEMA_VERSION",
    "AuditTruthError",
    "audit_truth_path",
    "load_audit_truth",
    "validate_audit_truth",
]
