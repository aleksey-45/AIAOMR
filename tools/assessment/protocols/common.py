"""C3 协议公共工具：固定种子、单元解析、只读评分与 CLI 调用。

设计约束（task-46）：

- 所有评分复用 ``python/aiaomr_assess`` 现有实现（evaluate_measure / staff.evaluate /
  harness evaluate_audit/evaluate_stitch），本模块只做只读封装与汇总；
- 不修改生产代码、生产阈值、assessment 门槛、默认判定；
- 扰动输入只从 ``assessment/`` 原图派生，写到 ``build/tmp/c3``；
- 每次运行记录 git HEAD、exe sha256、输入 sha256、退出码、耗时，避免把估算当实测。
"""
from __future__ import annotations

import hashlib
import json
import os
import shutil
import subprocess
import sys
import time
from collections import Counter
from dataclasses import dataclass
from datetime import datetime, timezone
from pathlib import Path
from typing import Any

ROOT = Path(__file__).resolve().parents[3]
ASSESSMENT = ROOT / "assessment"
PYTHON_DIR = ROOT / "python"
if str(PYTHON_DIR) not in sys.path:
    sys.path.insert(0, str(PYTHON_DIR))

from aiaomr_assess.cli.cli_io import display_path, file_info, parse_events  # noqa: E402
from aiaomr_assess.core.exe import default_exe  # noqa: E402
from aiaomr_assess.harness.harness_common import HOLDOUT_UNITS, split_of  # noqa: E402
from aiaomr_assess.measure import measure as measure_mod  # noqa: E402
from aiaomr_assess.measure import measure_expected as measure_expected_loader  # noqa: E402
from aiaomr_assess.measure.measure_dump import load_measure_thresholds  # noqa: E402
from aiaomr_assess.measure.measure_metrics import actual_tab_cells, expected_tab_cells  # noqa: E402
from aiaomr_assess.skeleton import skeleton as skeleton_mod  # noqa: E402
from aiaomr_assess.staff import staff as staff_mod  # noqa: E402
from aiaomr_assess.staff.rests_dump import load_rest_thresholds  # noqa: E402

SEED = 20261214
PROTOCOL_SCHEMA_VERSION = 1
CLASSES = ("P", "V", "S")
INSTRUMENTS = ("bass", "piano", "guitar", "clarinet")

_EXE_HELP_CACHE: dict[str, str] = {}


def _resolve_dump_level(exe: Path, dump_level: str) -> str:
    """旧 exe 无 eval 级时回退 core；help 按 exe 缓存，避免每个 record 重启。"""
    if dump_level != "eval":
        return dump_level
    key = str(exe)
    if key not in _EXE_HELP_CACHE:
        try:
            process = subprocess.run([str(exe), "run", "--help"], capture_output=True,
                                     encoding="utf-8", errors="replace", timeout=30,
                                     cwd=str(ROOT), check=False)
            _EXE_HELP_CACHE[key] = (process.stdout or "") + (process.stderr or "")
        except (OSError, subprocess.TimeoutExpired):
            _EXE_HELP_CACHE[key] = ""
    return "eval" if "eval" in _EXE_HELP_CACHE[key] else "core"

DEFAULT_OUT_ROOT = ROOT / "build" / "tmp" / "c3"
BUILD_TMP = ROOT / "build" / "tmp"
# 只读：历史 C3 证据归档；协议脚本默认从这里读 baseline/perturbation 等输入。
ARCHIVE_DIR = ROOT / "docs" / "archive" / "review" / "20261214_audit_evidence" / "calibration"
# 可写：协议结果默认落 build/tmp；生成物不得写回 archive（AGENTS §3）。
DEFAULT_RESULT_DIR = BUILD_TMP / "c3" / "results"
# 协议强制离线回放：即使 --class class-hint 会跳过 AI，也显式传 stub provider + 路径，
# 避免任何配置/实现变化把评估跑成真实网络调用。
STUB_ROOT = ROOT / "tools" / "assessment" / "fixtures" / "stub"

