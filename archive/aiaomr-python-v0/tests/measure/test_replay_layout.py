"""离线回放 fixture 布局（route/correction 共用约定）：每个 case 目录只放一个 resp.json，usage 为空。"""

from __future__ import annotations

import json
from pathlib import Path

import pytest

REPLAY = Path(__file__).resolve().parents[1] / "fixtures" / "replay-correction"
RESPONSE_FILES = {"route": "route.resp.json", "correction": "correction.resp.json"}


def _layout_cases() -> list:
    cases = []
    for kind, filename in RESPONSE_FILES.items():
        for directory in sorted((REPLAY / kind).iterdir()):
            if directory.is_dir():
                cases.append(pytest.param(directory, filename, id=f"{kind}-{directory.name}"))
    return cases


@pytest.mark.parametrize(("directory", "filename"), _layout_cases())
def test_fixture_layout_and_zero_usage(directory: Path, filename: str) -> None:
    files = list(directory.iterdir())
    assert [path.name for path in files] == [filename]
    data = json.loads(files[0].read_text(encoding="utf-8"))
    assert data.get("usage") == {}
