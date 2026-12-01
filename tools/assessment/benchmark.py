"""assessment 性能基准（tools/assessment/benchmark.py）。

固定命令跑全量 assessment（`python -m aiaomr_assess --until measure`），逐 unit/逐 stage
记录 wall / CPU / 内存与 p50/p95，输出 JSON + Markdown，可对比优化前后两次运行。

用法：
    .venv/Scripts/python.exe tools/assessment/benchmark.py --label baseline \
        --out-dir build/tmp/perf_baseline
    .venv/Scripts/python.exe tools/assessment/benchmark.py --label optimized \
        --out-dir build/tmp/perf_optimized --compare build/tmp/perf_baseline/benchmark.json

约定：
- 生成物只写 `--out-dir`（默认 build/tmp 下，不入库）；
- `--runs N` 可重复跑全量（默认 1；N>1 时 p50/p95 更有意义）；
- 每 unit 的 stage 拆分来自 CLI `run.finished` 事件的 `timings_ms`；
- CPU 为进程树累计 CPU 时间（psutil，100ms 采样；退出子进程的最后采样计入）；
- 内存为进程树 RSS 峰值。
"""
from __future__ import annotations

import argparse
import json
import os
import subprocess
import sys
import tempfile
import time
from datetime import datetime
from pathlib import Path
from typing import Any

import psutil

ROOT = Path(__file__).resolve().parents[2]
DEFAULT_EXE = ROOT / "build" / "ninja" / "src" / "cli" / "aiaomr.exe"
BENCHMARK_SCHEMA_VERSION = 1
SAMPLE_INTERVAL_S = 0.1
STAGES = ("decode", "recognition", "purify", "skeleton", "staff", "measure", "dump")


def _percentile(samples: list[float], fraction: float) -> float | None:
    """nearest-rank percentile（样本少时不会插值出假数据）。"""
    if not samples:
        return None
    ordered = sorted(samples)
    if len(ordered) == 1:
        return ordered[0]
    index = max(0, min(len(ordered) - 1,
                       round(fraction * (len(ordered) - 1))))
    return ordered[index]


def _stats(samples: list[float]) -> dict[str, Any]:
    return {"samples": [round(value, 3) for value in samples],
            "p50": _percentile(samples, 0.50),
            "p95": _percentile(samples, 0.95),
            "min": min(samples) if samples else None,
            "max": max(samples) if samples else None}


def _git_head() -> str:
    try:
        return subprocess.run(["git", "rev-parse", "HEAD"], check=False, cwd=ROOT,
                              capture_output=True, text=True).stdout.strip()
    except OSError:
        return ""


def _exe_info(exe: Path) -> dict[str, Any]:
    import hashlib
    info: dict[str, Any] = {"path": str(exe)}
    if exe.is_file():
        info["sha256"] = hashlib.sha256(exe.read_bytes()).hexdigest()
        info["mtime"] = datetime.fromtimestamp(exe.stat().st_mtime).isoformat(
            timespec="seconds")
    return info


def _command(exe: Path, report_path: Path, review_root: Path) -> list[str]:
    return [sys.executable, "-m", "aiaomr_assess", "--until", "measure",
            "--exe", str(exe), "--report", str(report_path),
            "--review-root", str(review_root)]


def _process_tree(process: psutil.Process) -> list[psutil.Process]:
    try:
        return [process, *process.children(recursive=True)]
    except psutil.Error:
        return [process]


