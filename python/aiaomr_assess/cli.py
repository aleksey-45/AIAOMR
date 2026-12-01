"""AIAOMR assessment 运行器。

发现 assessment 下所有有 truth 的 ready 单元，逐个调用 C++ CLI：

- 默认 `--until purify`：M1 smoke（页数/内容框/掩码尺寸/审核图），行为与旧版兼容；
- `--until skeleton`：P 单元跑骨架层，按 `expected/skeleton.json` + GP5 truth 计算
  plan §6.3 指标/门、写 report.json/report.md，并把 skeleton dump 拷进 review 目录；
- `--until measure`：再跑 measure 层（M3），按 `expected/measure.json` + GP5 truth 计算
  note_f1/bar_duration_ok/coverage/fabrication/multi_rest_expansion 等；P 与 V/hanabi 按 truth 门，
  无 truth 单元只 smoke。休止符 R5 也按 expected.gated 进硬门。

只做编排/校验/评分，不实现读谱业务；不新增 C++ truth 读取。
退出码：0 全部门 pass；1 有失败或有 pending（未接线 ≠ 通过）；2 工具/数据错误；3 参数错误。
"""
from __future__ import annotations

import argparse
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import time
from dataclasses import dataclass, field
from datetime import datetime
from pathlib import Path
from typing import Any

from . import expected as expected_loader
from . import measure as measure_mod
from . import measure_expected as measure_expected_loader
from . import measure_truth as measure_truth_loader
from . import report as report_writer
from . import skeleton as skeleton_mod
from . import staff as staff_mod
from . import truth as truth_loader

ROOT = Path(__file__).resolve().parents[2]
ASSESSMENT = ROOT / "assessment"
DEFAULT_EXE = ROOT / "build" / "src" / "cli" / "Release" / "aiaomr.exe"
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

# purify stitch 域（CLI --stitch-domain）；manifest 可选声明，缺省不传参数（保持旧行为）。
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


def parse_events(stdout: str) -> list[dict[str, Any]]:
    events: list[dict[str, Any]] = []
    for line in stdout.splitlines():
        line = line.strip()
        if not line:
            continue
        try:
            events.append(json.loads(line))
        except json.JSONDecodeError:
            continue
    return events


def read_json(path: Path) -> dict[str, Any] | None:
    try:
        data = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError):
        return None
    return data if isinstance(data, dict) else None


def display_path(path: Path) -> str:
    try:
        return path.resolve().relative_to(ROOT).as_posix()
    except ValueError:
        return str(path.resolve())


def file_info(path: Path) -> dict[str, Any]:
    try:
        stat = path.stat()
    except OSError:
        return {"path": str(path)}
    digest = hashlib.sha256(path.read_bytes()).hexdigest()
    return {
        "path": str(path),
        "sha256": digest,
        "size": stat.st_size,
        "mtime": datetime.fromtimestamp(stat.st_mtime).isoformat(timespec="seconds"),
    }


# ---------------------------------------------------------------------------
# purify smoke（默认模式，保持旧行为）
# ---------------------------------------------------------------------------


PAGE_SOURCE_RE = re.compile(r"frame_(\d+)(?:\.\.frame_(\d+))?")
PAGE_ID_RE = re.compile(r"page_(\d+)(?:\.\w+)?")


def parse_page_source_frames(source_id: str) -> list[int] | None:
    """把 source_id 解析成帧号列表：frame_003 / frame_000..frame_003 / frame_002+frame_001。"""
    text = str(source_id or "").strip()
    if not text:
        return None
    frames: list[int] = []
    for part in text.split("+"):
        match = PAGE_SOURCE_RE.fullmatch(part.strip())
        if match is None:
            return None
        start = int(match.group(1))
        end = int(match.group(2)) if match.group(2) is not None else start
        if end < start:
            return None
        frames.extend(range(start, end + 1))
    return frames


def page_semantics_checks(unit: Unit, report: dict[str, Any] | None) -> dict[str, Any]:
    """purify 页语义硬门：页数/每页 sources/页序/page_001 是否与输入帧序一致。

    模式：
    - `scan_pages`：P 扫描，页数=输入图数且 page id 连续（page_001..）；
    - `preserve_input_pages`：manifest 显式 `preserve_input_pages: true` +
      `stitch_domain: ordered_sequence`（新前端有序图片）；每页 sources 必须唯一（单帧超高切页
      允许同帧多页）、页数>=输入帧数、页序=输入帧序、page_001 只含 frame 0；
    - `ordered_scroll`（默认有序 V 旧滚动语料）：允许页含多帧/重叠帧（拼接语义），但要求
      page_001 从 frame 0 开始、各页首帧非降序、帧号在输入范围内；
    - `video_row`：行模式页由印刷小节号重排，不要求页序=输入帧序，只校验帧号来源可解析且在范围。
    混合 sources 在 `preserve_input_pages` 模式直接 fail；legacy/row 模式允许并记录。
    """
    pages = list((report or {}).get("pages") or [])
    checks: dict[str, Any] = {}
    failures: list[str] = []
    inputs = len(unit.images)
    domain = unit.manifest.get("stitch_domain")
    preserve = bool(unit.manifest.get("preserve_input_pages", False))
    if unit.cls in {"P"} or domain == "scan":
        mode = "scan_pages"
    elif domain == "video_row":
        mode = "video_row"
    elif domain == "ordered_sequence" and preserve:
        mode = "preserve_input_pages"
    else:
        mode = "ordered_scroll"
    checks["page_semantics_mode"] = mode
    checks["page_count"] = len(pages)
    checks["page_count_expected"] = inputs

    page_sources: list[dict[str, Any]] = []
    parsed: list[list[int] | None] = []
    for index, page in enumerate(pages):
        source_id = str(page.get("source_id") or "")
        raw_frames = page.get("source_frames")
        frames: list[int] | None = None
        if isinstance(raw_frames, list) and raw_frames:
            try:
                candidate = [int(frame) for frame in raw_frames]
            except (TypeError, ValueError):
                candidate = []
            if candidate and all(frame >= 0 for frame in candidate):
                frames = candidate
        if frames is None:
            frames = parse_page_source_frames(source_id)
        parsed.append(frames)
        page_sources.append(
            {"page": index, "source_id": source_id, "frames": frames,
             "source_frames": raw_frames if isinstance(raw_frames, list) else None})
    checks["page_sources"] = page_sources

    if mode == "scan_pages":
        page_ids: list[int | None] = []
        for page in pages:
            match = PAGE_ID_RE.fullmatch(str(page.get("source_id") or ""))
            page_ids.append(int(match.group(1)) if match is not None else None)
        checks["page_ids_sequential"] = page_ids == list(range(1, len(pages) + 1))
        checks["page_count_matches_inputs"] = len(pages) == inputs
        if not checks["page_ids_sequential"]:
            failures.append(f"scan page id 非连续: {page_ids}")
        if not checks["page_count_matches_inputs"]:
            failures.append(f"scan 页数 {len(pages)} != 输入图数 {inputs}")
    elif mode == "video_row":
        checks["page_sources_parsed"] = bool(pages) and all(
            frames is not None for frames in parsed)
        checks["page_frames_in_range"] = all(
            0 <= frame < inputs for frames in parsed if frames for frame in frames)
        if not checks["page_sources_parsed"]:
            failures.append("video_row 页 source_id 无法解析为 frame 来源")
        if not checks["page_frames_in_range"]:
            failures.append("video_row 页包含越界 frame 号")
    elif mode == "preserve_input_pages":
        checks["page_sources_parsed"] = bool(pages) and all(
            frames is not None for frames in parsed)
        checks["page_sources_unique"] = all(
            len(set(frames)) == 1 for frames in parsed if frames is not None)
        first_frames = [frames[0] for frames in parsed if frames]
        checks["page_001_starts_frame_000"] = bool(first_frames) and first_frames[0] == 0
        checks["page_order_matches_input"] = (
            bool(first_frames) and first_frames == sorted(first_frames)
            and all(0 <= frame < inputs for frames in parsed if frames for frame in frames))
        checks["page_frames_complete"] = sorted(
            {frame for frames in parsed if frames for frame in frames}
        ) == list(range(inputs))
        checks["page_count_matches_inputs"] = len(pages) >= inputs
        if not checks["page_sources_parsed"]:
            failures.append("preserve 模式页 source_id 无法解析为 frame 来源")
        if not checks["page_sources_unique"]:
            failures.append("preserve 模式页混入多个 frame（sources 不唯一）")
        if not checks["page_001_starts_frame_000"]:
            failures.append("preserve 模式 page_001 不是从 frame 0 开始")
        if not checks["page_order_matches_input"]:
            failures.append("preserve 模式页序 != 输入帧序")
        if not checks["page_frames_complete"]:
            failures.append("preserve 模式页未覆盖全部输入帧")
        if not checks["page_count_matches_inputs"]:
            failures.append(f"preserve 模式页数 {len(pages)} < 输入帧数 {inputs}")
    else:  # ordered_scroll（旧滚动/有序视频语料；混合/重排 sources 是拼接预期）
        checks["page_sources_parsed"] = bool(pages) and all(
            frames is not None for frames in parsed)
        first_frames = [frames[0] for frames in parsed if frames]
        checks["page_001_starts_frame_000"] = bool(first_frames) and first_frames[0] == 0
        checks["page_frames_in_range"] = all(
            0 <= frame < inputs for frames in parsed if frames for frame in frames)
        # 旧滚动语料页序按拼接/去重重排，不强制单调；只记录（严格单调留给 preserve 模式）。
        checks["page_order_monotonic"] = (
            bool(first_frames) and first_frames == sorted(first_frames))
        checks["page_sources_mixed_allowed"] = True
        # page_001 不能把整首视频帧都塞进来（拼贴错误）；旧滚动首页只应覆盖开头一段
        page0 = parsed[0] if parsed else []
        page0_distinct = sorted(set(page0)) if page0 else []
        if page0_distinct and inputs > 1:
            span = (page0_distinct[-1] - page0_distinct[0] + 1) / float(inputs)
            checks["page_001_span_ratio"] = round(span, 4)
            checks["page_001_span_ok"] = span <= 0.75
            checks["page_001_not_whole_video"] = len(page0_distinct) < inputs
        else:
            checks["page_001_span_ratio"] = 0.0
            checks["page_001_span_ok"] = True
            checks["page_001_not_whole_video"] = True
        if not checks["page_sources_parsed"]:
            failures.append("ordered 页 source_id 无法解析为 frame 来源")
        if not checks["page_001_starts_frame_000"]:
            failures.append("page_001 不是从 frame 0 开始（拼贴/页序错误）")
        if not checks["page_frames_in_range"]:
            failures.append("ordered 页包含越界 frame 号")
        if not checks["page_001_span_ok"]:
            failures.append("page_001 覆盖跨度过大（拼贴错误：首页包含后半段/整体帧）")
    checks["page_gate_failures"] = failures
    checks["page_gate_ok"] = not failures
    return checks


