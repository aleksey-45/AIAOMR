"""measure 状态/阈值/schema 常量与公共指标构造（从 measure.py 拆出）。"""
from __future__ import annotations

from collections import Counter
from dataclasses import dataclass, field
from pathlib import Path
from typing import Any

DEFAULT_THRESHOLDS: dict[str, Any] = {
    "tab_note_f1": 0.95,
    "fabrication": 0,
    "measure_coverage": 1.0,
}


SCHEMA_TAB = "tab_columns"


class ThresholdError(RuntimeError):
    """阈值文件缺失/损坏/缺键/类型非法（不允许静默回退 DEFAULT_*；退出码 2）。"""


class MeasureDumpError(RuntimeError):
    """measure dump 缺失/不可解析（工具或数据错误，退出码 2）。"""


class AuditDumpError(RuntimeError):
    """measure 残差审计 dump 不可解析（调用方按 record/pending 处理，不中断评估）。"""


def load_threshold_toml(path: Path, defaults: dict[str, Any],
                        section_name: str = "measure") -> dict[str, Any]:
    """严格读取 `thresholds.toml` 的 `[section_name]` 段中 `defaults` 列出的键。

    缺文件、坏 TOML、缺 `[measure]` 段、缺键、值类型非法都抛 `ThresholdError`，
    避免评估门在配置缺失/写错时静默退回默认阈值（A11/C5）。
    """
    path = Path(path)
    try:
        import tomli as toml_parser  # Python 3.10 无 tomllib
    except ImportError:
        try:
            import tomllib as toml_parser  # pragma: no cover - 3.11+
        except ImportError as exc:  # pragma: no cover - venv 已装 tomli
            raise ThresholdError(
                f"无法读取阈值文件 {path}: 缺少 tomli/tomllib（拒绝静默回退默认阈值）"
            ) from exc
    try:
        text = path.read_text(encoding="utf-8")
    except OSError as exc:
        raise ThresholdError(
            f"阈值文件不可读: {path}: {exc}（拒绝静默回退默认阈值）") from exc
    try:
        data = toml_parser.loads(text)
    except (ValueError, TypeError) as exc:
        raise ThresholdError(
            f"阈值文件 TOML 解析失败: {path}: {exc}（拒绝静默回退默认阈值）") from exc
    section = data.get(section_name) if isinstance(data, dict) else None
    if not isinstance(section, dict):
        raise ThresholdError(f"阈值文件缺少 [{section_name}] 段: {path}")
    missing = [key for key in defaults if key not in section]
    if missing:
        raise ThresholdError(
            f"阈值文件 {path} 的 [{section_name}] 缺少键: {', '.join(missing)}")
    loaded: dict[str, Any] = {}
    for key, default in defaults.items():
        value = section[key]
        if isinstance(default, bool):
            if not isinstance(value, bool):
                raise ThresholdError(f"阈值 [{section_name}].{key} 必须是 bool: {value!r}")
            loaded[key] = value
            continue
        if isinstance(value, bool) or not isinstance(value, (int, float)):
            raise ThresholdError(f"阈值 [{section_name}].{key} 必须是数值: {value!r}")
        if isinstance(default, int):
            if isinstance(value, float):
                if not value.is_integer():
                    raise ThresholdError(
                        f"阈值 [{section_name}].{key} 必须是整数: {value!r}")
                value = int(value)
            loaded[key] = int(value)
        else:
            loaded[key] = float(value)
    return loaded


@dataclass
class MeasureDump:
    dump_dir: Path
    raw: dict[str, Any]
    measures: list[dict[str, Any]] = field(default_factory=list)
    summary: dict[str, Any] = field(default_factory=dict)
    schema: str = "unknown"
    wired: dict[str, bool] = field(default_factory=dict)
    pending: list[str] = field(default_factory=list)

    def by_index(self) -> dict[int, dict[str, Any]]:
        return {int(measure["index"]): measure for measure in self.measures}


@dataclass
class AuditDump:
    dump_dir: Path
    schema_version: int
    cells: list[dict[str, Any]] = field(default_factory=list)
    summary: dict[str, Any] = field(default_factory=dict)


def _slide_entries(counter: Counter, limit: int = 4) -> str:
    """滑音多重集差量的人类可读摘要：cell{index}/s{string}:{fret}:{slide}×count。"""
    items = sorted(counter.items())
    parts = [f"cell{key[0]}/s{key[1]}:{key[2]}:{key[3]}×{count}"
             for key, count in items[:limit]]
    if len(items) > limit:
        parts.append("…")
    return "[" + ", ".join(parts) + "]"
