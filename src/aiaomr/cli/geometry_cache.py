"""几何节奏读数的磁盘缓存（读/写）；键 = 输入 SHA + 拍号，跨运行复用。"""

from __future__ import annotations

import hashlib
import json
from pathlib import Path

from ..score.rhythm_second_opinion import from_cache, to_cache
from .helpers import write_json


def _layout_key(pageset) -> str:
    """版面指纹（定位结果序列化后哈希）：裁片方案变了，旧几何读数必须作废。"""
    payload = pageset.model_dump_json()
    return hashlib.sha256(payload.encode("utf-8")).hexdigest()[:16]


def load_geometry_cache(
    path: Path, input_sha: str, time_signatures, pageset
) -> dict:
    """读缓存；输入/拍号/版面变了就当没缓存。"""
    if not path.exists():
        return {}
    try:
        raw = json.loads(path.read_text(encoding="utf-8"))
    except json.JSONDecodeError:
        return {}
    signatures = [signature.model_dump() for signature in time_signatures]
    if (raw.get("inputSha256") != input_sha or raw.get("timeSignatures") != signatures
            or raw.get("layoutKey") != _layout_key(pageset)):
        return {}
    return from_cache(raw)


def save_geometry_cache(
    path: Path, input_sha: str, time_signatures, pageset, geometry: dict
) -> None:
    """写缓存（原子替换）。"""
    signatures = [signature.model_dump() for signature in time_signatures]
    write_json(path, {"inputSha256": input_sha, "timeSignatures": signatures,
                      "layoutKey": _layout_key(pageset), **to_cache(geometry)})