def frame_order_checks(unit: Unit) -> dict[str, Any]:
    """frame_order 从“声明”改为可验证语义：声明 top_to_bottom/bottom_to_top 时，
    assessment 按 manifest.images 顺序传 CLI；要求文件名排序与声明方向一致，或显式
    `frame_order_source: manifest`（图像内容 assessment 看不到）。
    """
    checks: dict[str, Any] = {}
    declared = unit.manifest.get("frame_order")
    source = unit.manifest.get("frame_order_source")
    names = [image.name for image in unit.images]
    ascending = names == sorted(names)
    descending = names == sorted(names, reverse=True)
    multi = len(unit.images) > 1
    if unit.cls not in {"V", "S"}:
        # P 扫描多页是独立页，不依赖跨图帧序；frame_order 不适用。
        checks["frame_order_declared"] = True
        checks["frame_order_semantic"] = True
        checks["frame_order_effective"] = "manifest"
        checks["frame_order_files_ascending"] = ascending
        checks["frame_order_gate_ok"] = True
        return checks
    if declared == "top_to_bottom":
        checks["frame_order_declared"] = True
        checks["frame_order_semantic"] = ascending or source == "manifest"
    elif declared == "bottom_to_top":
        checks["frame_order_declared"] = True
        checks["frame_order_semantic"] = descending or source == "manifest"
    else:
        checks["frame_order_declared"] = not multi
        checks["frame_order_semantic"] = not multi
    checks["frame_order_effective"] = "manifest"
    checks["frame_order_files_ascending"] = ascending
    checks["frame_order_gate_ok"] = bool(
        checks["frame_order_declared"] and checks["frame_order_semantic"])
    return checks


def _page_checks_failed(checks: dict[str, Any]) -> bool:
    return checks.get("page_gate_ok") is False \
        or checks.get("frame_order_gate_ok") is False


def check_purify(unit: Unit, out_dir: Path, review_dir: Path) -> dict[str, Any]:
    checks: dict[str, Any] = {}
    recognition_dir = out_dir / "dump" / "recognition"
    profiles: list[dict[str, Any]] = []
    if recognition_dir.is_dir():
        profiles = [read_json(p) or {} for p in sorted(recognition_dir.glob("*.profile.json"))]
    checks["profile_count_ok"] = len(profiles) == len(unit.images)
    checks["class_match"] = bool(profiles) and all(
        profile.get("class") == unit.cls for profile in profiles)

    render = read_json(out_dir / "dump" / "purify" / "report.json")
    pages = (render or {}).get("pages", [])
    checks["purify_report_present"] = render is not None
    checks["pages_present"] = len(pages) >= 1
    # 页语义硬门（task-69）：按 manifest 的 stitch_domain/preserve_input_pages 决定口径；
    # page_001 拼贴/页序错误直接 fail，不能靠 V/S 特例混过 9/9。
    checks.update(page_semantics_checks(unit, render))
    checks.update(frame_order_checks(unit))
    content_ok = True
    mask_ok = True
    for page in pages:
        content = page.get("content") or [0, 0, 0, 0]
        if content[2] <= content[0] or content[3] <= content[1]:
            content_ok = False
        mask = page.get("mask") or {}
        if mask.get("width") != page.get("width") or mask.get("height") != page.get("height"):
            mask_ok = False
    checks["content_box_valid"] = content_ok
    checks["mask_size_matches"] = mask_ok
    json_dir = review_dir / "json"
    checks["review_recognition"] = any(json_dir.glob("page_*.profile.json"))
    checks["review_purify"] = (
        (json_dir / "annotations.purify.review.json").is_file()
        and bool(list(review_dir.glob("page_*.purify.review.png")))
    )
    checks["review_no_mask_png"] = not any(review_dir.glob("page_*.mask.png"))
    checks["review_no_before_after"] = (
        not any(review_dir.glob("page_*.before.png"))
        and not any(review_dir.glob("page_*.after.png"))
    )
    return {"profiles": profiles, "report": render, "checks": checks}


# ---------------------------------------------------------------------------
# CLI 调用
# ---------------------------------------------------------------------------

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


# ---------------------------------------------------------------------------
# 单元执行
# ---------------------------------------------------------------------------


def _truth_info(expected: dict[str, Any], truth_source: truth_loader.TruthSource) -> dict[str, Any]:
    scope = expected_loader.truth_scope(expected)
    systems = expected_loader.expected_systems(expected)
    full_page = expected_loader.expected_full_page(expected)
    layout_pending = expected_loader.layout_pending(expected)
    if full_page.get("display_cells") is not None:
        full_cells: int | None = int(full_page["display_cells"])
    elif systems:
        full_cells = sum(int(system["display_cells"]) for system in systems)
    elif scope.get("kind") == "full":
        full_cells = expected_loader.expected_scope_display_cells(expected)
    else:
        full_cells = None
    if scope.get("kind") == "full":
        full_sum = expected_loader.expected_measure_sum(expected)
    else:
        full_sum = full_page.get("sum_multi_rest", full_page.get("measure_sum"))
    return {
        "path": truth_source.path,
        "gp5_measures": truth_source.gp5_measures,
        "tempo": truth_source.tempo,
        "string_count": truth_source.string_count,
        "empty_runs": truth_source.empty_runs,
        "scope_kind": scope.get("kind"),
        "scope_note": scope.get("note"),
        "scope_display_cells": expected_loader.expected_scope_display_cells(expected),
        "scope_measure_sum": expected_loader.expected_measure_sum(expected),
        "full_page_cells": full_cells,
        "full_page_measure_sum": full_sum,
        "layout_pending": layout_pending,
        "layout_note": expected.get("layout_note"),
        "time_signatures": truth_source.time_signatures,
        "key_changes": truth_source.key_changes,
        "repeats": truth_source.repeats,
        "endings": truth_source.endings,
        "marks_note": expected.get("marks_note"),
        "pending": list(truth_source.notes),
        "display_model": expected.get("display_model"),
        "full_page": full_page,
    }


def run_skeleton_unit(exe: Path, unit: Unit, expected: dict[str, Any],
                      truth_source: truth_loader.TruthSource,
                      out_root: Path, review_root: Path, timeout: int,
                      deterministic: bool, keep_run2: bool) -> dict[str, Any]:
    out_dir = out_root / unit.cls / unit.unit_id
    review_dir = review_root / unit.cls / unit.unit_id
    _clean(out_dir)
    _clean(review_dir)
    review_dir.mkdir(parents=True, exist_ok=True)

    first = run_cli(exe, unit, out_dir, review_root, timeout, "skeleton")
    events = parse_events(first["stdout"])
    exit_code = first["exit_code"]
    if first["status"] == "timeout":
        return {
            "id": unit.unit_id, "class": unit.cls, "display_name": unit.display_name,
            "mode": "skeleton", "status": "error", "error": "timeout",
            "duration_ms": first["duration_ms"], "exit_code": None,
            "command": first["command"], "stderr_tail": ["timeout"],
            "review_dir": display_path(review_dir), "out_dir": display_path(out_dir),
        }

    dump_dir = out_dir / "dump" / "skeleton"
    dump = skeleton_mod.load_dump(dump_dir)
    if dump is None:
        return {
            "id": unit.unit_id, "class": unit.cls, "display_name": unit.display_name,
            "mode": "skeleton", "status": "error",
            "error": f"CLI 未产出 skeleton dump（exit={exit_code}）",
            "duration_ms": first["duration_ms"], "exit_code": exit_code,
            "command": first["command"],
            "stderr_tail": first["stderr"].strip().splitlines()[-8:],
            "events": events,
            "review_dir": display_path(review_dir), "out_dir": display_path(out_dir),
        }

    second_dump_dir: Path | None = None
    second_run: dict[str, Any] | None = None
    second_out_dir: Path | None = None
    if deterministic:
        second_out_dir = out_dir.parent / f"{out_dir.name}.run2"
        _clean(second_out_dir)
        second = run_cli(exe, unit, second_out_dir, review_root, timeout, "skeleton")
        second_run = {
            "duration_ms": second["duration_ms"],
            "exit_code": second["exit_code"],
            "status": second["status"],
        }
        second_dump = skeleton_mod.load_dump(second_out_dir / "dump" / "skeleton")
        if second_dump is not None:
            second_dump_dir = second_dump.dump_dir

    purify = check_purify(unit, out_dir, review_dir)
    copied = copy_skeleton_review(out_dir, review_dir)
    purify_report = read_json(out_dir / "dump" / "purify" / "report.json") or {}
    pages = purify_report.get("pages", [])

    evaluation = skeleton_mod.evaluate_skeleton(
        expected, truth_source=truth_source, dump=dump, second_dump_dir=second_dump_dir,
        deterministic_enabled=deterministic, exit_code=exit_code or 0, events=events,
        pages=pages)
    if second_out_dir is not None and not keep_run2:
        _clean(second_out_dir)
    status = evaluation["status"]
    if exit_code == EXIT_TOOL_ERROR:
        status = "error"
    checks = dict(purify["checks"])
    if _page_checks_failed(checks) and status != "error":
        status = "fail"
    checks["exit_ok"] = exit_code == 0
    checks["events_ok"] = bool(events) and events[-1].get("event") == "run.finished"
    checks["skeleton_dump_present"] = True
    checks["review_skeleton_present"] = (review_dir / "json" / "skeleton.json").is_file()
    checks["review_skeleton_page_review"] = bool(list(review_dir.glob("page_*.skeleton.review.png")))
    checks["skeleton_review_copied"] = copied
    checks["review_no_mask_png"] = not any(review_dir.glob("page_*.mask.png"))
    checks["review_no_before_after"] = (
        not any(review_dir.glob("page_*.before.png"))
        and not any(review_dir.glob("page_*.after.png"))
    )
    result = {
        "id": unit.unit_id,
        "class": unit.cls,
        "display_name": unit.display_name,
        "mode": "skeleton",
        "status": status,
        "duration_ms": first["duration_ms"],
        "second_run": second_run,
        "exit_code": exit_code,
        "command": first["command"],
        "stderr_tail": first["stderr"].strip().splitlines()[-8:],
        "events": events,
        "checks": checks,
        "pages": evaluation["pages"],
        "systems": evaluation["systems"],
        "measures": evaluation["measures"],
        "marks": evaluation["marks"],
        "wired": evaluation["wired"],
        "printed_coverage": evaluation["printed_coverage"],
        "metrics": evaluation["metrics"],
        "failures": evaluation["failures"],
        "pending": evaluation["pending"],
        "system_cells": evaluation["system_cells"],
        "system_cell_mismatches": evaluation["system_cell_mismatches"],
        "false_cells": evaluation["false_cells"],
        "expected_path": display_path(expected_loader.expected_path(unit.path)),
        "expected_pending": list(expected.get("pending") or []),
        "truth": _truth_info(expected, truth_source),
        "review_dir": display_path(review_dir),
        "out_dir": display_path(out_dir),
    }
    return result


