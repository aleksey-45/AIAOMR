"""audit_truth：历史 audit truth 文件的最小加载（P2-8 后不再参与候选评分）。

truth 文件：`assessment/<class>/<instrument>/<unit>/truth/audit_truth.json`。
harness 只用 unit/domain、sampled_cells 与 annotations 数量记录 skipped 语义；
逐条 annotation 的 label/kind/bbox/audit_missed 校验已随 candidate pipeline 删除。
"""
from __future__ import annotations

import json
from pathlib import Path
from typing import Any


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
    if not isinstance(data, dict):
        raise AuditTruthError(f"audit truth 顶层必须是 object: {path}")
    return data


__all__ = [
    "AuditTruthError",
    "audit_truth_path",
    "load_audit_truth",
]
