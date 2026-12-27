"""C++ CLI 子进程调用与 review 文件拷贝（从 cli.py 拆出）。"""
from __future__ import annotations

import os
import shutil
import subprocess
import time
from collections.abc import Iterable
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

# P0-12 assessment auto+stub 离线回放：env 指向含 P/V/S 子目录的 stub fixture 根。
ASSESS_STUB_DIR_ENV = "AIAOMR_ASSESS_STUB_DIR"
STUB_PROVIDER = "stub"

# review 安全清理（P0-1）：只允许受控生成目录。
# 受控根（相对 ROOT）：assessment/review 与 build/tmp；--out 输出根由 main 显式登记。
REVIEW_GROUP_NAMES = ("single", "P", "V", "S")
REVIEW_GENERATED_ENTRIES = ("P", "V", "S", "single", "report.json", "report.md", "index.json")
_REVIEW_ROOTS: set[Path] = set()
_OUT_ROOTS: set[Path] = set()


class UnsafeCleanError(ValueError):
    """拒绝清理受控生成目录之外的路径；抛出前不执行任何删除。"""


def _strip_win_extended_prefix(path: Path) -> Path:
    """去掉 Windows `\\\\?\\` 扩展长度前缀再比较；`Path.resolve()` 偶尔会瞬时给出该前缀。

    仅用于路径归属比较；真正删除仍用 resolve 后的原路径（长路径保留扩展前缀）。
    """
    text = str(path)
    if text.startswith("\\\\?\\UNC\\"):
        return Path("\\\\" + text[len("\\\\?\\UNC\\"):])
    if text.startswith("\\\\?\\"):
        return Path(text[4:])
    return path


def _base_root() -> Path:
    return _strip_win_extended_prefix(Path(ROOT).resolve())


def controlled_roots(root: Path | None = None) -> tuple[Path, Path]:
    """受控生成根：(<base>/assessment/review, <base>/build/tmp)。"""
    base = _strip_win_extended_prefix(Path(root).resolve()) if root is not None else _base_root()
    return (base / "assessment" / "review", base / "build" / "tmp")


def _relative_parts(target: Path, root: Path) -> tuple[str, ...] | None:
    """target 相对 root 的路径段；相等返回空元组，非后代返回 None（均先 resolve，防符号链接逃逸）。"""
    if target == root:
        return ()
    if root in target.parents:
        return target.relative_to(root).parts
    return None


def review_root_allowed(path: Path, root: Path | None = None) -> bool:
    """review 根必须位于受控生成目录：<base>/assessment/review（含自身/子目录）或 <base>/build/tmp 的严格子目录。"""
    target = _strip_win_extended_prefix(Path(path).resolve())
    if target in _REVIEW_ROOTS:
        return True
    review, tmp = controlled_roots(root)
    if target == review or review in target.parents:
        return True
    return tmp in target.parents


def register_review_root(path: Path) -> Path:
    """登记已通过 review_root_for 校验的 review 根（供 review 清理/单元清理使用）。"""
    resolved = _strip_win_extended_prefix(Path(path).resolve())
    _REVIEW_ROOTS.add(resolved)
    return resolved


def allow_clean_root(root: Path) -> None:
    """登记 --out 输出根：只用于清理其下 <class>/<unit> 形式的两段单元目录（--out 不限制位置）。"""
    _OUT_ROOTS.add(_strip_win_extended_prefix(Path(root).resolve()))


def _review_roots() -> set[Path]:
    review, _ = controlled_roots()
    return {review, *_REVIEW_ROOTS}