def _measure_truth_info(expected: dict[str, Any]) -> dict[str, Any]:
    """measure truth 概要（从 expected/measure.json 的 truth/truth_scope 读；真值已对账）。"""
    scope = expected.get("truth_scope") or {}
    truth = expected.get("truth") or {}
    return {
        "path": truth.get("path"),
        "gp5_measures": truth.get("gp5_measures"),
        "string_count": truth.get("string_count"),
        "notes_total": truth.get("notes_total"),
        "rest_beats": truth.get("rest_beats"),
        "tie_in_total": truth.get("tie_in_total"),
        "scope_kind": scope.get("kind"),
        "scope_printed_from": scope.get("printed_from"),
        "scope_printed_to": scope.get("printed_to"),
        "scope_display_cells": scope.get("display_cells"),
        "scope_measure_sum": scope.get("sum_multi_rest"),
        "scope_notes": scope.get("note_count"),
        "record_only": bool(expected.get("record_only")),
        "pending": list(expected.get("pending") or []),
    }


def _write_measure_review(review_dir: Path, unit: Unit, expected: dict[str, Any],
                          truth_info: dict[str, Any], evaluation: dict[str, Any],
                          exit_code: int, conflicts_md: Path | None = None) -> Path:
    """review 目录平铺的 measure_review.md（TAB-only：列/音/tie/顺序/覆盖/truth 冲突）。"""
    metrics = evaluation["metrics"]
    conflicts = evaluation.get("truth_conflicts") or {}
    conflict_cells = list(conflicts.get("cells") or [])
    total_notes = evaluation.get("total_notes", 0)
    total_ties = evaluation.get("total_ties", 0)
    excluded_notes = evaluation.get("excluded_conflict_notes", 0)
    excluded_ties = evaluation.get("excluded_conflict_ties", 0)
    scored_new = evaluation.get("actual_notes", 0)
    scored_ties = evaluation.get("actual_ties", 0)
    lines = [
        f"# measure review — {unit.cls}/{unit.unit_id}（TAB-only）",
        "",
        f"- status：**{evaluation['status']}**（CLI exit={exit_code}，schema={evaluation['schema']}）",
        (f"- expected：cells={evaluation['expected_cells']} 参与评分新弹响="
         f"{evaluation['expected_notes']} tie_in={evaluation['expected_ties']} "
         f"record_only={evaluation['record_only']}"),
        (f"- truth：gp5 小节={truth_info.get('gp5_measures')} 音数={truth_info.get('notes_total')} "
         f"tie_in_total={truth_info.get('tie_in_total')}"),
        (f"- 最终产物：{unit.unit_id}.gp5（本目录）"
         if (review_dir / f"{unit.unit_id}.gp5").is_file() else "- 最终产物：缺失"),
        "",
        "### 计数口径（避免歧义）",
        "",
        (f"- total_notes（全部 expected 范围内实际新弹响）={total_notes}；"
        f"total_tied={total_ties}；total_columns={evaluation.get('total_columns', 0)}"),
        (f"- excluded_conflict_notes（truth_conflicts 格内实际音）={excluded_notes}；"
        f"excluded_conflict_tied={excluded_ties}；"
        f"excluded_conflict_columns={evaluation.get('excluded_conflict_columns', 0)}"),
        (f"- scored_new（排除冲突后被评分的实际新弹响）={scored_new}；"
        f"scored_tied={scored_ties}；scored_columns={evaluation.get('scored_columns', 0)}"),
        (f"- 关系：total_notes = excluded_conflict_notes + scored_new = "
         f"{excluded_notes} + {scored_new} = {total_notes}；"
         f"non_abstain cells={evaluation['readable_cells']}/{evaluation['expected_cells']}"),
        "",
        "| metric | status | observed | value | actual | expected | detail |",
        "|---|---|---|---|---|---|---|",
    ]
    for name, metric in metrics.items():
        lines.append(
            f"| {name} | {metric.get('status')} | {metric.get('observed', '—')} | "
            f"{metric.get('value')} | {metric.get('actual')} | {metric.get('expected')} | "
            f"{metric.get('detail', '')} |")
    lines.append("")
    rest_info = evaluation.get("rests") or {}
    if rest_info:
        tab_clear = rest_info.get("tab_clear") or {}
        lines += [
            "## 休止符（R5）",
            "",
            (f"- rests.json：{'present' if rest_info.get('dump_present') else 'missing'}；"
             f"variant={rest_info.get('variant')}；"
             f"rest_ablation={rest_info.get('rest_ablation')}"),
            (f"- expected rest cells/glyphs="
             f"{rest_info.get('expected_rest_cells')}/{rest_info.get('expected_rest_glyphs')}；"
             f"actual glyphs={rest_info.get('actual_rest_glyphs')}；"
             f"cell_exact={rest_info.get('cell_exact_ok')}/{rest_info.get('cell_exact_total')}；"
             f"fabrication={rest_info.get('fabrication')}；"
             f"whole_half_confusion={rest_info.get('whole_half_confusion')}"),
            (f"- rest_tab_clear：violations={rest_info.get('tab_clear_violations')}；"
             f"列检查={tab_clear.get('columns_checked')}、evidence 检查="
             f"{tab_clear.get('evidence_checked')}、列未验证="
             f"{tab_clear.get('unverified_columns')}、完全验证="
             f"{tab_clear.get('fully_verified')}"),
        ]
        for note in rest_info.get("limitations") or []:
            lines.append(f"- 限制：{note}")
        for note in rest_info.get("warnings") or []:
            lines.append(f"- warning：{note}")
        cell_variants = rest_info.get("cell_variants") or {}
        if cell_variants:
            lines.append(f"- 逐格 variant（annotations.rests.json）：{cell_variants}")
        if rest_info.get("unmapped_actual"):
            lines.append(f"- 未识别 kind：{rest_info.get('unmapped_actual')}")
        lines.append("")
    if conflicts.get("cells"):
        lines += [
            "## truth_conflicts（已在 expected 登记，排除出准确率）",
            "",
            (f"- cells={conflict_cells}；printed={conflicts.get('printed')}；"
            f"kind={conflicts.get('kind')}"),
            f"- reason：{conflicts.get('reason')}",
            f"- excluded_from：{conflicts.get('excluded_from')}",
            ("- 说明：这些格是 video/page 与 GP truth 的内容冲突（不是识别差异），已从 "
            "tab_note_f1 / fabrication / tab_column_order_ok 中排除；measure_coverage 仍算。"),
        ]
        if conflicts_md is not None:
            lines.append(f"- 逐格 expected vs actual 摘要：`{conflicts_md.name}`")
        lines.append("")
    else:
        lines += ["## truth_conflicts", "", "- 无（本单元没有登记 page/truth 冲突格）", ""]
    if evaluation["abstain_reasons"]:
        lines.append(f"- abstain 原因：{evaluation['abstain_reasons']}")
    lines.append(
        f"- 真实差异格（已排除 truth_conflicts，前 5）：{evaluation['diff_cells'] or '无'}")
    lines += [
        "",
        "## 人工检查清单（TAB-only）",
        "",
        "- [ ] measure.json 的 measure index 与 skeleton 显示格 index 对齐",
        "- [ ] columns 按 x_ratio 升序、和弦同列多音；x_ratio ∈ 0..1",
        "- [ ] (string,fret) 与裁片 TAB 数字一致；string 1=最低音弦",
        "- [ ] tied 括号块不重复计为新弹响；mute/不可读块有 evidence/label",
        "- [ ] 空列（休止/多小节格）不是 abstain；abstain 有原因码",
        "- [ ] 页级 review 图中 TAB 数字位置与 measure.json 的列/序号一致",
        "- [ ] 已被 truth_conflicts 排除的格已人工核对（见上表 + measure_conflicts.md）",
    ]
    path = review_dir / "measure_review.md"
    path.write_text("\n".join(lines) + "\n", encoding="utf-8")
    return path


