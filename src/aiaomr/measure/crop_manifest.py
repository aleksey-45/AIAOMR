"""裁片指纹清单（`crops.json`）：`--resume` 复用判据的持久化（规格 §2.4；内部产物）。"""

from __future__ import annotations

import json
from pathlib import Path

MANIFEST_NAME = "crops.json"
MANIFEST_VERSION = 1


def manifest_path(out_path: Path) -> Path:
    """一页的裁片指纹清单路径。"""
    return out_path / MANIFEST_NAME


def read_manifest(path: Path) -> dict[str, dict]:
    """读指纹清单；不存在/损坏/版本不符都当空重新建。"""
    try:
        raw = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError):
        return {}
    if not isinstance(raw, dict) or raw.get("version") != MANIFEST_VERSION:
        return {}
    crops = raw.get("crops")
    return crops if isinstance(crops, dict) else {}


def write_manifest(path: Path, crops: dict[str, dict]) -> None:
    """原子写指纹清单（先写临时文件再改名）。"""
    temporary = path.with_name(path.name + ".tmp")
    temporary.write_text(
        json.dumps({"version": MANIFEST_VERSION, "crops": crops}, ensure_ascii=False, indent=1),
        encoding="utf-8",
    )
    temporary.replace(path)
