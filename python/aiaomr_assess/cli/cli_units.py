"""assessment 单元发现与 manifest/stitch_domain 校验（从 cli.py 拆出）。"""
from __future__ import annotations

import json
import os
from dataclasses import dataclass, field
from pathlib import Path
from typing import Any

from ..core.exe import default_exe

ROOT = Path(__file__).resolve().parents[3]


ASSESSMENT = ROOT / "assessment"


# 默认二进制由 exe.default_exe() 解析（Ninja preset 产物优先，避免误跑旧 CMake Release）。
DEFAULT_EXE = default_exe()


CLASSES = ("P", "V", "S")


UNTIL_CHOICES = ("purify", "skeleton", "measure")


REVIEW_JSON_NAMES = ("skeleton.json",)


REVIEW_RENDER_NAMES = (
    "page_*.review.png",
    "skeleton_review.md",
)


MEASURE_JSON_NAMES = (
    "measure.json",
    "rests.json",
    "annotations.rests.json",
    "annotations.*.review.json",
)


MEASURE_RENDER_NAMES = (
    "measure_review.md",
    "page_*.review.png",
)


EXIT_OK = 0


EXIT_FAILED = 1


EXIT_TOOL_ERROR = 2


EXIT_BAD_ARGS = 3


STITCH_DOMAINS = ("scan", "ordered_sequence", "video_row")


def default_temp_root() -> Path:
    """临时输出根：优先 env，其次仓库内 build/tmp（DSH 沙箱下 CLI 不能写 %TEMP%）。"""
    override = os.environ.get("AIAOMR_ASSESS_TMPDIR")
    root = Path(override) if override else ROOT / "build" / "tmp"
    root.mkdir(parents=True, exist_ok=True)
    return root


@dataclass
class Unit:
    cls: str
    unit_id: str
    path: Path
    manifest: dict[str, Any]
    images: list[Path] = field(default_factory=list)

    @property
    def display_name(self) -> str:
        return self.manifest.get("display_name", self.unit_id)

    @property
    def truth_path(self) -> Path | None:
        truth = self.manifest.get("truth")
        if isinstance(truth, dict) and truth.get("path"):
            return self.path / truth["path"]
        return None

    @property
    def is_dev_only(self) -> bool:
        return self.manifest.get("truth") is None


def manifest_stitch_domain(unit: Unit) -> str | None:
    """manifest 的显式 stitch_domain；未配置/非法返回 None（非法由 validate 统一报错）。"""
    value = unit.manifest.get("stitch_domain")
    if value is None:
        return None
    if isinstance(value, str) and value in STITCH_DOMAINS:
        return value
    return None


def validate_stitch_domains(units: list[Unit]) -> list[str]:
    """校验 manifest.stitch_domain（可选）；非法/未知值返回错误列表（assessment 退出码 2）。"""
    errors: list[str] = []
    for unit in units:
        value = unit.manifest.get("stitch_domain")
        if value is None:
            continue
        if not isinstance(value, str) or value not in STITCH_DOMAINS:
            errors.append(
                f"{unit.cls}/{unit.unit_id}: stitch_domain={value!r} 非法"
                f"（可选 {', '.join(STITCH_DOMAINS)}）")
    return errors


def discover(selected: set[str] | None = None,
             include_dev_only: bool = False) -> list[Unit]:
    units: list[Unit] = []
    for cls in CLASSES:
        base = ASSESSMENT / cls
        if not base.is_dir():
            continue
        for directory in sorted(p for p in base.iterdir() if p.is_dir()):
            manifest_path = directory / "manifest.json"
            if not manifest_path.is_file():
                continue
            manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
            if manifest.get("truth") is None and not include_dev_only:
                continue
            if selected and manifest.get("id") not in selected:
                continue
            images = [directory / rel for rel in manifest.get("images", [])]
            units.append(Unit(cls=cls, unit_id=manifest["id"], path=directory,
                              manifest=manifest, images=images))
    return units