def _run_once(exe: Path, out_dir: Path, run_index: int,
              timeout_s: int, full_path: bool = False) -> dict[str, Any]:
    report_path = out_dir / f"assessment_run{run_index}.json"
    review_root = out_dir / f"review_run{run_index}"
    report_path.parent.mkdir(parents=True, exist_ok=True)
    command = _command(exe, report_path, review_root)
    environment = dict(os.environ)
    environment["PYTHONPATH"] = str(ROOT / "python")
    if full_path:
        environment["AIAOMR_ASSESS_FULL"] = "1"
    started = time.perf_counter()
    cpu_seen: dict[int, float] = {}
    finished_cpu = 0.0
    peak_rss_mb = 0.0
    timed_out = False
    stderr = ""
    stdout = ""
    with tempfile.TemporaryFile() as stdout_file, tempfile.TemporaryFile() as stderr_file:
        process = subprocess.Popen(command, cwd=ROOT, env=environment,
                                   stdout=stdout_file, stderr=stderr_file)
        root_process = psutil.Process(process.pid)
        deadline = time.monotonic() + max(1, timeout_s)
        while process.poll() is None:
            alive: set[int] = set()
            tree_rss = 0
            for item in _process_tree(root_process):
                try:
                    alive.add(item.pid)
                    cpu = sum(item.cpu_times()[:2])
                    cpu_seen[item.pid] = cpu
                    tree_rss += item.memory_info().rss
                except psutil.Error:
                    continue
            peak_rss_mb = max(peak_rss_mb, tree_rss / (1024 * 1024))
            for pid in list(cpu_seen):
                if pid not in alive and pid != root_process.pid:
                    finished_cpu += cpu_seen.pop(pid)
            if time.monotonic() > deadline:
                timed_out = True
                for child in reversed(_process_tree(root_process)):
                    try:
                        child.kill()
                    except psutil.Error:
                        pass
                break
            time.sleep(SAMPLE_INTERVAL_S)
        process.wait()
        stdout_file.seek(0)
        stderr_file.seek(0)
        stdout = stdout_file.read().decode("utf-8", errors="replace")
        stderr = stderr_file.read().decode("utf-8", errors="replace")
    wall_s = time.perf_counter() - started
    cpu_s = finished_cpu + sum(cpu_seen.values())
    report: dict[str, Any] = {}
    if report_path.is_file():
        report = json.loads(report_path.read_text(encoding="utf-8"))
    return {
        "run": run_index,
        "command": command,
        "exit_code": process.returncode,
        "timed_out": timed_out,
        "wall_s": round(wall_s, 3),
        "cpu_s": round(cpu_s, 3),
        "peak_rss_mb": round(peak_rss_mb, 1),
        "stderr_tail": stderr.strip().splitlines()[-12:],
        "report_path": str(report_path),
        "summary": report.get("summary") or {},
        "units": _unit_rows(report),
    }


def _unit_rows(report: dict[str, Any]) -> list[dict[str, Any]]:
    rows: list[dict[str, Any]] = []
    for unit in report.get("units") or []:
        events = unit.get("events") or []
        timings: dict[str, float] = {}
        for event in reversed(events):
            data = event.get("data") or {}
            if isinstance(data.get("timings_ms"), dict):
                timings = {key: float(value)
                           for key, value in data["timings_ms"].items()
                           if isinstance(value, (int, float))}
                break
        second = unit.get("second_run") or {}
        rows.append({
            "unit": unit.get("id"),
            "class": unit.get("class"),
            "mode": unit.get("mode"),
            "status": unit.get("status"),
            "duration_ms": unit.get("duration_ms"),
            "second_run_ms": second.get("duration_ms"),
            "timings_ms": timings,
        })
    return rows