def _write_measure_conflicts(review_dir: Path, unit: Unit,
                             evaluation: dict[str, Any]) -> Path | None:
    """冲突格逐格复核清单 measure_conflicts.md（expected vs actual；图见页级 review）。"""
    conflicts = evaluation.get("truth_conflicts") or {}
    details = evaluation.get("conflicts_detail") or []
    if not conflicts.get("cells"):
        return None
    lines = [
        f"# measure truth_conflicts — {unit.cls}/{unit.unit_id}",
        "",
        (f"- cells={conflicts.get('cells')}；printed={conflicts.get('printed')}；"
        f"kind={conflicts.get('kind')}"),
        f"- reason：{conflicts.get('reason')}",
        f"- excluded_from：{conflicts.get('excluded_from')}",
        ("- 处理：这些格不是识别差异，是从 tab_note_f1 / fabrication / "
        "tab_column_order_ok 排除的 truth 冲突；measure_coverage 仍算。"),
        "",
        ("| cell | printed | expected_new | expected_ties | actual_new | actual_ties | "
        "actual_columns |"),
        "|---|---|---|---|---|---|---|",
    ]
    for item in details:
        lines.append(
            f"| {item['cell']} | {item['printed']} | {item['expected_new']} | "
            f"{item['expected_ties']} | {item['actual_new']} | {item['actual_ties']} | "
            f"{item['actual_columns']} |")
    lines += [
        "",
        ("人工核对方法：打开该页 `page_XXX.measure.review.png`（review 目录平铺）与 "
        "`measure.json` 同 index 条目，确认图面 TAB 数字与上表 actual 一致；"
        "若图面与 GP truth 冲突，保持登记并说明证据。"),
    ]
    path = review_dir / "measure_conflicts.md"
    path.write_text("\n".join(lines) + "\n", encoding="utf-8")
    return path


def _write_measure_smoke_review(review_dir: Path, unit: Unit, smoke: dict[str, Any],
                                exit_code: int) -> Path:
    lines = [
        f"# measure review — {unit.cls}/{unit.unit_id}（dev-only smoke，无 truth）",
        "",
        (f"- status：smoke ok={smoke.get('ok')}"
         f"（CLI exit={exit_code}，schema={smoke.get('schema')}）"),
        (f"- cells={smoke.get('cells')} columns={smoke.get('columns')} "
         f"notes={smoke.get('notes')} abstained={smoke.get('abstained')}"),
        (f"- rest dump：present={smoke.get('rest_dump_present')} "
         f"rests={smoke.get('rests')} rest_abstained={smoke.get('rest_abstained')} "
         f"schema_version={smoke.get('rest_schema_version')}"),
        (f"- residual audit：present={(smoke.get('audit') or {}).get('present')} "
         f"cells_with_candidates={(smoke.get('audit') or {}).get('cells_with_candidates')} "
         f"candidates={(smoke.get('audit') or {}).get('candidates')} "
         f"by_guess={(smoke.get('audit') or {}).get('by_guess')} "
         f"uncovered_ratio_max={(smoke.get('audit') or {}).get('uncovered_ratio_max')} "
         "（record-only，不影响 verdict）"),
        f"- problems={smoke.get('problems')}",
        "",
        "本单元无 truth：不比较准确率，只验证 TAB-only schema/计数（dev-only）。",
    ]
    path = review_dir / "measure_review.md"
    path.write_text("\n".join(lines) + "\n", encoding="utf-8")
    return path


def _measure_result_dict(evaluation: dict[str, Any],
                         thresholds: dict[str, Any]) -> dict[str, Any]:
    """measure 评估 -> 单元结果的口径段（run_measure_unit / run_staff_unit 共用）。"""
    return {
        "status": evaluation["status"],
        "schema": evaluation["schema"],
        "metrics": evaluation["metrics"],
        "failures": evaluation["failures"],
        "pending": evaluation["pending"],
        "record_only": evaluation["record_only"],
        "expected_cells": evaluation["expected_cells"],
        "expected_notes": evaluation["expected_notes"],
        "expected_ties": evaluation["expected_ties"],
        "actual_notes": evaluation["actual_notes"],
        "actual_ties": evaluation["actual_ties"],
        "actual_columns": evaluation["actual_columns"],
        "abstained": evaluation["abstained"],
        "abstain_reasons": evaluation["abstain_reasons"],
        "diff_cells": evaluation["diff_cells"],
        "summary": evaluation["summary"],
        "readable_cells": evaluation["readable_cells"],
        "truth_conflicts": evaluation["truth_conflicts"],
        "conflicts_detail": evaluation["conflicts_detail"],
        "total_notes": evaluation["total_notes"],
        "total_ties": evaluation["total_ties"],
        "total_columns": evaluation["total_columns"],
        "excluded_conflict_notes": evaluation["excluded_conflict_notes"],
        "excluded_conflict_ties": evaluation["excluded_conflict_ties"],
        "excluded_conflict_columns": evaluation["excluded_conflict_columns"],
        "scored_columns": evaluation["scored_columns"],
        "rests": evaluation["rests"],
        "rest_ablation": evaluation["rest_ablation"],
        "audit": evaluation.get("audit") or {},
        "thresholds": thresholds,
    }


def run_measure_unit(exe: Path, unit: Unit, expected: dict[str, Any],
                     out_root: Path, review_root: Path, timeout: int,
                     deterministic: bool, keep_run2: bool) -> dict[str, Any]:
    out_dir = out_root / unit.cls / unit.unit_id
    review_dir = review_root / unit.cls / unit.unit_id
    _clean(out_dir)
    _clean(review_dir)
    review_dir.mkdir(parents=True, exist_ok=True)

    first = run_cli(exe, unit, out_dir, review_root, timeout, "write",
                    dump_level="core", review_level="minimal")
    if first["exit_code"] not in (0, None) and first["status"] != "timeout":
        # 写层硬失败时退回 measure 跑，保证 measure 门仍可评；GP 缺失记在 checks。
        first = run_cli(exe, unit, out_dir, review_root, timeout, "measure",
                        dump_level="core", review_level="minimal", review=False)
    events = parse_events(first["stdout"])
    exit_code = first["exit_code"]
    base = {
        "id": unit.unit_id, "class": unit.cls, "display_name": unit.display_name,
        "mode": "measure", "dev_only": False, "duration_ms": first["duration_ms"],
        "exit_code": exit_code, "command": first["command"],
        "stderr_tail": first["stderr"].strip().splitlines()[-8:],
        "review_dir": display_path(review_dir), "out_dir": display_path(out_dir),
        "truth": _measure_truth_info(expected),
        "expected_path": display_path(measure_expected_loader.expected_measure_path(unit.path)),
        "expected_pending": list(expected.get("pending") or []),
    }
    if first["status"] == "timeout":
        return {**base, "status": "error", "error": "timeout", "exit_code": None}

    measure_dump_dir = out_dir / "dump" / "measure"
    dump = measure_mod.load_measure_dump(measure_dump_dir)
    if dump is None:
        return {
            **base, "status": "error", "events": events,
            "error": f"CLI 未产出 measure dump（exit={exit_code}）",
        }
    skeleton_dump = skeleton_mod.load_dump(out_dir / "dump" / "skeleton")

    second_dump_dir: Path | None = None
    second_run: dict[str, Any] | None = None
    second_out_dir: Path | None = None
    if deterministic:
        second_out_dir = out_dir.parent / f"{out_dir.name}.run2"
        _clean(second_out_dir)
        # deterministic 第二跑只比 measure.json hash：JSON-only、无 review。
        second = run_cli(exe, unit, second_out_dir, review_root, timeout, "measure",
                         dump_level="json", review=False)
        second_run = {
            "duration_ms": second["duration_ms"],
            "exit_code": second["exit_code"],
            "status": second["status"],
        }
        second_dump = measure_mod.load_measure_dump(second_out_dir / "dump" / "measure")
        if second_dump is not None:
            second_dump_dir = second_dump.dump_dir

    purify = check_purify(unit, out_dir, review_dir)
    copied = copy_measure_review(out_dir, review_dir)
    thresholds = measure_mod.load_measure_thresholds(ROOT / "assessment")
    evaluation = measure_mod.evaluate_measure(
        expected, dump=dump, skeleton_dump=skeleton_dump,
        second_dump_dir=second_dump_dir, deterministic_enabled=deterministic,
        exit_code=exit_code or 0, events=events, thresholds=thresholds)
    if second_out_dir is not None and not keep_run2:
        _clean(second_out_dir)
    status = evaluation["status"]
    if exit_code == EXIT_TOOL_ERROR:
        status = "error"
    checks = dict(purify["checks"])
    if _page_checks_failed(checks) and status != "error":
        status = "fail"
    truth_info = _measure_truth_info(expected)
    conflicts_md = _write_measure_conflicts(review_dir, unit, evaluation)
    review_md = _write_measure_review(review_dir, unit, expected, truth_info,
                                      evaluation, exit_code or 0, conflicts_md)

    skeleton_cells = len(skeleton_dump.measures) if skeleton_dump is not None else 0
    pages = 0
    systems = 0
    if skeleton_dump is not None:
        systems = len(skeleton_dump.systems)
        pages = len({int(system.get("page", 0)) for system in skeleton_dump.systems})
    checks = dict(purify["checks"])
    checks["exit_ok"] = exit_code == 0
    checks["events_ok"] = bool(events) and events[-1].get("event") == "run.finished"
    checks["measure_dump_present"] = True
    checks["measure_schema_tab"] = dump.schema == measure_mod.SCHEMA_TAB
    checks["review_measure_json"] = (review_dir / "json" / "measure.json").is_file()
    checks["review_page_review"] = bool(list(review_dir.glob("page_*.measure.review.png")))
    checks["review_measure_review_md"] = review_md.is_file()
    checks["review_measure_conflicts_md"] = (
        conflicts_md.is_file() if conflicts_md is not None else True)
    checks["rest_dump_present"] = (measure_dump_dir / "rests.json").is_file()
    checks["review_rests_json"] = (review_dir / "json" / "rests.json").is_file()
    checks["review_rest_annotations"] = (
        review_dir / "json" / "annotations.rests.json").is_file()
    checks["measure_review_copied"] = len(copied)
    _attach_final_gp5(out_dir, review_dir, unit, base, checks, events)
    checks["review_no_mask_png"] = not any(review_dir.glob("page_*.mask.png"))
    checks["review_no_before_after"] = (
        not any(review_dir.glob("page_*.before.png"))
        and not any(review_dir.glob("page_*.after.png"))
    )
    return {
        **base,
        "status": status,
        "second_run": second_run,
        "events": events,
        "checks": checks,
        "pages": pages,
        "systems": systems,
        "cells": skeleton_cells,
        "measure": _measure_result_dict(evaluation, thresholds),
        "metrics": evaluation["metrics"],
        "failures": evaluation["failures"],
        "pending": evaluation["pending"],
        "expected_path": display_path(measure_expected_loader.expected_measure_path(unit.path)),
        "expected_pending": list(expected.get("pending") or []),
        "truth": truth_info,
    }


