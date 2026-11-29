#!/usr/bin/env python3
"""量化流水线性能：逐阶段墙钟、百分位、内存/CPU、归一化吞吐指标。

只读 CLI 的 `--json` 事件（run.finished.timings_ms 等），不重复实现业务逻辑。
每个用例先跑 1 次 warmup（丢弃），再跑 N 次；报告 median / min / p95 / max / CV。

用法（用 .venv 的 python，才有 psutil）：
    .venv\\Scripts\\python.exe tools/perf/run_perf.py --repeat 7

产物默认写到系统临时目录 aiaomr_perf/perf_<时间戳>.json；仓库内不落生成物。
"""

from __future__ import annotations

import argparse
import json
import statistics
import subprocess
import sys
import tempfile
import time
from pathlib import Path

try:
    import psutil
except ImportError:  # pragma: no cover - 明确提示用什么解释器
    print("需要 psutil：请用 .venv\\Scripts\\python.exe 运行", file=sys.stderr)
    sys.exit(2)

try:
    from PIL import Image
except ImportError:  # pragma: no cover
    Image = None

ROOT = Path(__file__).resolve().parents[2]
DEFAULT_BINARY = ROOT / "build" / "ninja" / "src" / "cli" / "aiaomr.exe"
ASSESSMENT = ROOT / "assessment"
IMAGE_SUFFIXES = {".png", ".jpg", ".jpeg"}

# 用例：目录、class、说明。只用有图的单元；无 truth 的只做 pipeline 计时。
CASES = [
    ("P/night_dancer", "P", "4 页扫描谱"),
    ("P/kletka", "P", "3 页扫描谱"),
    ("P/old_man_and_sea", "P", "1 页大图"),
    ("V/hanabi", "V", "4 帧视频截图"),
    ("V/stay_with_me", "V", "12 帧视频截图"),
    ("V/yuai", "V", "7 帧视频截图"),
]

SAMPLING_MS = 20  # 采样进程 RSS 的间隔


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--binary", type=Path, default=DEFAULT_BINARY)
    parser.add_argument("--repeat", type=int, default=7)
    parser.add_argument("--until", default="measure")
    parser.add_argument("--mode", choices=["plain", "dump", "review"], default="plain")
    parser.add_argument(
        "--target-band", type=int, help="覆盖 [purify] target_tab_band_px"
    )
    parser.add_argument("--cases", nargs="*", help="只跑指定 case（如 P/night_dancer）")
    parser.add_argument("--out", type=Path, help="汇总 JSON 路径")
    parser.add_argument("--out-root", type=Path, help="CLI 输出根目录（默认临时目录）")
    return parser.parse_args()


def image_area_mp(images: Path) -> float:
    if Image is None:
        return 0.0
    total = 0
    for path in sorted(images.iterdir()):
        if path.suffix.lower() in IMAGE_SUFFIXES:
            with Image.open(path) as image:
                total += image.width * image.height
    return total / 1e6