# 任务建议的 pilot 单元；old_man_and_sea 额外加入（同样有 measure truth，仅 1 页）。
DEFAULT_DEV_UNITS = ("kletka", "night_dancer", "old_man_and_sea", "staff_gallery", "hanabi")
DEFAULT_MEASURE_UNITS = ("kletka", "night_dancer", "old_man_and_sea", "hanabi")
DEFAULT_STAFF_PHOTOMETRIC_UNITS = ("staff_gallery",)
DEFAULT_HOLDOUT_UNITS = ("da_shi_sui_xiong_kou", "stay_with_me", "yuai")
DEFAULT_HOLDOUT_PERTURB_UNITS = ("da_shi_sui_xiong_kou",)


def utc_now() -> str:
    return datetime.now(timezone.utc).isoformat(timespec="seconds")


def sha256_bytes(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def sha256_file(path: Path | str) -> str:
    return sha256_bytes(Path(path).read_bytes())


def sha256_json(value: Any) -> str:
    text = json.dumps(value, ensure_ascii=False, sort_keys=True, separators=(",", ":"))
    return sha256_bytes(text.encode("utf-8"))


def read_json(path: Path | str) -> Any:
    return json.loads(Path(path).read_text(encoding="utf-8"))


def resolve_path(path_text: str | Path) -> Path:
    path = Path(path_text)
    return path if path.is_absolute() else (ROOT / path).resolve()


def write_json(path: Path | str, value: Any) -> Path:
    target = Path(path)
    target.parent.mkdir(parents=True, exist_ok=True)
    target.write_text(
        json.dumps(value, ensure_ascii=False, indent=2, sort_keys=True) + "\n",
        encoding="utf-8",
    )
    return target


def git_state() -> dict[str, Any]:
    def run(args: list[str]) -> str:
        try:
            proc = subprocess.run(
                ["git", *args], cwd=str(ROOT), capture_output=True, text=True,
                encoding="utf-8", errors="replace", timeout=20, check=False)
            return (proc.stdout or "").strip() if proc.returncode == 0 else ""
        except (OSError, subprocess.TimeoutExpired):
            return ""

    changed = [line for line in run(["status", "--porcelain"]).splitlines() if line.strip()]
    return {
        "head": run(["rev-parse", "HEAD"]),
        "dirty": bool(changed),
        "dirty_paths": changed[:40],
    }


def exe_info(exe: Path | str | None = None) -> dict[str, Any]:
    path = Path(exe) if exe else default_exe()
    info = file_info(path)
    if "path" in info:
        info["path"] = display_path(path)
    return info


def library_versions() -> dict[str, str | None]:
    versions: dict[str, str | None] = {"python": sys.version.split()[0]}
    for name in ("PIL", "numpy"):
        try:
            module = __import__(name)
            versions[name.lower()] = getattr(module, "__version__", None)
        except ImportError:  # pragma: no cover - 环境缺依赖时记录 None
            versions[name.lower()] = None
    return versions


@dataclass(frozen=True)
class UnitInfo:
    unit_id: str
    cls: str
    instrument: str
    path: Path
    manifest: dict[str, Any]
    images: list[Path]

    @property
    def split(self) -> str:
        return split_of(self.unit_id)

    @property
    def stitch_domain(self) -> str | None:
        value = self.manifest.get("stitch_domain")
        return value if isinstance(value, str) and value else None

    @property
    def rows(self) -> list[str] | None:
        value = self.manifest.get("rows")
        return [str(item) for item in value] if isinstance(value, list) and value else None

    @property
    def has_staff_truth(self) -> bool:
        staff_truth = self.manifest.get("staff_truth") or {}
        return bool(staff_truth.get("truth"))

    @property
    def staff_truth_meta(self) -> dict[str, Any]:
        return self.manifest.get("staff_truth") or {}

    @property
    def measure_expected_path(self) -> Path:
        return self.path / "expected" / "measure.json"

    @property
    def has_measure_expected(self) -> bool:
        return self.measure_expected_path.is_file()

    @property
    def audit_truth_path(self) -> Path:
        return self.path / "truth" / "audit_truth.json"

    @property
    def stitch_truth_path(self) -> Path:
        return self.path / "truth" / "stitch_truth.json"


def find_unit(unit_id: str) -> UnitInfo:
    for cls in CLASSES:
        class_dir = ASSESSMENT / cls
        if not class_dir.is_dir():
            continue
        for instrument_dir in sorted(p for p in class_dir.iterdir()
                                     if p.is_dir() and p.name in INSTRUMENTS):
            unit_path = instrument_dir / unit_id
            manifest_path = unit_path / "manifest.json"
            if manifest_path.is_file():
                manifest = read_json(manifest_path)
                images = [unit_path / rel for rel in manifest.get("images", [])]
                return UnitInfo(unit_id=unit_id, cls=cls, instrument=instrument_dir.name,
                                path=unit_path, manifest=manifest, images=images)
    raise KeyError(f"assessment unit not found: {unit_id}")


def load_units(unit_ids: list[str] | tuple[str, ...]) -> list[UnitInfo]:
    return [find_unit(unit_id) for unit_id in unit_ids]


def input_hashes(unit: UnitInfo, images: list[Path] | None = None) -> list[dict[str, Any]]:
    items: list[dict[str, Any]] = []
    for image in images if images is not None else unit.images:
        path = Path(image)
        entry: dict[str, Any] = {
            "path": display_path(path),
            "sha256": sha256_file(path),
            "bytes": path.stat().st_size,
        }
        if "assessment" in path.resolve().parts:
            try:
                entry["path"] = path.resolve().relative_to(ROOT.resolve()).as_posix()
            except ValueError:
                pass
        items.append(entry)
    return items


def thresholds_info() -> dict[str, Any]:
    """只读门槛：measure 3 个 + rest 7 个（与 Python 消费方同源）。"""
    path = ASSESSMENT / "thresholds.toml"
    values = dict(load_measure_thresholds(ASSESSMENT))
    values.update(load_rest_thresholds(ASSESSMENT))
    return {
        "path": display_path(path),
        "sha256": sha256_file(path),
        "source": "assessment/thresholds.toml [measure]",
        "values": values,
    }


def ensure_under(root: Path | str, path: Path | str) -> Path:
    """拒绝删除/写入 build/tmp 或指定根之外的目录（防止误删 assessment 原图）。"""
    resolved_root = Path(root).resolve()
    resolved = Path(path).resolve()
    if resolved == resolved_root or resolved_root not in resolved.parents:
        raise ValueError(f"path {resolved} is outside allowed root {resolved_root}")
    return resolved


def reject_archive_output(path: Path | str) -> Path:
    """输出路径落在 docs/archive 下时报错：归档是只读证据，协议结果不得写回。"""
    resolved = Path(path).resolve()
    archive_root = (ROOT / "docs" / "archive").resolve()
    if resolved == archive_root or archive_root in resolved.parents:
        raise ValueError(f"refusing to write into read-only archive: {path}")
    return Path(path)


def reset_dir(path: Path | str, allowed_root: Path | str) -> Path:
    """清理并创建受控生成目录（仅允许位于 allowed_root 之下）。"""
    target = ensure_under(allowed_root, path)
    if target.exists():
        shutil.rmtree(target)
    target.mkdir(parents=True, exist_ok=True)
    return target


def _cli_env() -> dict[str, str]:
    """子进程环境：去掉 stub/debug 开关，避免协议结果受外部回放/调试环境影响。"""
    env = dict(os.environ)
    for key in list(env):
        if key == "AIAOMR_ASSESS_STUB_DIR" or key.startswith("AIAOMR_DEBUG") \
                or key == "AIAOMR_RING_DEBUG":
            env.pop(key, None)
    return env


def cli_command(unit: UnitInfo, images: list[Path], out_dir: Path,
                *, exe: Path | str | None = None, dump_level: str = "eval",
                until: str = "measure") -> list[str]:
    """构造与 assessment runner 等价的单次 CLI 命令（class hint + 显式 stub 回放，离线）。

    `--class` 会跳过 AI；仍显式给 `--provider stub --stub-path tools/assessment/fixtures/
    stub/<class>`，杜绝默认 deepseek/真实网络。stub 路径按单元类别选 P/V/S。
    """
    if unit.cls not in CLASSES:
        raise ValueError(f"unsupported unit class for stub replay: {unit.cls!r}")
    stub_path = STUB_ROOT / unit.cls
    if not stub_path.is_dir():
        raise FileNotFoundError(f"stub fixture dir missing: {stub_path}")
    executable = Path(exe) if exe else default_exe()
    effective_dump = _resolve_dump_level(executable, dump_level)
    command = [
        str(executable), "run",
        "--input", *[str(path) for path in images],
        "--out", str(out_dir),
        "--song", unit.unit_id,
        "--until", until,
        "--class", unit.cls,
        "--provider", "stub",
        "--stub-path", str(stub_path),
        "--dump", "--json",
        "--dump-level", effective_dump,
        "--no-review",
    ]
    if unit.stitch_domain:
        command += ["--stitch-domain", unit.stitch_domain]
    if unit.rows:
        command += ["--rows", ",".join(unit.rows)]
    return command


def display_command(command: list[str]) -> list[str]:
    """命令中的 ROOT 绝对路径转相对路径，便于写入证据文档。"""
    out: list[str] = []
    for part in command:
        text = str(part)
        try:
            path = Path(text)
            if path.is_absolute() and ROOT.resolve() in path.resolve().parents:
                out.append(path.resolve().relative_to(ROOT.resolve()).as_posix())
                continue
        except (OSError, ValueError):
            pass
        out.append(text)
    return out


def run_cli_measure(unit: UnitInfo, images: list[Path], out_dir: Path,
                    *, exe: Path | str | None = None, timeout: int = 300,
                    dump_level: str = "eval", allowed_root: Path | str = DEFAULT_OUT_ROOT,
                    until: str = "measure") -> dict[str, Any]:
    """运行一次 CLI 到 measure（不写 .gp，不跑真实网络），返回退出码/耗时/事件。"""
    executable = Path(exe) if exe else default_exe()
    out_dir = reset_dir(out_dir, allowed_root)
    command = cli_command(unit, images, out_dir, exe=executable,
                          dump_level=dump_level, until=until)
    started = time.perf_counter()
    timed_out = False
    stdout = ""
    stderr = ""
    exit_code: int | None = None
    try:
        proc = subprocess.run(
            command, cwd=str(ROOT), env=_cli_env(), capture_output=True, text=True,
            encoding="utf-8", errors="replace", timeout=timeout, check=False)
        stdout, stderr, exit_code = proc.stdout or "", proc.stderr or "", proc.returncode
    except subprocess.TimeoutExpired as exc:
        timed_out = True
        stdout = exc.stdout.decode("utf-8", "replace") if isinstance(exc.stdout, bytes) else (exc.stdout or "")
        stderr = exc.stderr.decode("utf-8", "replace") if isinstance(exc.stderr, bytes) else (exc.stderr or "")
    duration_ms = int(round((time.perf_counter() - started) * 1000))
    events = parse_events(stdout)
    finish = next((event for event in reversed(events) if event.get("event") == "run.finished"), None)
    stdout_path = out_dir / "stdout.jsonl"
    stderr_path = out_dir / "stderr.txt"
    stdout_path.write_text(stdout, encoding="utf-8")
    stderr_path.write_text(stderr, encoding="utf-8")
    return {
        "command": display_command(command),
        "exit_code": exit_code,
        "duration_ms": duration_ms,
        "timed_out": timed_out,
        "events_end": events[-1].get("event") if events else None,
        "stdout_path": display_path(stdout_path),
        "stderr_path": display_path(stderr_path),
        "events": events,
        "finish_event": finish.get("data") if isinstance(finish, dict) else None,
        "stderr_tail": stderr.strip().splitlines()[-8:],
    }


def _short_metric(metric: Any) -> Any:
    if not isinstance(metric, dict):
        return metric
    result: dict[str, Any] = {"status": metric.get("status")}
    if "gate" in metric:
        result["gate"] = bool(metric.get("gate"))
    for key in ("value", "actual", "expected", "observed"):
        if key in metric:
            result[key] = metric[key]
    return result


def _numeric(value: Any) -> float | int | None:
    if isinstance(value, bool) or value is None:
        return None
    if isinstance(value, (int, float)):
        return value
    return None


def metric_measured(metric: Any) -> float | int | None:
    """被测值：优先 value，否则 actual（fabrication 等计数门只有 actual）。"""
    if not isinstance(metric, dict):
        return None
    value = _numeric(metric.get("value"))
    if value is not None:
        return value
    return _numeric(metric.get("actual"))


def compute_tab_counts(expected: dict[str, Any], dump: Any) -> dict[str, Any]:
    """按 evaluate_measure 同口径（expected 范围 ∩ 非冲突格）计算 TP/FP/FN 与 P/R/F1。"""
    expected_cells = expected_tab_cells(expected)
    actual_cells = actual_tab_cells(dump)
    excluded = {int(cell) for cell in
                ((expected.get("truth_conflicts") or {}).get("cells") or [])}
    expected_keys: Counter = Counter()
    actual_keys: Counter = Counter()
    for cell_index, cell in expected_cells.items():
        if cell_index in excluded:
            continue
        for string, fret in cell["new_notes"]:
            expected_keys[(cell_index, string, fret)] += 1
    for cell_index, cell in actual_cells.items():
        if cell_index not in expected_cells or cell_index in excluded:
            continue
        for string, fret in cell["new_notes"]:
            actual_keys[(cell_index, string, fret)] += 1
    tp = sum((expected_keys & actual_keys).values())
    fp = sum((actual_keys - expected_keys).values())
    fn = sum((expected_keys - actual_keys).values())
    precision = (tp / (tp + fp)) if (tp + fp) else None
    recall = (tp / (tp + fn)) if (tp + fn) else None
    f1 = (2 * precision * recall / (precision + recall)
          if precision is not None and recall is not None and precision + recall > 0 else None)
    return {
        "tp": tp, "fp": fp, "fn": fn,
        "precision": precision, "recall": recall, "f1": f1,
        "actual_new": sum(actual_keys.values()),
        "expected_new": sum(expected_keys.values()),
    }


def _staff_summary(evaluation: dict[str, Any]) -> dict[str, Any]:
    metrics = evaluation.get("metrics") or {}
    selected = {}
    for name in ("head_recall", "head_precision_extra", "hollow",
                 "counts_mismatch_bars", "accidentals", "bars"):
        if name in metrics:
            selected[name] = metrics[name]
    head = metrics.get("head_recall") or {}
    extra = metrics.get("head_precision_extra") or {}
    hollow = metrics.get("hollow") or {}
    counts = metrics.get("counts_mismatch_bars") or {}
    accidentals = metrics.get("accidentals") or {}
    return {
        "status": evaluation.get("status"),
        "gated_counts": evaluation.get("gated_counts"),
        "metrics": selected,
        "checks": {
            key: value for key, value in (evaluation.get("checks") or {}).items()
            if key.startswith("staff_")
        },
        "failures": list(evaluation.get("failures") or []),
        "values": {
            "head_matched": head.get("actual"),
            "head_expected": head.get("expected"),
            "head_recall": head.get("value"),
            "head_extra": extra.get("actual"),
            "hollow_matched": hollow.get("actual"),
            "hollow_expected": hollow.get("expected"),
            "counts_mismatch_bars": counts.get("actual"),
            "accidental_failed": accidentals.get("failed"),
        },
    }


def score_run(unit: UnitInfo, out_dir: Path, run: dict[str, Any],
              *, evaluate_staff: bool = True,
              expected: dict[str, Any] | None = None,
              thresholds: dict[str, Any] | None = None) -> dict[str, Any]:
    """只读评分：复用 evaluate_measure / staff.evaluate / audit.json summary。

    deterministic 门需要第二跑，本协议只跑一次：content_status 忽略 deterministic
    （结果里单独给 deterministic: "not_run"），其余 gate 与 assessment 同口径。
    """
    out_dir = Path(out_dir)
    dump_dir = out_dir / "dump"
    events = run.get("events") or []
    exit_code = run.get("exit_code")
    result: dict[str, Any] = {
        "cli_ok": exit_code == 0 and not run.get("timed_out"),
        "exit_code": exit_code,
        "timed_out": bool(run.get("timed_out")),
        "events_end": events[-1].get("event") if events else None,
        "stderr_tail": list(run.get("stderr_tail") or []),
        "dump": {
            "measure": (dump_dir / "measure" / "measure.json").is_file(),
            "audit": (dump_dir / "measure" / "audit.json").is_file(),
            "rests": (dump_dir / "measure" / "rests.json").is_file(),
            "staff": (dump_dir / "staff" / "staff.json").is_file(),
            "skeleton": (dump_dir / "skeleton" / "skeleton.json").is_file(),
            "purify_report": (dump_dir / "purify" / "report.json").is_file(),
        },
        "measure": None,
        "staff": None,
        "audit": None,
        "skeleton": None,
        "errors": [],
    }

    skeleton_dump = None
    try:
        skeleton_dump = skeleton_mod.load_dump(dump_dir / "skeleton")
    except Exception as exc:  # noqa: BLE001 - 记录到结果，不中断协议
        result["errors"].append(f"skeleton load: {type(exc).__name__}: {exc}")
    if skeleton_dump is not None:
        result["skeleton"] = {
            "systems": len(skeleton_dump.systems),
            "measures": len(skeleton_dump.measures),
            "pages": len({int(system.get("page", 0) or 0) for system in skeleton_dump.systems}),
            "warnings": len(skeleton_dump.warnings),
        }

    audit_path = dump_dir / "measure" / "audit.json"
    if audit_path.is_file():
        try:
            audit = read_json(audit_path)
            summary = audit.get("summary") or {}
            result["audit"] = {
                "present": True,
                "summary": {
                    key: summary.get(key) for key in (
                        "cells", "explained_coverage", "unexplained_ink_rate",
                        "residual_components_total", "residual_ink_pixels",
                        "symbol_ink_pixels", "warning_total")
                },
            }
        except Exception as exc:  # noqa: BLE001
            result["errors"].append(f"audit read: {type(exc).__name__}: {exc}")

    if unit.has_measure_expected:
        if expected is None:
            expected = measure_expected_loader.load_measure_expected(unit.path)
        try:
            dump = measure_mod.load_measure_dump(dump_dir / "measure")
        except Exception as exc:  # noqa: BLE001
            dump = None
            result["errors"].append(f"measure dump: {type(exc).__name__}: {exc}")
        if dump is None:
            result["measure"] = {"available": False, "reason": "measure dump 缺失/不可解析"}
        else:
            try:
                thresholds = thresholds or load_measure_thresholds(ASSESSMENT)
                evaluation = measure_mod.evaluate_measure(
                    expected, dump=dump, skeleton_dump=skeleton_dump,
                    second_dump_dir=None, deterministic_enabled=False,
                    exit_code=int(exit_code or 0), events=events,
                    thresholds=thresholds)
                metrics = {name: _short_metric(value)
                           for name, value in (evaluation.get("metrics") or {}).items()}
                gate_failures = [name for name, metric in (evaluation.get("metrics") or {}).items()
                                 if metric.get("gate") and metric.get("status") == "fail"]
                gate_pending = [name for name, metric in (evaluation.get("metrics") or {}).items()
                                if metric.get("gate") and metric.get("status") == "pending"
                                and name != "deterministic"]
                content_status = ("fail" if gate_failures else
                                  "pending" if gate_pending else "pass")
                tab = compute_tab_counts(expected, dump)
                measured = {name: metric_measured(metric)
                            for name, metric in (evaluation.get("metrics") or {}).items()}
                self_check = {
                    "tab_f1_matches_evaluation": (
                        metrics.get("tab_note_f1", {}).get("value") is not None
                        and tab["f1"] is not None
                        and abs(round(tab["f1"], 4) - float(metrics["tab_note_f1"]["value"])) < 1e-9),
                    "tab_actual_matches_evaluation": (
                        metrics.get("tab_note_f1", {}).get("actual") == tab["actual_new"]),
                    "tab_expected_matches_evaluation": (
                        metrics.get("tab_note_f1", {}).get("expected") == tab["expected_new"]),
                }
                result["measure"] = {
                    "available": True,
                    "status": evaluation.get("status"),
                    "content_status": content_status,
                    "schema": evaluation.get("schema"),
                    "gate_failures": gate_failures,
                    "gate_pending": gate_pending,
                    "failures": list(evaluation.get("failures") or []),
                    "pending": list(evaluation.get("pending") or []),
                    "metrics": metrics,
                    "measured": measured,
                    "tab": tab,
                    "self_check": self_check,
                    "rest_ablation": evaluation.get("rest_ablation"),
                    "out_of_scope": evaluation.get("out_of_scope"),
                    "actual_notes": evaluation.get("actual_notes"),
                    "expected_notes": evaluation.get("expected_notes"),
                    "abstained": evaluation.get("abstained"),
                    "deterministic": "not_run_single_pass",
                }
            except Exception as exc:  # noqa: BLE001
                result["errors"].append(f"measure evaluate: {type(exc).__name__}: {exc}")
                result["measure"] = {"available": False,
                                     "reason": f"evaluate_measure error: {type(exc).__name__}: {exc}"}
    else:
        result["measure"] = {"available": False,
                             "reason": "no expected/measure.json (staff truth only)"}

    staff_path = dump_dir / "staff" / "staff.json"
    if evaluate_staff and unit.has_staff_truth and staff_path.is_file() and skeleton_dump is not None:
        try:
            staff_dump = read_json(staff_path)
            truth = staff_mod.load_truth(unit.path, unit.manifest)
            meta = unit.staff_truth_meta
            accidentals = meta.get("accidental_bars") or []
            accidental_range = ((int(accidentals[0]), int(accidentals[1]))
                                if isinstance(accidentals, list) and len(accidentals) >= 2 else None)
            evaluation = staff_mod.evaluate(
                truth, staff_dump, skeleton_dump, accidental_range,
                bool(meta.get("counts_gated", True)), expected)
            result["staff"] = _staff_summary(evaluation)
        except Exception as exc:  # noqa: BLE001
            result["errors"].append(f"staff evaluate: {type(exc).__name__}: {exc}")
            result["staff"] = {"status": "error", "error": f"{type(exc).__name__}: {exc}"}
    elif unit.has_staff_truth and not evaluate_staff:
        result["staff"] = {"status": "skipped", "reason": "geometry-changing perturbation; "
                           "pixel-coordinate staff truth not comparable"}

    return result


def harness_rows(unit: UnitInfo, dump_dir: Path) -> list[dict[str, Any]]:
    """在单个 dump 上复用 harness 的 audit/stitch 评分（真值存在时才产出 row）。"""
    from aiaomr_assess.harness.harness_report import run_harness

    data = run_harness(
        Path(dump_dir).parent, [unit.unit_id],
        dump_overrides={unit.unit_id: Path(dump_dir)})
    return list(data.get("units") or [])


def crash_list(records: list[dict[str, Any]]) -> list[dict[str, Any]]:
    """CLI 退出非 0 / 超时 / 缺 measure 或 skeleton dump 的记录（单页崩溃按单元条件记录）。"""
    crashes: list[dict[str, Any]] = []
    for record in records:
        scores = record.get("scores") or {}
        run = record.get("run") or record
        reasons: list[str] = []
        if run.get("timed_out"):
            reasons.append("timeout")
        exit_code = run.get("exit_code")
        if exit_code not in (0, None):
            reasons.append(f"exit_code={exit_code}")
        dump = scores.get("dump") or {}
        if not dump.get("skeleton"):
            reasons.append("missing skeleton.json")
        if record.get("expects_measure") and not dump.get("measure"):
            reasons.append("missing measure.json")
        if reasons:
            crashes.append({
                "unit": record.get("unit"),
                "condition": record.get("condition"),
                "reasons": reasons,
                "exit_code": exit_code,
                "stderr_tail": scores.get("stderr_tail") or [],
            })
    return crashes


def stitch_truth_status(unit: UnitInfo) -> dict[str, Any]:
    """stitch truth 与当前 manifest 拼接模式是否可比（A1 后 da_shi 改为 ordered_sequence）。"""
    if not unit.stitch_truth_path.is_file():
        return {"present": False, "comparable": False,
                "reason": "stitch_truth.json 缺失"}
    truth = read_json(unit.stitch_truth_path)
    truth_domain = truth.get("domain")
    manifest_mode = unit.stitch_domain
    comparable = not (truth_domain == "V_row" and manifest_mode != "video_row")
    reason = None
    if not comparable:
        reason = ("truth 标注为 video_row（旧行模式）；当前 manifest 显式 "
                  f"stitch_domain={manifest_mode!r}（A1 后按页序拼接），"
                  "row_* observation 语义不再匹配；该行只作原始记录，不作准确率")
    return {
        "present": True,
        "truth_domain": truth_domain,
        "truth_expected_unique_rows": truth.get("expected_unique_rows"),
        "truth_sha256": sha256_file(unit.stitch_truth_path),
        "manifest_stitch_domain": manifest_mode,
        "comparable": comparable,
        "reason": reason,
    }


def audit_truth_status(unit: UnitInfo) -> dict[str, Any]:
    """audit truth 当前只加载/记 skipped（P2-8 起 candidate pipeline 删除）。"""
    if not unit.audit_truth_path.is_file():
        return {"present": False, "scorable": False,
                "reason": "audit_truth.json 缺失"}
    truth = read_json(unit.audit_truth_path)
    return {
        "present": True,
        "scorable": False,
        "reason": "audit_candidates_removed（P2-8 删除 candidate pipeline；harness 记 skipped）",
        "truth_sha256": sha256_file(unit.audit_truth_path),
        "annotations": len(truth.get("annotations") or []),
        "audit_missed": len(truth.get("audit_missed") or []),
        "sampled_cells": len(truth.get("sampled_cells") or []),
    }


def gate_passes(value: float | int | None, threshold: float | int, direction: str,
                *, multiplier: float = 1.0) -> bool | None:
    """按门槛方向判断：ge = 下限（value >= threshold），le = 上限（value <= threshold）。"""
    if value is None:
        return None
    if direction == "ge":
        return float(value) >= float(threshold) * multiplier
    if direction == "le":
        return float(value) <= float(threshold) * multiplier
    raise ValueError(f"unknown gate direction: {direction}")


__all__ = [
    "ARCHIVE_DIR", "ASSESSMENT", "CLASSES", "DEFAULT_DEV_UNITS",
    "DEFAULT_HOLDOUT_PERTURB_UNITS", "DEFAULT_HOLDOUT_UNITS", "DEFAULT_MEASURE_UNITS",
    "DEFAULT_OUT_ROOT", "DEFAULT_RESULT_DIR", "DEFAULT_STAFF_PHOTOMETRIC_UNITS",
    "HOLDOUT_UNITS", "PROTOCOL_SCHEMA_VERSION", "PYTHON_DIR", "ROOT", "SEED", "UnitInfo",
    "cli_command",
    "compute_tab_counts", "crash_list", "display_command", "display_path", "ensure_under",
    "exe_info", "find_unit", "gate_passes", "git_state", "harness_rows", "input_hashes",
    "library_versions", "load_units", "metric_measured", "reject_archive_output",
    "reset_dir", "resolve_path", "run_cli_measure",
    "score_run", "sha256_file", "sha256_json", "thresholds_info", "utc_now", "write_json",
]
