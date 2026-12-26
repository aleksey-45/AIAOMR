"""单元内相对路径解析：manifest 里的路径只允许落在单元目录内。

评估清单是外部输入：`images[]` / `truth.path` / `staff_truth.truth` 必须是单元内的相对路径，
绝对路径、`..` 与软链接逃逸一律拒绝（否则 check_units 会把单元外文件判成 ready，运行期也会去读）。
"""
from __future__ import annotations

from pathlib import Path, PurePosixPath, PureWindowsPath


class UnitPathError(ValueError):
    """manifest 里的路径越出单元目录。"""


def resolve_unit_path(unit_dir: Path, rel: object) -> Path:
    """校验并返回 `unit_dir / rel`。

    只校验、不 resolve 返回值：调用方仍用未解析路径拼 out/review 布局。
    越界（绝对路径 / `..` / 软链接指向单元外 / 非字符串）时抛 UnitPathError。
    """
    if not isinstance(rel, str) or not rel:
        raise UnitPathError("path must be a non-empty string")
    posix = PurePosixPath(rel)
    windows = PureWindowsPath(rel)
    if posix.is_absolute() or windows.is_absolute() or windows.drive:
        raise UnitPathError(f"absolute path not allowed: {rel}")
    if ".." in posix.parts or ".." in windows.parts:
        raise UnitPathError(f"'..' not allowed: {rel}")
    root = unit_dir.resolve()
    if root not in (unit_dir / rel).resolve().parents:
        raise UnitPathError(f"path escapes unit directory: {rel}")
    return unit_dir / rel
