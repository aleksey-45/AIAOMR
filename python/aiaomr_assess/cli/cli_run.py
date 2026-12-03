"""C++ CLI 子进程调用与 review 文件拷贝（从 cli.py 拆出）。"""
from __future__ import annotations

import os
import shutil
import subprocess
import time
from pathlib import Path
from typing import Any

from .cli_io import display_path
from .cli_units import (
    MEASURE_JSON_NAMES,
    MEASURE_RENDER_NAMES,
    REVIEW_JSON_NAMES,
    REVIEW_RENDER_NAMES,
    ROOT,
    Unit,
    manifest_stitch_domain,
)

_CLI_HELP_CACHE: dict[str, str] = {}


def _exe_run_help(exe: Path) -> str:
    key = str(exe)
    if key not in _CLI_HELP_CACHE:
        try:
            process = subprocess.run([str(exe), "run", "--help"], capture_output=True,
                                     encoding="utf-8", errors="replace", timeout=30,
                                     cwd=str(ROOT), check=False)
            _CLI_HELP_CACHE[key] = (process.stdout or "") + (process.stderr or "")
        except (OSError, subprocess.TimeoutExpired):  # pragma: no cover - 环境异常
            _CLI_HELP_CACHE[key] = ""
    return _CLI_HELP_CACHE[key]


def _exe_supports(exe: Path, flag: str) -> bool:
    return flag in _exe_run_help(exe)


def _fast_path_enabled() -> bool:
    """AIAOMR_ASSESS_FULL=1 时强制 full dump/review（A/B 基线复现用）。"""
    return not os.environ.get("AIAOMR_ASSESS_FULL")


def run_cli(exe: Path, unit: Unit, out_dir: Path, review_root: Path, timeout: int,
            until: str, *, dump_level: str | None = None,
            review_level: str | None = None, review: bool = True) -> dict[str, Any]:
    # manifest.images 的顺序就是帧顺序（V 自上而下）；逐个文件传给 CLI，
    # 不用目录形式，避免“文件名自然序”与 manifest 顺序不一致时悄悄改变输入顺序。
    frame_args = [str(image) for image in unit.images]
    command = [
        str(exe),
        "run",
        "--input", *frame_args,
        "--out", str(out_dir),
        "--song", unit.unit_id,
        "--class", unit.cls,
        "--until", until,
        "--provider", "stub",
        "--dump",
        "--json",
    ]
    fast_path = _fast_path_enabled()
    # manifest 显式 stitch_domain（P scan / V ordered_sequence / V_row video_row）；
    # 未配置则不传，保持 CLI 默认行为（旧 assessment 行为不变）。
    stitch_domain = manifest_stitch_domain(unit)
    if stitch_domain is not None:
        command += ["--stitch-domain", stitch_domain]
    # 性能快路径（task-48）：assessment 按门需要选 dump/review 级别；旧 exe 不支持时回退 full。
    if fast_path and dump_level is not None and _exe_supports(exe, "--dump-level"):
        command += ["--dump-level", dump_level]
    if review:
        command += ["--review", "--review-root", str(review_root),
                    "--review-group", unit.cls]
        if fast_path and review_level is not None \
                and _exe_supports(exe, "--review-level"):
            command += ["--review-level", review_level]
    # 可选：manifest 声明单个小节的垂直结构（如 dev-only 的 staff+staff），原样传给 CLI。
    rows = unit.manifest.get("rows")
    if isinstance(rows, list) and rows:
        command += ["--rows", ",".join(str(row) for row in rows)]
    started = time.perf_counter()
    try:
        process = subprocess.run(command, capture_output=True, text=True, encoding="utf-8",
                                 errors="replace", timeout=timeout, cwd=str(ROOT), check=False)
    except subprocess.TimeoutExpired:
        return {
            "status": "timeout",
            "command": command,
            "duration_ms": timeout * 1000,
            "exit_code": None,
            "stdout": "",
            "stderr": "timeout",
        }
    duration_ms = int((time.perf_counter() - started) * 1000)
    return {
        "status": "done",
        "command": command,
        "duration_ms": duration_ms,
        "exit_code": process.returncode,
        "stdout": process.stdout,
        "stderr": process.stderr,
    }


def _clean(path: Path) -> None:
    if path.exists():
        shutil.rmtree(path, ignore_errors=True)


def _copy_if_absent(source: Path, target: Path, copied: list[str]) -> None:
    if target.exists():
        return
    target.parent.mkdir(parents=True, exist_ok=True)
    shutil.copy2(source, target)
    copied.append(target.relative_to(target.parents[1]).as_posix())


def _attach_final_gp5(out_dir: Path, review_dir: Path, unit: Unit,
                      base: dict[str, Any], checks: dict[str, Any],
                      events: list[dict[str, Any]]) -> None:
    """最终产物是 .gp5：CLI 已写入 review 目录；这里兜底复制并进 checks/report。"""
    source = out_dir / f"{unit.unit_id}.gp5"
    target = review_dir / f"{unit.unit_id}.gp5"
    if source.is_file() and not target.is_file():
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(source, target)
    checks["review_final_gp5"] = target.is_file()
    if target.is_file():
        base["final_gp5"] = display_path(target)
    write_data = next(
        (event["data"] for event in events
         if event.get("event") == "write.done" and isinstance(event.get("data"), dict)),
        None)
    if write_data is not None:
        base["write"] = {
            "bytes": write_data.get("bytes"),
            "measures": write_data.get("measures"),
            "incomplete_beats": write_data.get("incomplete_beats"),
            "lossy": write_data.get("lossy"),
            "lossy_reasons": write_data.get("lossy_reasons") or [],
        }


def copy_skeleton_review(out_dir: Path, review_dir: Path) -> list[str]:
    """unit 根只放页级合成图/md；所有 JSON 复制到 json/ 子目录，避免平铺。"""
    copied: list[str] = []
    review_dir.mkdir(parents=True, exist_ok=True)
    json_dir = review_dir / "json"
    json_dir.mkdir(parents=True, exist_ok=True)
    skeleton_dump = out_dir / "dump" / "skeleton"
    for name in REVIEW_JSON_NAMES:
        source = skeleton_dump / name
        if source.is_file():
            _copy_if_absent(source, json_dir / name, copied)
    for pattern in REVIEW_RENDER_NAMES:
        for source in sorted(skeleton_dump.glob(pattern)):
            _copy_if_absent(source, review_dir / source.name, copied)
        for source in sorted(out_dir.glob(pattern)):
            _copy_if_absent(source, review_dir / source.name, copied)
    return copied


def copy_measure_review(out_dir: Path, review_dir: Path) -> list[str]:
    """measure 阶段：JSON 进 json/，图/md 留在 unit 根。"""
    copied = copy_skeleton_review(out_dir, review_dir)
    review_dir.mkdir(parents=True, exist_ok=True)
    json_dir = review_dir / "json"
    json_dir.mkdir(parents=True, exist_ok=True)
    measure_dump = out_dir / "dump" / "measure"
    for pattern in MEASURE_JSON_NAMES:
        for source in sorted(measure_dump.glob(pattern)):
            _copy_if_absent(source, json_dir / source.name, copied)
    for pattern in MEASURE_RENDER_NAMES:
        for source in sorted(measure_dump.glob(pattern)):
            _copy_if_absent(source, review_dir / source.name, copied)
        for source in sorted(out_dir.glob(pattern)):
            _copy_if_absent(source, review_dir / source.name, copied)
    return copied
