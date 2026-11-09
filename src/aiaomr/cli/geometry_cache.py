"""几何类中间产物的磁盘缓存（读/写）：节奏读数、TAB 字形/滑弦证据、画像与印刷号链。

键 = 输入 SHA + 版面指纹（`layout_key`）；每类缓存额外带版本号，序列化/判据口径一变就作废。
所有写入先写临时文件再改名。
"""

from __future__ import annotations

import hashlib
import json
from dataclasses import asdict
from pathlib import Path

from pydantic import ValidationError

from ..kernel.contracts import PageSet, Skeleton
from ..score.locate.staff.numbers import PrintedChain, PrintedNumber
from ..score.preprofile import PREPROCESS_VERSION
from ..score.rhythm_second_opinion import from_cache, to_cache
from ..score.route import PageProfile
from ..score.tab.cache import pack_evidence, unpack_evidence
from .helpers import write_json

#: TAB 字形事实 + 滑弦结果的缓存文件名（`out/<song>/tab-geometry.json`）。
TAB_GEOMETRY = "tab-geometry.json"
#: 定位/骨架主产物（正文保持原格式，额外带 `_cache` 信封元数据）。
PAGESET = "pageset.json"
SKELETON = "skeleton.json"
#: preprocess 产物清单文件名（`cli/preprocess.py` 写；不存在 = 干净页 no-op）。
PREPROCESS_MANIFEST = "preprocess.json"

#: 画像/印刷号链缓存格式版本：字段或序列化口径变了就 +1（旧文件自然当没缓存）。
PAGE_PROFILE_CACHE_VERSION = 1
PRINTED_CHAIN_CACHE_VERSION = 1
#: pageset/skeleton 信封版本：序列化格式或复用条件变了就 +1（旧文件自然 miss）。
PAGESET_CACHE_VERSION = 1
SKELETON_CACHE_VERSION = 1
#: 信封元数据的键名：正文之外只放复用键，读方比较语义时忽略它。
CACHE_META = "_cache"


def layout_key(pageset) -> str:
    """版面指纹（定位结果序列化后哈希）：裁片方案变了，旧几何读数必须作废。"""
    payload = pageset.model_dump_json()
    return hashlib.sha256(payload.encode("utf-8")).hexdigest()[:16]


def _read_json(path: Path) -> dict | None:
    """读缓存 JSON；文件不存在或损坏/不是对象时返回 None（损坏当没有）。"""
    if not path.exists():
        return None
    try:
        raw = json.loads(path.read_text(encoding="utf-8"))
    except json.JSONDecodeError:
        return None
    return raw if isinstance(raw, dict) else None


def _keys_match(raw: dict, input_sha: str, pageset, version: int) -> bool:
    """缓存键 = inputSha256 + layoutKey + 版本号；任一不符即当没缓存。"""
    return (raw.get("version") == version and raw.get("inputSha256") == input_sha
            and raw.get("layoutKey") == layout_key(pageset))


def preprocess_cache_key(out_dir: Path) -> str:
    """preprocess 结果指纹 = preprocess 版本 + 逐页 ops/尺寸 sha；没有清单记 "none"。

    deskew/lowres 改过像素时 pageset/skeleton 缓存必须失效；清单不存在说明本页干净
    （preprocess 严格 no-op）。版本号始终参与，所以 preprocess 逻辑一改也会整体失效。"""
    raw = _read_json(out_dir / PREPROCESS_MANIFEST)
    ops_sha = "none"
    if raw is not None:
        pages = [
            {key: entry.get(key) for key in
             ("page", "ops", "angleDeg", "targetMp", "sizeBefore", "sizeAfter")}
            for entry in (raw.get("pages") or []) if isinstance(entry, dict)
        ]
        payload = json.dumps({"version": raw.get("version"), "pages": pages},
                             sort_keys=True, ensure_ascii=False)
        ops_sha = hashlib.sha256(payload.encode("utf-8")).hexdigest()[:16]
    return f"{PREPROCESS_VERSION}:{ops_sha}"


def _cache_body(path: Path, version: int, keys: dict[str, str]) -> dict | None:
    """读"信封 + 正文"缓存并校验键；损坏/缺字段/旧格式一律 None（当没缓存）。"""
    raw = _read_json(path)
    if raw is None:
        return None
    meta = raw.get(CACHE_META)
    if not isinstance(meta, dict) or meta.get("version") != version:
        return None
    if any(meta.get(key) != value for key, value in keys.items()):
        return None
    return {key: value for key, value in raw.items() if key != CACHE_META}


def _save_cache(path: Path, version: int, keys: dict[str, str], body: dict) -> None:
    """写"正文 + 信封元数据"缓存（原子替换）；正文保持原格式，只多一个 `_cache` 键。"""
    write_json(path, {CACHE_META: {"version": version, **keys}, **body})


