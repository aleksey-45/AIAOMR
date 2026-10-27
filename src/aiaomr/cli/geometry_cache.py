"""几何类中间产物的磁盘缓存（读/写）：节奏读数与 TAB 字形/滑弦证据。

键 = 输入 SHA + 版面指纹（`layout_key`）；TAB 证据额外带缓存版本号，字形链口径一变就作废。
所有写入先写临时文件再改名。
"""

from __future__ import annotations

import hashlib
import json
from pathlib import Path

from ..score.rhythm_second_opinion import from_cache, to_cache
from ..score.tab.cache import pack_evidence, unpack_evidence
from .helpers import write_json

#: TAB 字形事实 + 滑弦结果的缓存文件名（`out/<song>/tab-geometry.json`）。
TAB_GEOMETRY = "tab-geometry.json"


def layout_key(pageset) -> str:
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
            or raw.get("layoutKey") != layout_key(pageset)):
        return {}
    return from_cache(raw)


def save_geometry_cache(
    path: Path, input_sha: str, time_signatures, pageset, geometry: dict
) -> None:
    """写缓存（原子替换）。"""
    signatures = [signature.model_dump() for signature in time_signatures]
    write_json(path, {"inputSha256": input_sha, "timeSignatures": signatures,
                      "layoutKey": layout_key(pageset), **to_cache(geometry)})


def load_tab_geometry(path: Path, input_sha: str, pageset):
    """读 TAB 证据缓存 → `(tab1, tab2, slides)`；键/版本不符或损坏时返回 None。"""
    if not path.exists():
        return None
    try:
        raw = json.loads(path.read_text(encoding="utf-8"))
    except json.JSONDecodeError:
        return None
    if raw.get("inputSha256") != input_sha or raw.get("layoutKey") != layout_key(pageset):
        return None
    try:
        return unpack_evidence(raw)
    except (ValueError, KeyError, TypeError):
        return None


def save_tab_geometry(path: Path, input_sha: str, pageset, tab1, tab2, slides) -> None:
    """写 TAB 证据缓存（原子替换）；`samples` 由 `pack_tab_facts` 丢弃，不落盘。"""
    write_json(path, {"inputSha256": input_sha, "layoutKey": layout_key(pageset),
                      **pack_evidence(tab1, tab2, slides)})