def _reject_protected_path(target: Path) -> None:
    """仓库根/语料目录/系统根/家目录/当前目录及其祖先永不清理。"""
    base = _base_root()
    corpus = base / "assessment"
    review = corpus / "review"
    protected = {
        base,
        corpus,
        corpus / "P",
        corpus / "V",
        corpus / "S",
    }
    cwd = _strip_win_extended_prefix(Path.cwd().resolve())
    home = _strip_win_extended_prefix(Path.home().resolve())
    anchors = {Path(target.anchor).resolve()} if target.anchor else set()
    # 语料目录下除 assessment/review 生成区外一律不清理（防止 --out 指进语料后误删）。
    in_corpus = corpus in target.parents and review not in target.parents and target != review
    if (target in protected or in_corpus or target in base.parents or target in cwd.parents
            or target == cwd or target in home.parents or target == home
            or target in anchors):
        raise UnsafeCleanError(f"refuse to clean protected path: {target}")


def _unit_dir_allowed(target: Path, roots: Iterable[Path]) -> bool:
    """目标必须是某个受控/已登记根下的两段单元目录 <class>/<unit[.run2]>。"""
    for root in roots:
        parts = _relative_parts(target, root)
        if parts is not None and len(parts) == 2 and parts[0] in REVIEW_GROUP_NAMES:
            return True
    return False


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


def assess_stub_dir() -> Path | None:
    """离线 auto+stub 回放的 fixture 根（含 P/V/S 子目录）；未设置/空白返回 None。

    相对路径按仓库根（ROOT）解析，避免依赖调用方 cwd；解析后为绝对路径，
    每单元传 `<root>/<unit.cls>` 给 CLI 的 `--stub-path`。
    """
    raw = os.environ.get(ASSESS_STUB_DIR_ENV, "").strip()
    if not raw:
        return None
    path = Path(raw)
    if not path.is_absolute():
        path = Path(ROOT) / path
    return path.resolve()


def recognition_args(unit: Unit) -> list[str]:
    """recognition 命令行参数（P0-12）。

    - 设置 AIAOMR_ASSESS_STUB_DIR：`--class auto --provider stub --stub-path <root>/<cls>`，
      走真实 auto 分类 + stub 回放，profile.provider 应为 stub；
    - 未设置：保持 class-hint 路径（`--class <cls> --provider deepseek`，跳过 AI），
      不再传裸 `--provider stub`（新校验下缺 stub-path 会被参数期拒绝）。
    """
    stub_root = assess_stub_dir()
    if stub_root is not None:
        return [
            "--class", "auto",
            "--provider", STUB_PROVIDER,
            "--stub-path", str(stub_root / unit.cls),
        ]
    return ["--class", unit.cls, "--provider", "deepseek"]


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
        "--until", until,
        *recognition_args(unit),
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
        effective_dump = dump_level
        if effective_dump == "eval" and "eval" not in _exe_run_help(exe):
            effective_dump = "core"  # 旧 exe 无 eval 级：回退到 core（含全部裁片）。
        command += ["--dump-level", effective_dump]
    if review:
        command += ["--review", "--review-root", str(review_root),
                    "--review-group", unit.cls]
        if fast_path and review_level is not None \
                and _exe_supports(exe, "--review-level"):
            command += ["--review-level", review_level]
    # 可选：manifest 声明显式乐器→谱表计划（piano/clarinet 等无 TAB 单元需要目标行），原样传给 CLI。
    instruments = unit.manifest.get("instruments")
    if isinstance(instruments, str) and instruments.strip():
        command += ["--instruments", instruments.strip()]
    # 兼容旧字段：manifest 声明单个小节的垂直结构（如 dev-only 的 staff+staff），原样传给 CLI。
    rows = unit.manifest.get("rows")
    if not (isinstance(instruments, str) and instruments.strip()) and isinstance(rows, list) and rows:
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


