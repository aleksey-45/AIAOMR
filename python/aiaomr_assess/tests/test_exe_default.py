"""默认 aiaomr.exe 解析：优先 Ninja 产物，避免误跑旧 CMake Release 二进制。"""
from __future__ import annotations

from pathlib import Path

from aiaomr_assess.core import exe


def test_prefers_ninja_when_both_exist(tmp_path: Path, monkeypatch) -> None:
    ninja = tmp_path / "ninja.exe"
    legacy = tmp_path / "legacy.exe"
    ninja.write_bytes(b"")
    legacy.write_bytes(b"")
    monkeypatch.setattr(exe, "NINJA_EXE", ninja)
    monkeypatch.setattr(exe, "LEGACY_EXE", legacy)
    assert exe.default_exe() == ninja


def test_falls_back_to_legacy_when_ninja_missing(tmp_path: Path, monkeypatch) -> None:
    legacy = tmp_path / "legacy.exe"
    legacy.write_bytes(b"")
    monkeypatch.setattr(exe, "NINJA_EXE", tmp_path / "missing_ninja.exe")
    monkeypatch.setattr(exe, "LEGACY_EXE", legacy)
    assert exe.default_exe() == legacy


def test_missing_both_points_at_ninja_path(tmp_path: Path, monkeypatch) -> None:
    ninja = tmp_path / "missing_ninja.exe"
    monkeypatch.setattr(exe, "NINJA_EXE", ninja)
    monkeypatch.setattr(exe, "LEGACY_EXE", tmp_path / "missing_legacy.exe")
    assert exe.default_exe() == ninja