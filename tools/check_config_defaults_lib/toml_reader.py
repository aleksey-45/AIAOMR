"""TOML 读取：tomllib/tomli 优先，缺失时回退极简标量解析。"""

from __future__ import annotations

import re
import sys
from pathlib import Path

# ---------------------------------------------------------------------------
# TOML 读取
# ---------------------------------------------------------------------------

try:  # Python 3.11+
    import tomllib as _toml  # type: ignore[import-not-found]

    TOML_BACKEND = "tomllib"
except ModuleNotFoundError:  # pragma: no cover - 取决于解释器版本
    try:
        import tomli as _toml  # type: ignore[import-not-found,no-redef]

        TOML_BACKEND = "tomli"
    except ModuleNotFoundError:
        _toml = None
        TOML_BACKEND = ""


class SimpleTomlError(RuntimeError):
    pass


def _strip_comment(text: str) -> str:
    in_string = False
    for index, char in enumerate(text):
        if char == '"':
            in_string = not in_string
        elif char == "#" and not in_string:
            return text[:index]
    return text


def _parse_simple_scalar(raw: str) -> object:
    text = raw.strip()
    if text == "true":
        return True
    if text == "false":
        return False
    if len(text) >= 2 and text[0] == text[-1] == '"':
        return text[1:-1]
    if re.fullmatch(r"-?\d+", text):
        return int(text)
    if re.fullmatch(r"-?\d+\.\d+(?:[eE][+-]?\d+)?", text):
        return float(text)
    raise SimpleTomlError(f"极简 TOML 解析不支持的值: {raw!r}")


def _load_toml_simple(path: Path) -> dict:
    """fallback：只支持本仓库现有的 `[a.b]` 表头 + 标量键值子集。

    遇到数组/内联表/多行值直接报 SimpleTomlError，并把限制写进 stderr（不猜）。
    """
    table: dict = {}
    current = table
    for line_number, raw in enumerate(
        path.read_text(encoding="utf-8").splitlines(), start=1
    ):
        line = _strip_comment(raw).strip()
        if not line:
            continue
        if line.startswith("[") and line.endswith("]"):
            current = table
            for part in line[1:-1].strip().split("."):
                part = part.strip()
                if not part:
                    raise SimpleTomlError(f"{path}:{line_number}: 空表名")
                current = current.setdefault(part, {})
                if not isinstance(current, dict):
                    raise SimpleTomlError(f"{path}:{line_number}: 表名与键冲突 {part}")
            continue
        if "=" not in line:
            raise SimpleTomlError(f"{path}:{line_number}: 不是 key = value: {raw!r}")
        key, value = line.split("=", 1)
        key = key.strip()
        if not key or key in current:
            raise SimpleTomlError(f"{path}:{line_number}: 重复/非法键 {key!r}")
        current[key] = _parse_simple_scalar(value)
    return table


_FALLBACK_NOTED = False


def load_toml(path: Path) -> tuple[dict, str]:
    """返回 (表, 使用的解析后端说明)；解析失败转成 RuntimeError（exit 2）。"""
    global _FALLBACK_NOTED
    if _toml is not None:
        try:
            with path.open("rb") as stream:
                return _toml.load(stream), TOML_BACKEND
        except OSError as error:
            raise RuntimeError(f"读取 TOML 失败: {path}: {error}") from error
        except Exception as error:  # tomllib.TOMLDecodeError / tomli 的同类异常
            raise RuntimeError(f"TOML 解析失败: {path}: {error}") from error
    if not _FALLBACK_NOTED:
        print(
            "note: 无 tomllib/tomli → 使用极简 TOML fallback（仅支持标量键值）",
            file=sys.stderr,
        )
        _FALLBACK_NOTED = True
    return _load_toml_simple(path), "simple-fallback"


def flatten_toml(table: dict) -> list[tuple[tuple[str, ...], str, object]]:
    """展开成 (段路径, 键, 值)；保持 TOML 文档顺序。段键（dict）本身不产出。"""
    entries: list[tuple[tuple[str, ...], str, object]] = []

    def visit(section: tuple[str, ...], mapping: dict) -> None:
        for key, value in mapping.items():
            if isinstance(value, dict):
                visit(section + (key,), value)
            else:
                entries.append((section, key, value))

    visit((), table)
    return entries
