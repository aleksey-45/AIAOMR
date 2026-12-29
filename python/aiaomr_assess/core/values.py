"""评估读取层的共享值工具：JSON 读取、类型归一与简单比率。"""
from __future__ import annotations

import json
import math
from pathlib import Path
from typing import Any


def read_json_dict(path: Path | None) -> dict[str, Any] | None:
    """读 JSON object；缺失/不可读/非 object 返回 None。"""
    if path is None or not path.is_file():
        return None
    try:
        data = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError):
        return None
    return data if isinstance(data, dict) else None


def read_json_or_raise(path: Path, *, error_type: type[Exception], label: str) -> Any:
    try:
        return json.loads(path.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError) as exc:
        raise error_type(f"{label}: {path}: {exc}") from exc


def as_list(value: Any) -> list[Any]:
    return value if isinstance(value, list) else []


def as_dict(value: Any) -> dict[str, Any]:
    return value if isinstance(value, dict) else {}


def as_float(value: Any) -> float | None:
    if isinstance(value, bool) or not isinstance(value, (int, float)):
        return None
    result = float(value)
    return result if math.isfinite(result) else None


def rate(hits: int, attempts: int) -> float | None:
    return hits / attempts if attempts > 0 else None


def normalize_abstain(value: Any) -> str | None:
    if value is None:
        return None
    if isinstance(value, str):
        return value
    if isinstance(value, dict):
        return str(value.get("reason") or "abstain")
    return str(value)


__all__ = [
    "as_dict", "as_float", "as_list", "normalize_abstain", "rate", "read_json_dict",
    "read_json_or_raise",
]