def run_once(
    binary: Path,
    images: Path,
    cls: str,
    args: argparse.Namespace,
    out_root: Path | None,
) -> dict:
    """跑一次 CLI，返回墙钟/时间线/内存/CPU/计数。"""

    def command(tmp: Path) -> list[str]:
        cmd = [
            str(binary),
            "run",
            "--input",
            str(images),
            "--out",
            str(out_root / tmp.name if out_root else tmp / "out"),
            "--class",
            cls,
            "--until",
            args.until,
            "--json",
        ]
        if args.mode == "dump":
            cmd += ["--dump", str(tmp / "dump")]
        elif args.mode == "review":
            cmd += ["--review", "--review-root", str(tmp / "review")]
        if args.target_band is not None:
            config = tmp / "cfg.toml"
            config.write_text(
                f"[purify]\ntarget_tab_band_px = {args.target_band}\n", encoding="utf-8"
            )
            cmd += ["--config", str(config)]
        return cmd

    with tempfile.TemporaryDirectory(prefix="aiaomr_perf_") as tmp_name:
        tmp = Path(tmp_name)
        started = time.perf_counter()
        proc = subprocess.Popen(
            command(tmp),
            cwd=str(ROOT),
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
            encoding="utf-8",
        )
        peak_rss = 0
        peak_wset = 0
        cpu_last = 0.0
        try:
            handle = psutil.Process(proc.pid)
            while proc.poll() is None:
                try:
                    info = handle.memory_info()
                    # rss 是采样瞬间；Windows 的 peak_wset 由系统累计，能拿到真实峰值
                    # （采样间隔内的高水位也不会漏，因为它在进程退出前单调不减）。
                    peak_rss = max(peak_rss, info.rss)
                    peak_wset = max(peak_wset, getattr(info, "peak_wset", 0))
                    times = handle.cpu_times()
                    cpu_last = times.user + times.system
                except psutil.Error:
                    pass
                time.sleep(SAMPLING_MS / 1000.0)
        finally:
            stdout, stderr = proc.communicate()
        wall_ms = (time.perf_counter() - started) * 1000.0

    if proc.returncode != 0:
        raise RuntimeError(f"CLI 失败 ({proc.returncode}): {stderr.strip()[-500:]}")

    finished = None
    skeleton_done = None
    staff_done = None
    recognition = []
    for line in stdout.splitlines():
        try:
            event = json.loads(line)
        except json.JSONDecodeError:
            continue
        name = event.get("event")
        if name == "run.finished":
            finished = event.get("data")
        elif name == "skeleton.done":
            skeleton_done = event.get("data") or {}
        elif name == "staff.done":
            staff_done = event.get("data") or {}
        elif name == "recognition.done":
            recognition.append(event.get("data") or {})
    if finished is None:
        raise RuntimeError("run.finished 缺失；CLI 是否带 --json？")
    if "timings_ms" not in finished:
        raise RuntimeError("run.finished 未带 timings_ms；请用带计时的 CLI 构建")

    return {
        "wall_ms": wall_ms,
        "timings": finished["timings_ms"],
        "cells": finished.get("cells"),
        "notes": finished.get("notes"),
        "columns": finished.get("columns"),
        "rests": finished.get("rests"),
        "abstained": finished.get("abstained"),
        "failures": finished.get("failures"),
        "systems": (skeleton_done or {}).get("systems"),
        "expanded_measures": (skeleton_done or {}).get("expanded_measures"),
        "noteheads": (staff_done or {}).get("noteheads"),
        "stems": (staff_done or {}).get("stems"),
        "band_px": min((r.get("min_tab_band_px", 0) for r in recognition), default=0),
        "peak_rss_mb": peak_rss / (1024 * 1024),
        "peak_wset_mb": peak_wset / (1024 * 1024),
        "cpu_s": cpu_last,
    }


def stats(values: list[float]) -> dict:
    if not values:
        return {}
    ordered = sorted(values)
    rank95 = max(0, min(len(ordered) - 1, round(0.95 * len(ordered)) - 1))
    mean = statistics.fmean(ordered)
    return {
        "median": round(statistics.median(ordered), 1),
        "min": round(ordered[0], 1),
        "p95": round(ordered[rank95], 1),
        "max": round(ordered[-1], 1),
        "cv_pct": round(100.0 * statistics.pstdev(ordered) / mean, 1) if mean else 0.0,
    }


def summarize(
    name: str, cls: str, label: str, runs: list[dict], area_mp: float, pages: int
) -> dict:
    stages = sorted(
        {stage for run in runs for stage in run["timings"] if stage != "total"}
    )
    stage_stats = {
        stage: stats([run["timings"].get(stage, 0.0) for run in runs])
        for stage in stages
    }
    total = stats([run["timings"]["total"] for run in runs])
    wall = stats([run["wall_ms"] for run in runs])
    cells = next((run["cells"] for run in runs if run["cells"]), None)
    systems = next((run["systems"] for run in runs if run["systems"]), None)
    notes = next((run["notes"] for run in runs if run["notes"] is not None), None)
    rss = stats([run["peak_rss_mb"] for run in runs])
    wset = stats([run["peak_wset_mb"] for run in runs])
    cpu = stats([run["cpu_s"] * 1000.0 for run in runs])
    total_median = total["median"]
    share = {
        stage: round(100.0 * stat["median"] / total_median, 1) if total_median else 0.0
        for stage, stat in stage_stats.items()
    }

    def per(unit: float | None) -> float | None:
        if not unit:
            return None
        return round(total_median / unit, 1)

    notes_s = (
        round(1000.0 * notes / total_median, 1) if notes and total_median else None
    )
    derived = {
        "pages": pages,
        "ms_per_page": per(pages),
        "ms_per_system": per(systems),
        "ms_per_cell": per(cells),
        "ms_per_note": per(notes),
        "notes_per_s": notes_s,
        "input_mp": round(area_mp, 2),
        "ms_per_mp": per(area_mp) if area_mp else None,
        "mp_per_s": round(area_mp / (total_median / 1000.0), 2)
        if area_mp and total_median
        else None,
        "startup_ms": round(wall["median"] - total_median, 1),
        "peak_rss_mb": rss.get("median"),
        "peak_wset_mb": wset.get("median"),
        "cpu_util_pct": round(100.0 * cpu.get("median", 0.0) / wall["median"], 1)
        if wall.get("median")
        else None,
    }
    return {
        "case": name,
        "class": cls,
        "label": label,
        "systems": systems,
        "cells": cells,
        "notes": notes,
        "rests": next((run["rests"] for run in runs if run["rests"] is not None), None),
        "columns": next(
            (run["columns"] for run in runs if run["columns"] is not None), None
        ),
        "noteheads": next((run["noteheads"] for run in runs if run["noteheads"]), None),
        "stems": next((run["stems"] for run in runs if run["stems"]), None),
        "band_px": next((run["band_px"] for run in runs if run["band_px"]), None),
        "total_ms": total,
        "wall_ms": wall,
        "stage_ms": stage_stats,
        "stage_share_pct": share,
        "derived": derived,
    }


