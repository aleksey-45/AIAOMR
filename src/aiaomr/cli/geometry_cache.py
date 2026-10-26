"""几何节奏读数的磁盘缓存（读/写）；键 = 输入 SHA + 拍号，跨运行复用。"""

from __future__ import annotations

import json
from pathlib import Path

from ..score.rhythm_second_opinion import from_cache, to_cache
from .helpers import write_json


def load_geometry_cache(
    path: Path, input_sha: str, time_signatures
) -> dict:
    """读缓存；输入或拍号变了就当没缓存。"""
    if not path.exists():
        return {}
    try:
        raw = json.loads(path.read_text(encoding="utf-8"))
    except json.JSONDecodeError:
        return {}
    signatures = [signature.model_dump() for signature in time_signatures]
    if raw.get("inputSha256") != input_sha or raw.get("timeSignatures") != signatures:
        return {}
    return from_cache(raw)


def save_geometry_cache(
    path: Path, input_sha: str, time_signatures, geometry: dict
) -> None:
    """写缓存（原子替换）。"""
    signatures = [signature.model_dump() for signature in time_signatures]
    write_json(path, {"inputSha256": input_sha, "timeSignatures": signatures,
                      **to_cache(geometry)})