def _aggregate(runs: list[dict[str, Any]]) -> dict[str, Any]:
    unit_names: list[str] = []
    for run in runs:
        for row in run["units"]:
            if row["unit"] not in unit_names:
                unit_names.append(row["unit"])
    per_unit: dict[str, Any] = {}
    for name in unit_names:
        samples_maps = [(row, run) for run in runs for row in run["units"]
                        if row["unit"] == name]
        if not samples_maps:
            continue
        first_row = samples_maps[0][0]
        entry: dict[str, Any] = {
            "class": first_row.get("class"),
            "mode": first_row.get("mode"),
            "status": first_row.get("status"),
            "duration_ms": _stats([float(row["duration_ms"]) for row, _ in samples_maps
                                   if row.get("duration_ms") is not None]),
            "second_run_ms": _stats([float(row["second_run_ms"])
                                     for row, _ in samples_maps
                                     if row.get("second_run_ms") is not None]),
            "stages_ms": {},
        }
        for stage in STAGES:
            values = [float(row["timings_ms"][stage]) for row, _ in samples_maps
                      if stage in (row.get("timings_ms") or {})]
            with_value = _stats(values)
            with_value["share"] = None
            entry["stages_ms"][stage] = with_value
        per_unit[name] = entry
        stages = entry["stages_ms"]
        total = sum((stages[stage]["p50"] or 0.0) for stage in STAGES)
        if total > 0:
            for stage in STAGES:
                if stages[stage]["p50"] is not None:
                    stages[stage]["share"] = round(stages[stage]["p50"] / total, 3)
    stage_pooled: dict[str, Any] = {}
    for stage in STAGES:
        values = [float(row["timings_ms"][stage]) for run in runs
                  for row in run["units"] if stage in (row.get("timings_ms") or {})]
        stage_pooled[stage] = _stats(values)
    wall = [float(run["wall_s"]) for run in runs]
    cpu = [float(run["cpu_s"]) for run in runs]
    peak = [float(run["peak_rss_mb"]) for run in runs]
    unit_sum = [sum(float(row["duration_ms"] or 0.0) for row in run["units"]) / 1000.0
                for run in runs]
    pass_counts = [int((run.get("summary") or {}).get("pass", 0)) for run in runs]
    unit_counts = [int((run.get("summary") or {}).get("units", 0)) for run in runs]
    return {
        "units_total": max(unit_counts) if unit_counts else 0,
        "pass": max(pass_counts) if pass_counts else 0,
        "wall_s": _stats(wall),
        "cpu_s": _stats(cpu),
        "peak_rss_mb": _stats(peak),
        "unit_sum_s": _stats(unit_sum),
        "per_unit": per_unit,
        "stage_pooled_ms": stage_pooled,
    }


def run_benchmark(exe: Path, out_dir: Path, label: str, runs_count: int,
                  timeout_s: int, full_path: bool = False) -> dict[str, Any]:
    runs: list[dict[str, Any]] = []
    for index in range(1, runs_count + 1):
        print(f"[benchmark] {label} run {index}/{runs_count} …", file=sys.stderr)
        run = _run_once(exe, out_dir, index, timeout_s, full_path)
        print(f"[benchmark] run {index} wall={run['wall_s']}s cpu={run['cpu_s']}s "
              f"rss_peak={run['peak_rss_mb']}MB exit={run['exit_code']}",
              file=sys.stderr)
        runs.append(run)
    result = {
        "schema_version": BENCHMARK_SCHEMA_VERSION,
        "label": label,
        "full_path": full_path,
        "created_at": datetime.now().isoformat(timespec="seconds"),
        "git_head": _git_head(),
        "exe": _exe_info(Path(exe)),
        "out_dir": str(out_dir),
        "runs": runs,
        "aggregate": _aggregate(runs),
    }
    return result


def _fmt(value: Any, digits: int = 3) -> str:
    if value is None:
        return "—"
    if isinstance(value, float):
        return f"{value:.{digits}f}"
    return str(value)