def run_staff_unit(exe: Path, unit: Unit, out_root: Path, review_root: Path,
                   timeout: int, expected: dict[str, Any] | None = None,
                   deterministic: bool = False,
                   keep_out: bool = False) -> dict[str, Any]:
    """staff truth 门；若单元还有 expected/measure.json，在同一次 CLI dump 上再跑 measure 门。

    staff_truth 与 expected/measure.json 同时存在的单元（P/kletka、P/night_dancer、
    P/old_man_and_sea、V/hanabi）此前只评 staff，measure 硬门（含 tab_slide_notes）从不执行；
    这里复用第一次 run_cli 的 out_dir/dump，measure 指标与 run_measure_unit 同口径。
    """
    out_dir = out_root / unit.cls / unit.unit_id
    review_dir = review_root / unit.cls / unit.unit_id
    _clean(out_dir)
    _clean(review_dir)
    review_dir.mkdir(parents=True, exist_ok=True)
    staff_truth = unit.manifest.get("staff_truth") or {}
    base = {
        "id": unit.unit_id, "class": unit.cls, "display_name": unit.display_name,
        "mode": "staff", "dev_only": False,
        "review_dir": display_path(review_dir), "out_dir": display_path(out_dir),
        "truth": {"type": "staff_symbols",
                  "path": display_path(unit.path / str(staff_truth.get("truth", "")))},
    }
    first = run_cli(exe, unit, out_dir, review_root, timeout, "write",
                    dump_level="core" if expected is not None else "json",
                    review_level="minimal")
    if first["exit_code"] not in (0, None) and first["status"] != "timeout":
        first = run_cli(exe, unit, out_dir, review_root, timeout, "measure",
                        dump_level="core" if expected is not None else "json",
                        review_level="minimal", review=False)
    events = parse_events(first["stdout"])
    exit_code = first["exit_code"]
    if first["status"] == "timeout":
        return {**base, "status": "error", "error": "timeout", "exit_code": None,
                "events": events, "duration_ms": first["duration_ms"]}
    skeleton_dump = skeleton_mod.load_dump(out_dir / "dump" / "skeleton")
    staff_path = out_dir / "dump" / "staff" / "staff.json"
    if skeleton_dump is None or not staff_path.is_file():
        return {**base, "status": "error", "events": events, "exit_code": exit_code,
                "error": "CLI 未产出 skeleton/staff dump",
                "duration_ms": first["duration_ms"]}
    staff_dump = json.loads(staff_path.read_text(encoding="utf-8"))
    truth = staff_mod.load_truth(unit.path, unit.manifest)
    accidental_bars = staff_truth.get("accidental_bars") or []
    accidental_range = ((int(accidental_bars[0]), int(accidental_bars[1]))
                        if len(accidental_bars) >= 2 else None)
    gated_counts = bool(staff_truth.get("counts_gated", True))
    evaluation = staff_mod.evaluate(truth, staff_dump, skeleton_dump,
                                    accidental_range, gated_counts)

    # 同一次 CLI dump 上追加 measure 门；deterministic 与 measure 模式一致，
    # 默认再跑一遍 CLI 比对 hash（--no-deterministic 时该门 pending，不算通过）。
    measure_result: dict[str, Any] | None = None
    measure_evaluation: dict[str, Any] | None = None
    measure_error: str | None = None
    thresholds: dict[str, Any] | None = None
    second_run: dict[str, Any] | None = None
    if expected is not None:
        thresholds = measure_mod.load_measure_thresholds(ROOT / "assessment")
        measure_dump = measure_mod.load_measure_dump(out_dir / "dump" / "measure")
        if measure_dump is None:
            measure_error = f"CLI 未产出 measure dump（exit={exit_code}）"
            measure_result = {
                "status": "error", "schema": "missing", "metrics": {},
                "failures": [measure_error], "pending": [], "error": measure_error,
                "record_only": measure_expected_loader.record_only(expected),
            }
        else:
            second_dump_dir: Path | None = None
            if deterministic:
                second_out_dir = out_dir.parent / f"{out_dir.name}.run2"
                _clean(second_out_dir)
                second = run_cli(exe, unit, second_out_dir, review_root, timeout,
                                 "measure", dump_level="json", review=False)
                second_run = {
                    "duration_ms": second["duration_ms"],
                    "exit_code": second["exit_code"],
                    "status": second["status"],
                }
                second_dump = measure_mod.load_measure_dump(
                    second_out_dir / "dump" / "measure")
                if second_dump is not None:
                    second_dump_dir = second_dump.dump_dir
            measure_evaluation = measure_mod.evaluate_measure(
                expected, dump=measure_dump, skeleton_dump=skeleton_dump,
                second_dump_dir=second_dump_dir, deterministic_enabled=deterministic,
                exit_code=exit_code or 0, events=events, thresholds=thresholds)
            if deterministic and not keep_out:
                _clean(out_dir.parent / f"{out_dir.name}.run2")
            measure_result = _measure_result_dict(measure_evaluation, thresholds)
            measure_result["truth"] = _measure_truth_info(expected)
            measure_result["expected_path"] = display_path(
                measure_expected_loader.expected_measure_path(unit.path))
            measure_result["expected_pending"] = list(expected.get("pending") or [])

    purify = check_purify(unit, out_dir, review_dir)
    copy_skeleton_review(out_dir, review_dir)
    copy_measure_review(out_dir, review_dir)
    json_dir = review_dir / "json"
    json_dir.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(staff_path, json_dir / "staff.json")
    pages = len({int(system.get("page", 0)) for system in skeleton_dump.systems})
    checks = dict(purify["checks"])
    checks.update(evaluation["checks"])
    checks.update({
        "exit_ok": exit_code == 0,
        "events_ok": bool(events) and events[-1].get("event") == "run.finished",
        "staff_dump_present": True,
        "review_staff_json": (json_dir / "staff.json").is_file(),
        "review_page_review": bool(list(review_dir.glob("page_*.staff.review.png"))),
        "review_no_mask_png": not any(review_dir.glob("page_*.mask.png")),
        "review_no_before_after": (
            not any(review_dir.glob("page_*.before.png"))
            and not any(review_dir.glob("page_*.after.png"))),
    })
    if expected is not None:
        checks["measure_evaluated"] = measure_evaluation is not None
        checks["measure_dump_present"] = (measure_result or {}).get("schema") != "missing"
        checks["measure_schema_tab"] = (
            (measure_result or {}).get("schema") == measure_mod.SCHEMA_TAB)
    _attach_final_gp5(out_dir, review_dir, unit, base, checks, events)

    # 单元 pass 需 staff 与 measure 组件都 pass；fail/pending/error 优先级沿用汇总口径。
    component_statuses = [evaluation["status"]]
    if measure_evaluation is not None:
        component_statuses.append(measure_evaluation["status"])
    if "error" in component_statuses:
        status = "error"
    elif "fail" in component_statuses:
        status = "fail"
    elif "pending" in component_statuses:
        status = "pending"
    else:
        status = "pass"
    if exit_code == EXIT_TOOL_ERROR:
        status = "error"
    elif not checks["exit_ok"] or not checks["events_ok"]:
        status = "fail"
    elif measure_error is not None:
        status = "error"
    if _page_checks_failed(checks) and status != "error":
        status = "fail"

    failures = list(evaluation["failures"])
    pending: list[str] = []
    if measure_result is not None:
        failures += [f"measure: {line}" for line in measure_result.get("failures") or []]
        if measure_result.get("status") == "pending":
            pending += [f"measure: {line}" for line in measure_result.get("pending") or []]
    result = {
        **base,
        "status": status,
        "second_run": second_run,
        "duration_ms": first["duration_ms"],
        "exit_code": exit_code,
        "command": first["command"],
        "stderr_tail": first["stderr"].strip().splitlines()[-8:],
        "events": events,
        "checks": checks,
        "pages": pages,
        "systems": len(skeleton_dump.systems),
        "cells": len(skeleton_dump.measures),
        "staff": {"status": evaluation["status"],
                  "gated_counts": evaluation["gated_counts"],
                  "metrics": evaluation["metrics"],
                  "count_mismatch": evaluation["count_mismatch"],
                  "accidental_checks": evaluation["accidental_checks"]},
        "metrics": evaluation["metrics"],
        "failures": failures,
        "pending": pending,
    }
    if measure_result is not None:
        result["measure"] = measure_result
    if expected is not None:
        result["expected_pending"] = list(expected.get("pending") or [])
    if measure_error is not None:
        result["error"] = measure_error
    return result