def _clean(path: Path, *, allowed_root: Path | None = None) -> None:
    """安全清理生成单元目录（<root>/<class>/<unit[.run2]>），不再无保护 rmtree 任意路径。

    - allowed_root 给定时（--out 输出根）：目标必须在其下且为两段单元目录；
    - 未给定时：目标必须位于受控 review 根或已登记输出根下且为两段单元目录；
    - 受控根自身、仓库根、语料目录、任意系统目录一律拒绝（抛 UnsafeCleanError，不删任何内容）。
    """
    raw = Path(path).resolve()
    target = _strip_win_extended_prefix(raw)
    _reject_protected_path(target)
    if allowed_root is not None:
        guard = Path(allowed_root).resolve()
        parts = _relative_parts(target, guard)
        if parts is None or len(parts) != 2 or parts[0] not in REVIEW_GROUP_NAMES:
            raise UnsafeCleanError(
                f"refuse to clean path outside generated unit layout: {target}")
    elif not (_unit_dir_allowed(target, _OUT_ROOTS)
              or _unit_dir_allowed(target, _review_roots())):
        raise UnsafeCleanError(f"refuse to clean uncontrolled path: {target}")
    if raw.exists():
        shutil.rmtree(raw, ignore_errors=True)


def _clean_review_root(review_root: Path, root: Path | None = None) -> None:
    """清空 review 根：只删已知产物子项（P/V/S/single 与 report/index），其它内容保留（如 other/keep）。"""
    raw = Path(review_root).resolve()
    target = _strip_win_extended_prefix(raw)
    _reject_protected_path(target)
    if not review_root_allowed(target, root):
        raise UnsafeCleanError(f"refuse to clean non-controlled review root: {target}")
    for name in REVIEW_GENERATED_ENTRIES:
        entry = raw / name
        if entry.is_symlink() or entry.is_file():
            entry.unlink(missing_ok=True)
        elif entry.is_dir():
            shutil.rmtree(entry, ignore_errors=True)


def _copy_if_absent(source: Path, target: Path, copied: list[str]) -> None:
    if target.exists():
        return
    target.parent.mkdir(parents=True, exist_ok=True)
    shutil.copy2(source, target)
    copied.append(target.relative_to(target.parents[1]).as_posix())


def _attach_final_gp(out_dir: Path, review_dir: Path, unit: Unit,
                      base: dict[str, Any], checks: dict[str, Any],
                      events: list[dict[str, Any]]) -> None:
    """最终产物是 .gp：CLI 已写入 review 目录；这里兜底复制并进 checks/report。"""
    source = out_dir / f"{unit.unit_id}.gp"
    target = review_dir / f"{unit.unit_id}.gp"
    if source.is_file() and not target.is_file():
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(source, target)
    checks["review_final_gp"] = target.is_file()
    if target.is_file():
        base["final_gp"] = display_path(target)
    write_data = next(
        (event["data"] for event in events
         if event.get("event") == "write.done" and isinstance(event.get("data"), dict)),
        None)
    review_errors = events_review_errors(events)
    if review_errors:
        base["review_errors"] = review_errors
        base.setdefault("error", "review 失败: " + "; ".join(
            f"{item.get('stage')}/{item.get('operation')}: {item.get('message')}"
            for item in review_errors))
    if write_data is not None:
        started = next(
            (event["data"] for event in events
             if event.get("event") == "write.started"
             and isinstance(event.get("data"), dict)), None)
        base["write"] = {
            "bytes": write_data.get("bytes"),
            "measures": write_data.get("measures"),
            "incomplete_beats": write_data.get("incomplete_beats"),
            "lossy": write_data.get("lossy"),
            "lossy_reasons": write_data.get("lossy_reasons") or [],
            "strict": bool(started.get("strict")) if started else None,
        }


def events_review_errors(events: list[dict[str, Any]]) -> list[dict[str, Any]]:
    """取 run.finished.review_errors（A9：review 写/复制/index 失败进入报告可见字段）。

    兼容 A10 事件信封（多一个顶层 schema_version）与旧事件流（无该键）；字段只在 data 内。
    """
    errors: list[dict[str, Any]] = []
    for event in events:
        if event.get("event") != "run.finished":
            continue
        data = event.get("data")
        raw = data.get("review_errors") if isinstance(data, dict) else None
        if isinstance(raw, list):
            errors = [item for item in raw if isinstance(item, dict)]
    return errors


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
