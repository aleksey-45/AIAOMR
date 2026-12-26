"""assessment 单元发现与 manifest/stitch_domain 校验（从 cli.py 拆出）。"""
from __future__ import annotations

import json
import os
from dataclasses import dataclass, field
from pathlib import Path
from typing import Any

from ..core.exe import default_exe
from ..core.unit_paths import UnitPathError, resolve_unit_path

ROOT = Path(__file__).resolve().parents[3]


ASSESSMENT = ROOT / "assessment"


# 默认二进制由 exe.default_exe() 解析（Ninja preset 产物优先，避免误跑旧 CMake Release）。
DEFAULT_EXE = default_exe()


CLASSES = ("P", "V", "S")


INSTRUMENTS = ("bass", "piano", "guitar", "clarinet", "unknown")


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
    instrument: str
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


class UnitError(RuntimeError):
    """assessment 单元目录/manifest 数据错误（退出码 2）。"""


def discover(selected: set[str] | None = None,
             include_dev_only: bool = False) -> list[Unit]:
    """发现 `assessment/<class>/<instrument>/<unit>/manifest.json` 单元。

    只接受 class/instrument/unit 三层布局；manifest.instrument 必须与父目录一致，
    unit id 全局唯一（out/review 的 `<class>/<unit>` 布局与 `--case` 都依赖它）。
    """
    units: list[Unit] = []
    seen: dict[str, Unit] = {}
    for cls in CLASSES:
        base = ASSESSMENT / cls
        if not base.is_dir():
            continue
        for instrument_dir in sorted(p for p in base.iterdir() if p.is_dir()):
            instrument = instrument_dir.name
            if instrument not in INSTRUMENTS:
                raise UnitError(
                    f"{cls}/{instrument}: 未知 instrument 目录"
                    f"（可选 {', '.join(INSTRUMENTS)}）；单元必须位于 "
                    f"assessment/<class>/<instrument>/<unit>/")
            for directory in sorted(p for p in instrument_dir.iterdir() if p.is_dir()):
                manifest_path = directory / "manifest.json"
                if not manifest_path.is_file():
                    continue
                rel = f"{cls}/{instrument}/{directory.name}"
                try:
                    manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
                except (OSError, ValueError) as exc:  # JSONDecodeError/UnicodeDecodeError 皆 ValueError
                    raise UnitError(f"{rel}: manifest.json 无法读取: {exc}") from exc
                if not isinstance(manifest, dict):
                    raise UnitError(f"{rel}: manifest.json 顶层必须是对象")
                unit_id = manifest.get("id")
                if not isinstance(unit_id, str) or not unit_id:
                    raise UnitError(f"{rel}: manifest 缺少 id")
                if unit_id != directory.name:
                    raise UnitError(
                        f"{rel}: manifest.id={unit_id!r} 与目录名 {directory.name!r} 不一致")
                if manifest.get("class") != cls:
                    raise UnitError(
                        f"{rel}: manifest.class={manifest.get('class')!r} 与 class 目录 "
                        f"{cls!r} 不一致")
                declared = manifest.get("instrument")
                if declared not in INSTRUMENTS:
                    raise UnitError(
                        f"{rel}: manifest.instrument={declared!r} 非法"
                        f"（可选 {', '.join(INSTRUMENTS)}）")
                if declared != instrument:
                    raise UnitError(
                        f"{rel}: manifest.instrument={declared!r} 与父目录 "
                        f"{instrument!r} 不一致")
                if unit_id in seen:
                    other = seen[unit_id]
                    raise UnitError(
                        f"重复 unit id {unit_id!r}: "
                        f"{other.cls}/{other.instrument}/{other.unit_id} 与 {rel}")
                # manifest 路径只允许落在单元目录内（绝对路径/`..`/软链接逃逸一律拒绝）。
                try:
                    images = [resolve_unit_path(directory, rel_img)
                              for rel_img in manifest.get("images", [])]
                    truth = manifest.get("truth")
                    if isinstance(truth, dict) and truth.get("path"):
                        resolve_unit_path(directory, truth["path"])
                    staff_truth = manifest.get("staff_truth")
                    if isinstance(staff_truth, dict) and staff_truth.get("truth"):
                        resolve_unit_path(directory, staff_truth["truth"])
                except UnitPathError as exc:
                    raise UnitError(f"{rel}: manifest 路径越出单元目录: {exc}") from exc
                unit = Unit(cls=cls, instrument=instrument, unit_id=unit_id,
                            path=directory, manifest=manifest,
                            images=images)
                seen[unit_id] = unit
                if manifest.get("truth") is None and not include_dev_only:
                    continue
                if selected and unit_id not in selected:
                    continue
                units.append(unit)
    return units