def run_measure_smoke_unit(exe: Path, unit: Unit, out_root: Path, review_root: Path,
                           timeout: int) -> dict[str, Any]:
    """dev-only smoke（无 truth）：只验证 CLI exit/schema/计数，不比较准确率。"""
    out_dir = out_root / unit.cls / unit.unit_id
    review_dir = review_root / unit.cls / unit.unit_id
    _clean(out_dir)
    _clean(review_dir)
    review_dir.mkdir(parents=True, exist_ok=True)
    base = {
        "id": unit.unit_id, "class": unit.cls, "display_name": unit.display_name,
        "mode": "measure", "dev_only": True,
        "review_dir": display_path(review_dir), "out_dir": display_path(out_dir),
        "truth": None,
    }
    missing_images = [str(image) for image in unit.images if not image.is_file()]
    if missing_images:
        return {**base, "status": "pass", "exit_code": None, "duration_ms": 0,
                "command": [], "stderr_tail": [],
                "smoke": {"ok": False, "problems": ["缺图（dev-only 不算失败）"],
                          "cells": 0, "columns": 0, "notes": 0, "abstained": 0,
                          "schema": "missing"},
                "warnings": [f"dev-only：缺 {len(missing_images)} 张图，跳过 smoke"]}
    first = run_cli(exe, unit, out_dir, review_root, timeout, "write",
                    dump_level="json", review_level="minimal")
    if first["exit_code"] not in (0, None) and first["status"] != "timeout":
        first = run_cli(exe, unit, out_dir, review_root, timeout, "measure",
                        dump_level="json", review_level="minimal", review=False)
    events = parse_events(first["stdout"])
    exit_code = first["exit_code"]
    if first["status"] == "timeout":
        return {**base, "status": "error", "error": "timeout", "exit_code": None,
                "events": events, "duration_ms": first["duration_ms"]}
    smoke = measure_mod.smoke_measure_dump(out_dir / "dump" / "measure")
    copied = copy_measure_review(out_dir, review_dir)
    review_md = _write_measure_smoke_review(review_dir, unit, smoke, exit_code or 0)
    problems = list(smoke.get("problems") or [])
    if exit_code != 0:
        problems.append(f"CLI exit={exit_code}")
    checks = {
        "exit_ok": exit_code == 0,
        "measure_dump_present": smoke.get("schema") != "missing",
        "measure_schema_tab": smoke.get("schema") == measure_mod.SCHEMA_TAB,
        "review_measure_json": (review_dir / "json" / "measure.json").is_file(),
        "review_measure_review_md": review_md.is_file(),
        "smoke_copied": copied,
        "review_no_mask_png": not any(review_dir.glob("page_*.mask.png")),
        "review_no_before_after": (
            not any(review_dir.glob("page_*.before.png"))
            and not any(review_dir.glob("page_*.after.png"))),
    }
    checks.update(page_semantics_checks(
        unit, read_json(out_dir / "dump" / "purify" / "report.json")))
    checks.update(frame_order_checks(unit))
    _attach_final_gp5(out_dir, review_dir, unit, base, checks, events)
    if exit_code == EXIT_TOOL_ERROR:
        status = "error"
    elif problems or _page_checks_failed(checks):
        status = "fail"
    else:
        status = "pass"
    return {
        **base,
        "status": status,
        "duration_ms": first["duration_ms"],
        "exit_code": exit_code,
        "command": first["command"],
        "stderr_tail": first["stderr"].strip().splitlines()[-8:],
        "events": events,
        "checks": checks,
        "smoke": smoke,
        "cells": smoke.get("cells"),
        "columns": smoke.get("columns"),
        "notes": smoke.get("notes"),
        "abstained": smoke.get("abstained"),
        "warnings": problems,
        "metrics": {},
        "failures": problems,
        "pending": [],
    }


def run_purify_unit(exe: Path, unit: Unit, out_root: Path, review_root: Path,
                    timeout: int) -> dict[str, Any]:
    out_dir = out_root / unit.cls / unit.unit_id
    review_dir = review_root / unit.cls / unit.unit_id
    _clean(out_dir)
    _clean(review_dir)
    run = run_cli(exe, unit, out_dir, review_root, timeout, "purify")
    events = parse_events(run["stdout"])
    details = check_purify(unit, out_dir, review_dir)
    checks = details["checks"]
    checks["exit_ok"] = run["exit_code"] == 0
    checks["events_ok"] = bool(events) and events[-1].get("event") == "run.finished"
    status = "pass" if all(bool(value) for value in checks.values() if not isinstance(value, list)) \
        else "fail"
    if run["status"] == "timeout" or run["exit_code"] == EXIT_TOOL_ERROR:
        status = "error"
    return {
        "id": unit.unit_id,
        "class": unit.cls,
        "display_name": unit.display_name,
        "mode": "purify",
        "status": status,
        "duration_ms": run["duration_ms"],
        "exit_code": run["exit_code"],
        "command": run["command"],
        "stderr_tail": run["stderr"].strip().splitlines()[-8:],
        "events": events,
        "recognition": {"class_hint_mode": True, "profiles": details["profiles"]},
        "purify": details["report"],
        "checks": checks,
        "review_dir": display_path(review_dir),
        "out_dir": display_path(out_dir),
    }


# ---------------------------------------------------------------------------
# main
# ---------------------------------------------------------------------------


class ArgumentParser(argparse.ArgumentParser):
    """把 argparse 的参数错误映射为退出码 3（0 pass / 1 fail / 2 tool / 3 args）。"""

    def error(self, message: str):
        self.print_usage(sys.stderr)
        print(f"{self.prog}: error: {message}", file=sys.stderr)
        raise SystemExit(EXIT_BAD_ARGS)


def build_parser() -> ArgumentParser:
    parser = ArgumentParser(description="run truth-bearing assessment units")
    parser.add_argument("--set", default=None,
                        help="unit class directory such as assessment/P (default: all)")
    parser.add_argument("--case", default=None, help="single unit id")
    parser.add_argument("--exe", default=str(DEFAULT_EXE))
    parser.add_argument("--until", default="purify", choices=UNTIL_CHOICES,
                        help="purify (default, M1 smoke) | skeleton | measure (M3)")
    parser.add_argument("--out", default=None,
                        help="dump root; default: temporary dir under build/tmp, removed at exit")
    parser.add_argument("--keep-out", action="store_true",
                        help="keep the default temporary dump root and run2 dir")
    parser.add_argument("--no-deterministic", action="store_true",
                        help="skip second skeleton run (deterministic metric -> pending)")
    parser.add_argument("--review-root", default=None)
    parser.add_argument("--report", default=None,
                        help="report path; default: <review-root>/report.json or <out>/report.json")
    parser.add_argument("--timeout", type=int, default=300)
    parser.add_argument("--jobs", type=int, default=1,
                        help="并行跑几个 unit（默认 1；>1 时子进程 AIAOMR_THREADS 自动下调）")
    parser.add_argument("--formal", action="store_true",
                        help="正式模式：只要产出最终 .gp5 就不判 fail/pending，内部门问题降级为 warnings")
    parser.add_argument("--json", action="store_true")
    return parser


def _unit_metrics_summary(unit: dict[str, Any]) -> dict[str, Any]:
    """index.json 每单元摘要：status + measure 关键指标（含 record 项 observed）。"""
    measure = unit.get("measure") or {}
    metrics = measure.get("metrics") or {}

    def metric_summary(name: str) -> dict[str, Any] | None:
        metric = metrics.get(name)
        if not metric:
            return None
        return {
            "status": metric.get("status"),
            "observed": metric.get("observed"),
            "gate": bool(metric.get("gate")),
            "value": metric.get("value"),
            "actual": metric.get("actual"),
            "expected": metric.get("expected"),
        }

    summary: dict[str, Any] = {
        "status": unit.get("status"),
        "dev_only": bool(unit.get("dev_only")),
        "mode": unit.get("mode"),
        "review_dir": unit.get("review_dir"),
    }
    unit_checks = unit.get("checks") or {}
    if "page_gate_ok" in unit_checks:
        summary["page_gate"] = {
            "ok": bool(unit_checks.get("page_gate_ok")) and bool(
                unit_checks.get("frame_order_gate_ok", True)),
            "mode": unit_checks.get("page_semantics_mode"),
            "failures": unit_checks.get("page_gate_failures") or [],
        }
    if measure:
        summary["measure"] = {
            "schema": measure.get("schema"),
            "tab_note_f1": metric_summary("tab_note_f1"),
            "tab_slide_notes": metric_summary("tab_slide_notes"),
            "fabrication": metric_summary("fabrication"),
            "measure_coverage": metric_summary("measure_coverage"),
            "tab_tie_notes": metric_summary("tab_tie_notes"),
            "tab_column_order_ok": metric_summary("tab_column_order_ok"),
            "abstain_rate": metric_summary("abstain_rate"),
            "truth_conflicts": (measure.get("truth_conflicts") or {}).get("cells") or [],
            "excluded_conflict_notes": measure.get("excluded_conflict_notes"),
            "scored_new": measure.get("actual_notes"),
            "scored_tied": measure.get("actual_ties"),
        }
        rest_info = measure.get("rests") or {}
        if rest_info:
            summary["measure"]["rests"] = {
                "dump_present": bool(rest_info.get("dump_present")),
                "variant": rest_info.get("variant"),
                "rest_ablation": rest_info.get("rest_ablation"),
                "expected_rest_cells": rest_info.get("expected_rest_cells"),
                "expected_rest_glyphs": rest_info.get("expected_rest_glyphs"),
                "actual_rest_glyphs": rest_info.get("actual_rest_glyphs"),
                "rest_glyph_f1": metric_summary("rest_glyph_f1"),
                "rest_cell_exact": metric_summary("rest_cell_exact"),
                "rest_fabrication": metric_summary("rest_fabrication"),
                "whole_half_confusion": metric_summary("whole_half_confusion"),
                "rest_tab_clear": metric_summary("rest_tab_clear"),
                "rest_coverage": metric_summary("rest_coverage"),
                "rest_abstain_rate": metric_summary("rest_abstain_rate"),
            }
    smoke = unit.get("smoke")
    if smoke:
        summary["smoke"] = {key: smoke.get(key) for key in
                            ("ok", "cells", "columns", "notes", "abstained", "schema")}
    return summary


