"""输入登记与中间产物写出：不碰业务判断，只做文件/哈希/JSON 的固定动作。"""

from __future__ import annotations

import hashlib
import json
from pathlib import Path

from ..kernel.config import ConfigError

#: 认得的图片后缀（大小写不敏感）。
IMAGE_SUFFIXES = {".png", ".jpg", ".jpeg", ".webp", ".bmp"}
#: 几何节奏读数缓存（read/verify/reread 共用同一文件，命中时不重跑 CV）。
RHYTHM_GEOMETRY = "rhythm-geometry.json"
#: preprocess 产物清单（`cli/preprocess.py` 写；不存在 = 干净页 no-op）。
PREPROCESS_MANIFEST = "preprocess.json"


def file_sha256(paths: list[str]) -> str:
    """输入文件的 SHA-256（按给定顺序拼起来算），登记到 `input.json`。"""
    digest = hashlib.sha256()
    for path in paths:
        with open(path, "rb") as handle:
            for chunk in iter(lambda: handle.read(1 << 20), b""):
                digest.update(chunk)
    return digest.hexdigest()


def collect_pages(path: str) -> list[str]:
    """把输入展开成页文件列表：目录取里面全部图片、单文件校验后缀。"""
    target = Path(path)
    if target.is_dir():
        pages = sorted(p for p in target.iterdir() if p.suffix.lower() in IMAGE_SUFFIXES)
        if not pages:
            raise ConfigError(f"目录里没有图片：{target}")
        return [str(p) for p in pages]
    if not target.exists():
        raise ConfigError(f"输入不存在：{target}")
    if target.suffix.lower() not in IMAGE_SUFFIXES:
        raise ConfigError(f"不支持的输入格式：{target.suffix}")
    return [str(target)]


def write_json(path: Path, payload) -> None:
    """先写临时文件再改名，避免中断留下半截 JSON。"""
    temporary = path.with_name(path.name + ".tmp")
    temporary.write_text(json.dumps(payload, ensure_ascii=False, indent=1), encoding="utf-8")
    temporary.replace(path)
