"""tools/check_format.py 自测：改动行范围、未跟踪新文件整文件、忽略 build/.venv。

不需要 clang-format；只验证“查哪些文件/行”的收集逻辑（P2-4：未跟踪文件不能永远绿）。
运行：.venv\\Scripts\\python.exe -m pytest tools/tests -q
"""
from __future__ import annotations

import subprocess
import sys
from pathlib import Path

import pytest

TOOLS_DIR = Path(__file__).resolve().parents[1]
if str(TOOLS_DIR) not in sys.path:
    sys.path.insert(0, str(TOOLS_DIR))

import check_format


def _git(root: Path, *args: str) -> None:
    subprocess.run(
        ["git", *args], cwd=root, check=True, capture_output=True, text=True, encoding="utf-8"
    )


@pytest.fixture()
def repo(tmp_path: Path) -> Path:
    _git(tmp_path, "init")
    _git(tmp_path, "config", "user.email", "test@example.com")
    _git(tmp_path, "config", "user.name", "test")
    (tmp_path / "tracked.cpp").write_text("int a = 0;\n", encoding="utf-8")
    (tmp_path / ".gitignore").write_text("ignored.cpp\nbuild/\n", encoding="utf-8")
    _git(tmp_path, "add", "tracked.cpp", ".gitignore")
    _git(tmp_path, "commit", "-m", "init")
    return tmp_path


def test_untracked_cpp_full_file_and_ignored_excluded(repo: Path) -> None:
    (repo / "new.cpp").write_text("int a = 0;\nint b = 1;\n", encoding="utf-8")
    (repo / "new.hpp").write_text("int c = 0;\n", encoding="utf-8")
    (repo / "notes.md").write_text("# not source\n", encoding="utf-8")
    (repo / "ignored.cpp").write_text("int d = 0;\n", encoding="utf-8")
    (repo / "build").mkdir()
    (repo / "build" / "generated.cpp").write_text("int e = 0;\n", encoding="utf-8")
    (repo / "third_party").mkdir()
    (repo / "third_party" / "vendored.cpp").write_text("int f = 0;\n", encoding="utf-8")

    ranges = check_format.changed_ranges("HEAD", repo)

    assert ranges == {"new.cpp": [(1, 2)], "new.hpp": [(1, 1)]}


def test_tracked_changes_merge_with_untracked(repo: Path) -> None:
    (repo / "tracked.cpp").write_text("int a = 0;\n\nint b = 1;\n", encoding="utf-8")
    (repo / "new.cpp").write_text("int c = 0;\n", encoding="utf-8")

    ranges = check_format.changed_ranges("HEAD", repo)

    assert ranges["new.cpp"] == [(1, 1)]
    assert ranges["tracked.cpp"] == [(2, 3)]


def test_clean_tree_has_no_ranges(repo: Path) -> None:
    assert check_format.changed_ranges("HEAD", repo) == {}


def test_is_excluded_filters_build_variants() -> None:
    assert check_format.is_excluded("build/ninja/x.cpp")
    assert check_format.is_excluded("build_noglob/x.cpp")
    assert check_format.is_excluded("build-tmp/x.cpp")
    assert check_format.is_excluded(".venv/x.cpp")
    assert not check_format.is_excluded("src/measure/build.cpp")
