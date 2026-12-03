"""默认 aiaomr.exe 解析：优先当前 Ninja preset 产物，避免误跑旧的 CMake Release 二进制。

两条构建线都存在于工作区时（本机同时有 build/ninja 与旧 build/src/cli/Release），
工具默认值必须指向当前代码构建出的 exe，否则评估/矩阵会用旧二进制得出错误结论。
"""
from __future__ import annotations

from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
NINJA_EXE = ROOT / "build" / "ninja" / "src" / "cli" / "aiaomr.exe"
LEGACY_EXE = ROOT / "build" / "src" / "cli" / "Release" / "aiaomr.exe"


def default_exe() -> Path:
    """返回默认二进制：Ninja 产物优先，其次旧 CMake 路径，都没有时返回 Ninja 路径。"""
    if NINJA_EXE.is_file():
        return NINJA_EXE
    if LEGACY_EXE.is_file():
        return LEGACY_EXE
    return NINJA_EXE