def pageset_cache_fresh(out_dir: Path, input_sha: str) -> bool:
    """pageset 信封键是否命中（不解析正文）：给 preprocess 判断要不要重新解码。"""
    keys = {"inputSha256": input_sha, "preprocessKey": preprocess_cache_key(out_dir)}
    return _cache_body(out_dir / PAGESET, PAGESET_CACHE_VERSION, keys) is not None


def load_pageset(path: Path, input_sha: str, preprocess_key: str) -> PageSet | None:
    """读定位结果缓存；输入 sha / preprocess 结果 / 信封版本不符或损坏时返回 None。"""
    body = _cache_body(path, PAGESET_CACHE_VERSION,
                       {"inputSha256": input_sha, "preprocessKey": preprocess_key})
    if body is None:
        return None
    try:
        return PageSet.model_validate(body)
    except ValidationError:
        return None


def save_pageset(path: Path, input_sha: str, preprocess_key: str, pageset) -> None:
    """写定位结果缓存（原子替换）；正文是原 PageSet JSON，`_cache` 只放复用键。"""
    _save_cache(path, PAGESET_CACHE_VERSION,
                {"inputSha256": input_sha, "preprocessKey": preprocess_key},
                json.loads(pageset.model_dump_json()))


def load_skeleton(path: Path, input_sha: str, pageset, preprocess_key: str) -> Skeleton | None:
    """读骨架缓存；输入 sha / 版面指纹 / preprocess 结果 / 版本不符或损坏时返回 None。"""
    body = _cache_body(path, SKELETON_CACHE_VERSION,
                       {"inputSha256": input_sha, "layoutKey": layout_key(pageset),
                        "preprocessKey": preprocess_key})
    if body is None:
        return None
    try:
        return Skeleton.model_validate(body)
    except ValidationError:
        return None


def save_skeleton(path: Path, input_sha: str, pageset, preprocess_key: str, skeleton) -> None:
    """写骨架缓存（原子替换）；正文是原 Skeleton JSON，`_cache` 只放复用键。"""
    _save_cache(path, SKELETON_CACHE_VERSION,
                {"inputSha256": input_sha, "layoutKey": layout_key(pageset),
                 "preprocessKey": preprocess_key},
                json.loads(skeleton.model_dump_json()))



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


def load_page_profile(path: Path, input_sha: str, pageset) -> PageProfile | None:
    """读页面画像缓存；键/版本不符或字段损坏时返回 None（回落现算）。"""
    raw = _read_json(path)
    if raw is None or not _keys_match(raw, input_sha, pageset, PAGE_PROFILE_CACHE_VERSION):
        return None
    try:
        return PageProfile(**raw["profile"])
    except (KeyError, TypeError):
        return None


def save_page_profile(path: Path, input_sha: str, pageset, profile: PageProfile) -> None:
    """写页面画像缓存（原子替换）；键与几何缓存同口径。"""
    write_json(path, {"version": PAGE_PROFILE_CACHE_VERSION, "inputSha256": input_sha,
                      "layoutKey": layout_key(pageset), "profile": asdict(profile)})


def load_printed_chain(
    path: Path, input_sha: str, pageset, video_scale: bool
) -> tuple[PrintedChain, list] | None:
    """读印刷号链缓存 → `(chain, gridUncertain)`；键/版本/尺度不符或损坏时返回 None。"""
    raw = _read_json(path)
    if raw is None or not _keys_match(raw, input_sha, pageset, PRINTED_CHAIN_CACHE_VERSION):
        return None
    if bool(raw.get("videoScale")) != bool(video_scale):
        return None
    try:
        entries = tuple(
            PrintedNumber(
                page=int(entry["page"]),
                system=int(entry["system"]),
                value=None if entry["value"] is None else int(entry["value"]),
                x=float(entry["x"]),
                anchor_bar=None if entry["anchor_bar"] is None else int(entry["anchor_bar"]),
                confidence=float(entry["confidence"]),
                reasons=tuple(entry.get("reasons", ())),
            )
            for entry in raw["entries"]
        )
        grid = [dict(item) for item in raw.get("gridUncertain", [])]
    except (KeyError, TypeError, ValueError):
        return None
    return PrintedChain(entries=entries), grid


def save_printed_chain(
    path: Path, input_sha: str, pageset, video_scale: bool,
    chain: PrintedChain, grid: list,
) -> None:
    """写印刷号链缓存（原子替换）：完整 entries 供读回，`chain` 报告继续供审计/GUI。"""
    write_json(path, {"version": PRINTED_CHAIN_CACHE_VERSION, "inputSha256": input_sha,
                      "layoutKey": layout_key(pageset), "videoScale": bool(video_scale),
                      "chain": chain.report(),
                      "entries": [asdict(entry) for entry in chain.entries],
                      "gridUncertain": grid})