def render_markdown(result: dict[str, Any]) -> str:
    aggregate = result.get("aggregate") or {}
    lines = [f"# assessment 性能基准：{result.get('label')}", "",
             f"- 时间：{result.get('created_at')}",
             (f"- 路径：{'full（AIAOMR_ASSESS_FULL=1）' if result.get('full_path') else 'fast（dump/review 分级）'}"),
             f"- git HEAD：`{str(result.get('git_head'))[:12]}`",
             (f"- exe：`{(result.get('exe') or {}).get('path')}` "
              f"sha256={(result.get('exe') or {}).get('sha256', '')[:16]}…"),
             f"- runs：{len(result.get('runs') or [])}",
             (f"- 结果：pass {aggregate.get('pass')}/{aggregate.get('units_total')} units；"
              f"全量 wall p50={_fmt((aggregate.get('wall_s') or {}).get('p50'))}s "
              f"p95={_fmt((aggregate.get('wall_s') or {}).get('p95'))}s；"
              f"CPU p50={_fmt((aggregate.get('cpu_s') or {}).get('p50'))}s；"
              f"峰值 RSS={_fmt((aggregate.get('peak_rss_mb') or {}).get('p50'), 1)}MB"), ""]
    lines.append("## 每 unit 耗时（p50/p95，含 deterministic 第二跑）")
    lines.append("")
    lines.append("| unit | class | mode | duration p50/p95 (s) | 第二跑 p50 (s) | "
                 "dump/review share | 主要 stage（p50, s） |")
    lines.append("|---|---|---|---|---|---|---|")
    for unit, entry in (aggregate.get("per_unit") or {}).items():
        duration = entry.get("duration_ms") or {}
        second = entry.get("second_run_ms") or {}
        stages = entry.get("stages_ms") or {}
        top = sorted(((stage, value.get("p50")) for stage, value in stages.items()
                      if value.get("p50") is not None),
                     key=lambda item: item[1] or 0.0, reverse=True)[:3]
        top_text = ", ".join(f"{stage} {value / 1000.0:.1f}" for stage, value in top)
        dump_share = (stages.get("dump") or {}).get("share")
        lines.append(
            f"| {unit} | {entry.get('class')} | {entry.get('mode')} | "
            f"{_fmt((duration.get('p50') or 0) / 1000.0, 2)}/"
            f"{_fmt((duration.get('p95') or 0) / 1000.0, 2)} | "
            f"{_fmt((second.get('p50') or 0) / 1000.0, 2)} | "
            f"{_fmt(dump_share, 3)} | {top_text} |")
    lines.append("")
    lines.append("## 全量 stage 分布（跨 unit 采样，ms）")
    lines.append("")
    lines.append("| stage | p50 | p95 | min | max |")
    lines.append("|---|---|---|---|---|")
    for stage, stats in (aggregate.get("stage_pooled_ms") or {}).items():
        lines.append(f"| {stage} | {_fmt(stats.get('p50'), 1)} | "
                     f"{_fmt(stats.get('p95'), 1)} | {_fmt(stats.get('min'), 1)} | "
                     f"{_fmt(stats.get('max'), 1)} |")
    lines.append("")
    lines.append("## 每次 run 汇总")
    lines.append("")
    lines.append("| run | exit | wall (s) | cpu (s) | peak RSS (MB) | units | pass |")
    lines.append("|---|---|---|---|---|---|---|")
    for run in result.get("runs") or []:
        summary = run.get("summary") or {}
        lines.append(f"| {run.get('run')} | {run.get('exit_code')} | "
                     f"{_fmt(run.get('wall_s'), 2)} | {_fmt(run.get('cpu_s'), 2)} | "
                     f"{_fmt(run.get('peak_rss_mb'), 1)} | "
                     f"{summary.get('units')} | {summary.get('pass')} |")
    lines.append("")
    lines.append("> stage 口径：CLI `run.finished` 的 `timings_ms`（decode/recognition/"
                 "purify/skeleton/staff/measure/dump）；dump 含 PNG/review 写出，"
                 "因此 dump share 是 review+dump 的合并开销。p50/p95 在 runs=1 时等于该次采样；"
                 "跨 unit 的 stage 分布样本数 = units×runs。")
    return "\n".join(lines) + "\n"