def markdown(results: list[dict], args: argparse.Namespace) -> str:
    stages = ["decode", "recognition", "purify", "skeleton", "staff", "measure", "dump"]
    title = (
        f"# 性能摘要（repeat={args.repeat}, until={args.until}, mode={args.mode}, "
        f"target_band={args.target_band}）"
    )
    lines = [title, ""]
    stages_header = " | ".join(f"{stage} ms" for stage in stages)
    header = f"| case | 页 | 系统 | 格 | 音符 | 总 ms | {stages_header} | wall ms |"
    lines += [header, "|" + "---|" * (6 + len(stages) + 1)]
    for item in results:
        values = [
            str(item["stage_ms"].get(stage, {}).get("median", "-")) for stage in stages
        ]
        lines.append(
            f"| {item['case']} | {item['derived']['pages']} | {item['systems'] or '-'} | "
            f"{item['cells'] or '-'} | {item['notes'] or '-'} | "
            f"{item['total_ms']['median']} | "
            + " | ".join(values)
            + f" | {item['wall_ms']['median']} |"
        )

    derived_header = (
        "| case | 占比 decode/purify/skel/staff/measure | 页/格/音符 ms | "
        "ms/MP | MP/s | 峰值 RSS MB | 峰值 WS MB | CPU 利用率 |"
    )
    lines += ["", derived_header, "|---|---|---|---|---|---|---|---|"]
    for item in results:
        share = item["stage_share_pct"]
        d = item["derived"]
        lines.append(
            f"| {item['case']} | "
            f"{share.get('decode', 0)}/{share.get('purify', 0)}/"
            f"{share.get('skeleton', 0)}/{share.get('staff', 0)}/"
            f"{share.get('measure', 0)} | "
            f"{d['ms_per_page']}/{d['ms_per_cell']}/{d['ms_per_note']} | "
            f"{d['ms_per_mp']} | {d['mp_per_s']} | {d['peak_rss_mb']} | "
            f"{d['peak_wset_mb']} | "
            f"{d['cpu_util_pct']}% |"
        )
    return "\n".join(lines) + "\n"


def main() -> int:
    args = parse_args()
    if not args.binary.exists():
        print(f"找不到 CLI: {args.binary}", file=sys.stderr)
        return 1

    results = []
    for name, cls, label in CASES:
        if args.cases and name not in args.cases:
            continue
        images = ASSESSMENT / name / "images"
        if not images.is_dir():
            print(f"跳过 {name}：{images} 不存在", file=sys.stderr)
            continue
        print(f"[perf] {name} ({label}) ...", file=sys.stderr, flush=True)
        pages = sum(
            1 for path in images.iterdir() if path.suffix.lower() in IMAGE_SUFFIXES
        )
        area = image_area_mp(images)
        run_once(args.binary, images, cls, args, args.out_root)  # warmup
        runs = [
            run_once(args.binary, images, cls, args, args.out_root)
            for _ in range(args.repeat)
        ]
        results.append(summarize(name, cls, label, runs, area, pages))

    table = markdown(results, args)
    print(table)

    payload = {
        "binary": str(args.binary),
        "repeat": args.repeat,
        "until": args.until,
        "mode": args.mode,
        "target_band": args.target_band,
        "cases": results,
    }
    out = args.out or (
        Path(tempfile.gettempdir())
        / "aiaomr_perf"
        / f"perf_{time.strftime('%Y%m%d_%H%M%S')}_{args.mode}.json"
    )
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_text(
        json.dumps(payload, ensure_ascii=False, indent=2) + "\n", encoding="utf-8"
    )
    print(f"[perf] JSON: {out}", file=sys.stderr)
    return 0


if __name__ == "__main__":
    sys.exit(main())