def _update_review_index_summary(review_root: Path, report: dict[str, Any]) -> Path:
    """把本跑 status/指标摘要并进 review_root/index.json（保留 C++ 写的 stages）。"""
    path = Path(review_root) / "index.json"
    index: dict[str, Any] = {}
    if path.is_file():
        try:
            loaded = json.loads(path.read_text(encoding="utf-8"))
            if isinstance(loaded, dict):
                index = loaded
        except (OSError, json.JSONDecodeError):
            index = {}
    index.setdefault("schema_version", 1)
    index["mode"] = "assessment"
    index["run"] = Path(review_root).name
    index["generated_at"] = report.get("generated_at")
    index["summary"] = dict(report.get("summary") or {})
    index["exit_code"] = report.get("exit_code")
    index["report"] = {"json": "report.json", "md": "report.md"}
    existing = index.get("units") if isinstance(index.get("units"), list) else []
    by_key: dict[tuple[str, str], dict[str, Any]] = {}
    for item in existing:
        if isinstance(item, dict) and item.get("id"):
            by_key[(str(item.get("class")), str(item.get("id")))] = item
    stages = (["recognition", "purify", "skeleton", "measure"]
              if report.get("until") == "measure"
              else ["recognition", "purify", "skeleton"])
    for unit in report.get("units") or []:
        key = (str(unit.get("class")), str(unit.get("id")))
        item = by_key.get(key)
        if item is None:
            item = {"class": unit.get("class"), "id": unit.get("id")}
            by_key[key] = item
        item.setdefault("stages", stages)
        item.update(_unit_metrics_summary(unit))
        item["status"] = unit.get("status")
    index["units"] = list(by_key.values())
    path.write_text(json.dumps(index, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
    return path


def _formalize_result(result: dict[str, Any]) -> dict[str, Any]:
    """正式模式：最终 .gp5 已产出即视为交付通过，内部 gate 只记 warning。"""
    if result.get("status") in ("pass", "error"):
        return result
    if not result.get("final_gp5") or result.get("exit_code") != 0:
        return result
    gate_status = result.get("status")
    failed: list[str] = []
    checks = result.get("checks") or {}
    for name, value in checks.items():
        if value is False:
            failed.append(f"check:{name}")
    for component in ("staff", "measure"):
        obj = result.get(component)
        if not isinstance(obj, dict):
            continue
        if obj.get("status") not in (None, "pass"):
            failed.append(f"{component}:status={obj.get('status')}")
        for name, metric in (obj.get("metrics") or {}).items():
            if isinstance(metric, dict) and metric.get("status") == "fail":
                failed.append(f"{component}:{name}")
    warnings = list(result.get("warnings") or [])
    warnings.append(
        "formal: 已产出最终 .gp5；内部 gate status=" + str(gate_status) +
        " 降级为 warning" + ("（" + ", ".join(failed[:12]) + "）" if failed else ""))
    result["gate_status"] = gate_status
    result["status"] = "pass"
    result["warnings"] = warnings
    return result


def _summarize(results: list[dict[str, Any]]) -> dict[str, int]:
    summary = {"units": len(results), "pass": 0, "fail": 0, "pending": 0, "error": 0}
    for result in results:
        status = result.get("status")
        if status in summary:
            summary[status] += 1
        else:
            summary["fail"] += 1
    return summary


def _exit_code(results: list[dict[str, Any]]) -> int:
    if any(result.get("status") == "error" for result in results):
        return EXIT_TOOL_ERROR
    if any(result.get("status") == "fail" for result in results):
        return EXIT_FAILED
    if any(result.get("status") == "pending" for result in results):
        return EXIT_FAILED  # 未接线不算通过
    return EXIT_OK


def _select_units(args: argparse.Namespace) -> list[Unit]:
    selected = {args.case} if args.case else None
    units = discover(selected, include_dev_only=args.until == "measure")
    if args.set:
        set_name = Path(args.set).name
        units = [unit for unit in units if unit.path.parent.name == set_name]
    return units


class _DataError(RuntimeError):
    """expected/truth 数据错误（assessment 退出码 2）。"""


def _truth_path_or_raise(unit: Unit) -> Path:
    truth_path = unit.truth_path
    if truth_path is None or not truth_path.is_file():
        raise _DataError(f"truth 缺失: {unit.cls}/{unit.unit_id} ({truth_path})")
    return truth_path


def _prepare_skeleton(units: list[Unit]) -> list[tuple[Unit, dict[str, Any],
                                                       truth_loader.TruthSource]]:
    prepared: list[tuple[Unit, dict[str, Any], truth_loader.TruthSource]] = []
    for unit in units:
        expected = expected_loader.load_expected(unit.path)
        if expected is None:
            continue  # 无 expected：该模式退回 purify smoke
        truth_path = _truth_path_or_raise(unit)
        if expected.get("unit") != unit.unit_id:
            raise _DataError(
                f"expected.unit={expected.get('unit')!r} 与目录 {unit.unit_id!r} 不一致")
        try:
            truth_source = truth_loader.load_gp5(truth_path)
            errors = expected_loader.validate_expected(expected, truth_source)
        except (expected_loader.ExpectedError, truth_loader.TruthError) as exc:
            raise _DataError(f"{unit.cls}/{unit.unit_id}: {exc}") from exc
        if errors:
            raise _DataError(f"{unit.cls}/{unit.unit_id} expected 与 truth 对账失败: "
                             + "; ".join(errors[:6]))
        prepared.append((unit, expected, truth_source))
    return prepared


def _prepare_measure(units: list[Unit]) -> list[tuple[Unit, dict[str, Any],
                                                      measure_truth_loader.MeasureTruth]]:
    prepared: list[tuple[Unit, dict[str, Any], measure_truth_loader.MeasureTruth]] = []
    for unit in units:
        expected = measure_expected_loader.load_measure_expected(unit.path)
        if expected is None:
            continue
        truth_path = _truth_path_or_raise(unit)
        if expected.get("unit") != unit.unit_id:
            raise _DataError(
                f"expected/measure unit={expected.get('unit')!r} 与目录 {unit.unit_id!r} 不一致")
        try:
            measure_truth = measure_truth_loader.load_measure_truth(truth_path)
            errors = measure_expected_loader.validate_measure_expected(expected, measure_truth)
        except (measure_expected_loader.MeasureExpectedError,
                measure_truth_loader.MeasureTruthError) as exc:
            raise _DataError(f"{unit.cls}/{unit.unit_id}: {exc}") from exc
        if errors:
            raise _DataError(f"{unit.cls}/{unit.unit_id} expected/measure 与 truth 对账失败: "
                             + "; ".join(errors[:6]))
        prepared.append((unit, expected, measure_truth))
    return prepared


def main(argv: list[str] | None = None) -> int:
    parser = build_parser()
    args = parser.parse_args(argv)

    exe = Path(args.exe)
    if not exe.is_file():
        print(f"missing executable: {exe}", file=sys.stderr)
        return EXIT_TOOL_ERROR
    if args.timeout <= 0:
        print("--timeout must be positive", file=sys.stderr)
        return EXIT_BAD_ARGS

    units = _select_units(args)
    if not units:
        if args.case or args.set:
            print("no ready units with truth for --case/--set selection", file=sys.stderr)
            return EXIT_BAD_ARGS
        print("no ready units with truth found", file=sys.stderr)
        return EXIT_TOOL_ERROR
    domain_errors = validate_stitch_domains(units)
    if domain_errors:
        for line in domain_errors:
            print(f"manifest stitch_domain 非法: {line}", file=sys.stderr)
        return EXIT_TOOL_ERROR

    timestamp = datetime.now().strftime("%Y%m%d%H%M")
    review_root = Path(args.review_root) if args.review_root else (
        ROOT / "assessment" / "review" / timestamp)
    if not review_root.is_absolute():
        review_root = (ROOT / review_root).resolve()
    review_root.mkdir(parents=True, exist_ok=True)
    out_is_temp = args.out is None
    if out_is_temp:
        out_root = Path(tempfile.mkdtemp(prefix="aiaomr_assess_", dir=default_temp_root()))
    else:
        out_root = Path(args.out)
        if not out_root.is_absolute():
            out_root = (ROOT / out_root).resolve()
        out_root.mkdir(parents=True, exist_ok=True)
    if args.report is None:
        report_path = review_root / "report.json"
    else:
        report_path = Path(args.report)
        if not report_path.is_absolute():
            report_path = (ROOT / report_path).resolve()

    # 先加载 expected/truth，任何数据错误在跑之前失败（退出码 2）。
    prepared: list[tuple[Unit, dict[str, Any], Any]] = []
    try:
        if args.until == "skeleton":
            prepared = list(_prepare_skeleton(units))
        elif args.until == "measure":
            prepared = list(_prepare_measure(units))
    except _DataError as exc:
        print(f"expected/truth 数据错误: {exc}", file=sys.stderr)
        return EXIT_TOOL_ERROR

    prepared_ids = {item[0].unit_id for item in prepared}
    active_units = {item[0].unit_id for item in prepared if item[1]}
    dev_units = {unit.unit_id for unit in units if unit.is_dev_only}
    try:
        def run_unit(unit: Any) -> dict[str, Any]:
            """跑一个 unit 并返回 result（含 formal 降级与 stitch_domain）。"""
            if args.until == "measure" and unit.unit_id in dev_units:
                print(f"[assess] {unit.cls}/{unit.unit_id} (measure dev-only smoke)",
                      file=sys.stderr)
                result = run_measure_smoke_unit(
                    exe, unit, out_root, review_root, args.timeout)
            elif args.until == "measure" and unit.manifest.get("staff_truth"):
                expected = next((item[1] for item in prepared
                                 if item[0].unit_id == unit.unit_id), None)
                label = "staff truth+measure" if expected is not None else "staff truth"
                print(f"[assess] {unit.cls}/{unit.unit_id} ({label})",
                      file=sys.stderr)
                result = run_staff_unit(
                    exe, unit, out_root, review_root, args.timeout,
                    expected=expected,
                    deterministic=not args.no_deterministic,
                    keep_out=args.keep_out)
            elif args.until == "skeleton" and unit.unit_id in active_units:
                expected = next(item[1] for item in prepared if item[0].unit_id == unit.unit_id)
                truth_source = next(item[2] for item in prepared
                                    if item[0].unit_id == unit.unit_id)
                print(f"[assess] {unit.cls}/{unit.unit_id} (skeleton)", file=sys.stderr)
                result = run_skeleton_unit(
                    exe, unit, expected, truth_source, out_root, review_root,
                    args.timeout, not args.no_deterministic, args.keep_out)
            elif args.until == "measure" and unit.unit_id in active_units:
                expected = next(item[1] for item in prepared if item[0].unit_id == unit.unit_id)
                print(f"[assess] {unit.cls}/{unit.unit_id} (measure)", file=sys.stderr)
                result = run_measure_unit(
                    exe, unit, expected, out_root, review_root,
                    args.timeout, not args.no_deterministic, args.keep_out)
            else:
                print(f"[assess] {unit.cls}/{unit.unit_id} (purify smoke)", file=sys.stderr)
                result = run_purify_unit(exe, unit, out_root, review_root, args.timeout)
            result["stitch_domain"] = manifest_stitch_domain(unit)
            if args.formal:
                result = _formalize_result(result)
            print(f"[assess] {unit.cls}/{unit.unit_id}: {result['status']}", file=sys.stderr)
            return result

        jobs = min(max(1, args.jobs), os.cpu_count() or 1)
        previous_threads = os.environ.get("AIAOMR_THREADS")
        try:
            if jobs > 1 and previous_threads is None:
                # 并行 unit 时下调每个子进程的格级线程数，避免 CPU 过订阅。
                os.environ["AIAOMR_THREADS"] = str(max(1, 8 // jobs))
            if jobs == 1 or len(units) <= 1:
                results: list[dict[str, Any]] = [run_unit(unit) for unit in units]
            else:
                from concurrent.futures import ThreadPoolExecutor

                with ThreadPoolExecutor(max_workers=min(jobs, len(units))) as pool:
                    results = list(pool.map(run_unit, units))
        finally:
            if previous_threads is None:
                os.environ.pop("AIAOMR_THREADS", None)
            else:
                os.environ["AIAOMR_THREADS"] = previous_threads

        summary = _summarize(results)
        exit_code = _exit_code(results)
        notes = (
            "skeleton 模式硬门：measure_count（truth_scope 内 sum(multi_rest_count)）、"
            "structure_f1（expected 里人工确认过的 P0 marks）、clef_key_time_ok（P；V 记录）、"
            "multirest_exact、crop_ok、deterministic（两跑 hash）、fatal_free；"
            "system_count/system_cells/printed_coverage/整页 sum 为记录项；"
            "pending = C++ 字段未接线或图面布局未冻结（pending 不算通过）。"
            if args.until == "skeleton" else
            "measure 模式（M3-TAB，只评 TAB 读谱、不含节奏）：P 硬门 tab_note_f1>=0.95、"
            "fabrication=0、measure_coverage=1.0、crop_ok、deterministic、fatal_free；"
            "tab_tie_notes/tab_column_order_ok/abstain_rate 记录。V/hanabi 也按 truth 硬门"
            "（gated=true；2026-11-20 换真实 GP 后 69 格新弹响 247/247，旧 6 格 "
            "page/truth 冲突已清空，coverage 仍算）；V/yuai、V/stay_with_me 无 truth 走 dev-only smoke"
            "（exit/schema/计数，不评准确率、不算失败）。"
            "staff truth 模式（manifest.staff_truth）：P/staff_gallery、P/kletka、"
            "P/night_dancer、P/old_man_and_sea、V/hanabi 逐小节硬门——符头位置/空心/多检漏检、"
            "临时记号（全部 truth 小节）任何一条不等即 fail；符干/横梁/符尾 mark/hook 计数在"
            "gallery + 三个 P 真扫描单元为硬门；V/hanabi 的 stems/beams/flags/hooks 也已转硬门"
            "（bars 28/29/59/87/88/89 的渲染约定差异用 truth counts override 记录，见 "
            "assessment/V/hanabi/truth/staff_symbols_truth.json）；truth 派生自 GP8 排版口径，"
            "不读检测器输出。"
            "staff truth 单元若同时有 expected/measure.json（kletka/night_dancer/"
            "old_man_and_sea/hanabi），复用同一次 CLI dump 再跑 measure 门（含 tab_slide_notes），"
            "unit status 需 staff 与 measure 都 pass；deterministic 默认跑第二遍，"
            "--no-deterministic 时 measure deterministic 门 pending（pending 不算通过）。"
            "recognition 以 --class 提示模式运行（无 DEEPSEEK_API_KEY，AI 路径未执行）；"
            "purify 只做结构 smoke（页数/内容框/掩码尺寸/审核图），没有像素或音符级 truth 门。")
        notes_detail: list[str] = []
        if args.until in ("skeleton", "measure"):
            uncovered = [unit for unit in units
                         if unit.unit_id not in prepared_ids
                         and not (args.until == "measure" and unit.is_dev_only)
                         and not (args.until == "measure"
                                  and unit.manifest.get("staff_truth"))]
            if uncovered:
                expected_name = "skeleton" if args.until == "skeleton" else "measure"
                notes_detail.append(
                    f"以下单元没有 expected/{expected_name}.json，本次按 purify smoke 跑：" +
                    ", ".join(f"{unit.cls}/{unit.unit_id}" for unit in uncovered))
            if args.until == "measure":
                dev = [unit for unit in units if unit.is_dev_only]
                if dev:
                    notes_detail.append(
                        "dev-only smoke（无 truth，不比较准确率、不算失败）：" +
                        ", ".join(f"{unit.cls}/{unit.unit_id}" for unit in dev))
        if args.until == "skeleton":
            notes_detail.append(
                "measure_count 比较 sum(multi_rest_count)（展开后小节数）；truth_scope=printed_range "
                "的单元（old_man_and_sea）只取前 truth_scope.display_cells 个检测格进硬门，"
                "整页其余内容只记录。")
            notes_detail.append(
                "假格候选 = 系统内 box 宽度 < 3×deg 的碎格；逐系统 diff 见 report.md。")
        if args.until == "measure":
            notes_detail.extend([
                ("tab_note_f1 匹配键 (cell,string,fret) 多重集：expected=truth 新弹响"
                 "（tie_in=false），actual=检测 tied=false 块；string 1=最低音弦（GP5 TAB）。"),
                ("tab_column_order_ok 记录 expected 按 tick 分组的和弦（组内弦号排序）vs actual "
                 "按 x_ratio 升序的列（组内弦号排序）完全一致的比例；tab_tie_notes 记录 actual "
                 "tied 块 vs truth tie_in 数量。"),
                "节奏/时值/bar 自洽已从本模块删除（待新节奏设计）；expected/measure.json 不变。",
                "old_man_and_sea 只评测 truth_scope=印刷 1–38 的 17 个显示格；整页其余只记录。",
                ("V/hanabi 按 truth 硬门（gated）：2026-11-20 换真实 GP 后旧 6 格 page/truth 冲突"
                 "已消失，69 格新弹响逐格 0 差异；V/yuai、V/stay_with_me 无 truth → dev-only smoke，"
                 "不算失败。"),
                ("purify stitch_domain（manifest 显式值；未配置=不传 --stitch-domain，保持旧行为）："
                 + ", ".join(f"{unit.cls}/{unit.unit_id}="
                             f"{manifest_stitch_domain(unit) or '—'}" for unit in units)),
            ])
        report = {
            "schema_version": 1,
            "generated_at": datetime.now().isoformat(timespec="seconds"),
            "mode": ("M1-smoke" if args.until == "purify" else args.until),
            "until": args.until,
            "exe": file_info(exe),
            "out_root": str(out_root),
            "out_is_temp": out_is_temp,
            "review_root": display_path(review_root),
            "notes": notes,
            "notes_detail": notes_detail,
            "units": results,
            "summary": {**summary, "dev_only": len(dev_units)},
            "dev_only_units": sorted(dev_units),
            "exit_code": exit_code,
        }
        review_report_path = review_root / "report.json"
        targets = [report_path]
        if review_report_path.resolve() != report_path.resolve():
            targets.append(review_report_path)
        if not out_is_temp:
            out_report_path = out_root / "report.json"
            if out_report_path.resolve() not in {target.resolve() for target in targets}:
                targets.append(out_report_path)
        report["report_paths"] = [display_path(target) for target in targets]
        for target in targets:
            report_writer.write_report(report, target)
        try:
            index_path = _update_review_index_summary(review_root, report)
        except OSError as exc:  # review 写失败不影响主流程
            index_path = None
            print(f"[assess] review index summary failed: {exc}", file=sys.stderr)
        print("[assess] report: " +
              ", ".join(display_path(target) for target in targets) +
              (f"; index: {display_path(index_path)}" if index_path else ""),
              file=sys.stderr)
        if args.json:
            print(json.dumps(report, ensure_ascii=False))
        return exit_code
    finally:
        if out_is_temp:
            if args.keep_out:
                print(f"[assess] temp out kept: {out_root}", file=sys.stderr)
            else:
                shutil.rmtree(out_root, ignore_errors=True)
                print(f"[assess] temp out removed: {out_root}", file=sys.stderr)


if __name__ == "__main__":
    sys.exit(main())