def render_compare(baseline: dict[str, Any], optimized: dict[str, Any]) -> str:
    base_agg = baseline.get("aggregate") or {}
    opt_agg = optimized.get("aggregate") or {}
    base_wall = (base_agg.get("wall_s") or {}).get("p50")
    opt_wall = (opt_agg.get("wall_s") or {}).get("p50")
    delta = None
    if base_wall and opt_wall:
        delta = round((opt_wall - base_wall) / base_wall * 100.0, 1)
    lines = ["# assessment 性能对比（baseline → optimized）", "",
             (f"- baseline：`{baseline.get('label')}` wall p50="
              f"{_fmt(base_wall, 2)}s；pass {base_agg.get('pass')}/"
              f"{base_agg.get('units_total')}"),
             (f"- optimized：`{optimized.get('label')}` wall p50="
              f"{_fmt(opt_wall, 2)}s；pass {opt_agg.get('pass')}/"
              f"{opt_agg.get('units_total')}"),
             f"- 变化：{_fmt(delta, 1)}%", ""]
    lines.append("| unit | baseline p50 (s) | optimized p50 (s) | delta % | "
                 "baseline 第二跑 (s) | optimized 第二跑 (s) |")
    lines.append("|---|---|---|---|---|---|")
    base_units = (base_agg.get("per_unit") or {})
    opt_units = (opt_agg.get("per_unit") or {})
    for unit in sorted(set(base_units) | set(opt_units)):
        base_duration = ((base_units.get(unit) or {}).get("duration_ms") or {}).get("p50")
        opt_duration = ((opt_units.get(unit) or {}).get("duration_ms") or {}).get("p50")
        base_second = ((base_units.get(unit) or {}).get("second_run_ms") or {}).get("p50")
        opt_second = ((opt_units.get(unit) or {}).get("second_run_ms") or {}).get("p50")
        unit_delta = None
        if base_duration and opt_duration:
            unit_delta = round((opt_duration - base_duration) / base_duration * 100.0, 1)
        lines.append(
            f"| {unit} | {_fmt((base_duration or 0) / 1000.0, 2)} | "
            f"{_fmt((opt_duration or 0) / 1000.0, 2)} | {_fmt(unit_delta, 1)} | "
            f"{_fmt((base_second or 0) / 1000.0, 2)} | "
            f"{_fmt((opt_second or 0) / 1000.0, 2)} |")
    lines.append("")
    return "\n".join(lines) + "\n"


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="assessment 性能基准")
    parser.add_argument("--exe", default=str(DEFAULT_EXE))
    parser.add_argument("--label", default="benchmark")
    parser.add_argument("--out-dir", default=str(ROOT / "build" / "tmp" / "perf_benchmark"))
    parser.add_argument("--runs", type=int, default=1)
    parser.add_argument("--timeout", type=int, default=1800)
    parser.add_argument("--full", action="store_true",
                        help="A/B 基线：设 AIAOMR_ASSESS_FULL=1 走 full dump/review（旧行为）")
    parser.add_argument("--compare", default=None,
                        help="与之前的 benchmark.json 对比（输出 compare.md）")
    args = parser.parse_args(argv)
    out_dir = Path(args.out_dir)
    if not out_dir.is_absolute():
        out_dir = ROOT / out_dir
    out_dir.mkdir(parents=True, exist_ok=True)
    result = run_benchmark(Path(args.exe), out_dir, args.label, max(1, args.runs),
                           args.timeout, args.full)
    json_path = out_dir / "benchmark.json"
    md_path = out_dir / "benchmark.md"
    json_path.write_text(json.dumps(result, indent=2, ensure_ascii=False) + "\n",
                         encoding="utf-8")
    md_path.write_text(render_markdown(result), encoding="utf-8")
    print(f"[benchmark] wrote {json_path} / {md_path}", file=sys.stderr)
    if args.compare:
        compare_path = Path(args.compare)
        if not compare_path.is_absolute():
            compare_path = ROOT / compare_path
        baseline = json.loads(compare_path.read_text(encoding="utf-8"))
        compare_md = out_dir / "compare.md"
        compare_md.write_text(render_compare(baseline, result), encoding="utf-8")
        print(f"[benchmark] wrote {compare_md}", file=sys.stderr)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
