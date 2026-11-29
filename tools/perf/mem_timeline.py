#!/usr/bin/env python3
"""内存时间线探针：跑一次 CLI，采样 RSS/峰值工作集，并给 stdout 事件打时间戳。

用途：回答"峰值落在哪个阶段"。`run_perf.py` 只给整次运行的峰值，
本工具额外输出事件时刻与 RSS 轨迹，便于判断峰值出现在 decode/purify 还是 staff/measure。

用法（用 .venv 的 python，才有 psutil）：
    .venv\\Scripts\\python.exe tools/perf/mem_timeline.py \\
        --input assessment/P/old_man_and_sea/images --class P --until measure

产物：默认写到系统临时目录 aiaomr_perf/timeline_<用例>_<时间戳>/timeline.json；
仓库内不落生成物。
"""

from __future__ import annotations

import argparse
import json
import subprocess
import sys
import tempfile
import threading
import time
from pathlib import Path

try:
    import psutil
except ImportError:  # pragma: no cover - 明确提示用什么解释器
    print("需要 psutil：请用 .venv\\Scripts\\python.exe 运行", file=sys.stderr)
    sys.exit(2)

ROOT = Path(__file__).resolve().parents[2]
DEFAULT_BINARY = ROOT / "build" / "ninja" / "src" / "cli" / "aiaomr.exe"

SAMPLING_S = 0.02
EVENT_WINDOW_S = 0.4  # 事件前多久的 RSS 窗口视为"该事件期间"的内存


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--binary", type=Path, default=DEFAULT_BINARY)
    parser.add_argument("--input", type=Path, required=True, help="图片目录")
    parser.add_argument("--class", dest="cls", default="P", choices=["P", "V", "S"])
    parser.add_argument("--until", default="measure")
    parser.add_argument("--out", type=Path, help="CLI 输出目录（默认临时目录）")
    parser.add_argument("--timeline-out", type=Path, help="时间线 JSON 路径")
    return parser.parse_args()


def main() -> int:
    # 重定向到文件时 Python 默认用 locale 编码，会让中文在 UTF-8 阅读器里变乱码。
    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(encoding="utf-8", errors="replace")
    args = parse_args()
    if not args.binary.exists():
        print(f"找不到 CLI: {args.binary}", file=sys.stderr)
        return 1
    if not args.input.is_dir():
        print(f"找不到图片目录: {args.input}", file=sys.stderr)
        return 1

    stamp = time.strftime("%Y%m%d_%H%M%S")
    out_dir = args.out or (
        Path(tempfile.gettempdir()) / "aiaomr_perf" / f"timeline_{args.input.parent.name}_{stamp}"
    )
    out_dir.mkdir(parents=True, exist_ok=True)
    timeline_path = args.timeline_out or (out_dir / "timeline.json")

    cmd = [
        str(args.binary),
        "run",
        "--input",
        str(args.input),
        "--out",
        str(out_dir / "run"),
        "--class",
        args.cls,
        "--until",
        args.until,
        "--json",
    ]

    started = time.perf_counter()
    proc = subprocess.Popen(
        cmd,
        cwd=str(ROOT),
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        text=True,
        encoding="utf-8",
        errors="replace",
    )
    samples: list[tuple[float, float]] = []
    events: list[tuple[float, str]] = []
    peak = {"rss": 0, "wset": 0}
    done = threading.Event()

    def sample() -> None:
        handle = psutil.Process(proc.pid)
        while not done.is_set():
            try:
                info = handle.memory_info()
                now = (time.perf_counter() - started) * 1000.0
                samples.append((now, info.rss / 1048576.0))
                peak["rss"] = max(peak["rss"], info.rss)
                # peak_wset 由系统累计，采样间隔内的高水位也不会漏。
                peak["wset"] = max(peak["wset"], getattr(info, "peak_wset", 0))
            except psutil.Error:
                pass
            time.sleep(SAMPLING_S)

    def read_events() -> None:
        try:
            for line in proc.stdout:  # type: ignore[union-attr]
                now = (time.perf_counter() - started) * 1000.0
                try:
                    events.append((now, json.loads(line).get("event", "?")))
                except json.JSONDecodeError:
                    events.append((now, "nonjson"))
        except ValueError:
            # communicate() 会关闭管道，收尾时报错可忽略。
            pass

    sampler = threading.Thread(target=sample, daemon=True)
    reader = threading.Thread(target=read_events, daemon=True)
    sampler.start()
    reader.start()
    _, stderr = proc.communicate()
    done.set()
    sampler.join()
    reader.join()
    wall_ms = (time.perf_counter() - started) * 1000.0

    print(f"wall={wall_ms:.0f} ms  peak_rss={peak['rss'] / 1048576:.0f} MB  "
          f"peak_wset={peak['wset'] / 1048576:.0f} MB  rc={proc.returncode}")

    print("\n事件（相对启动 ms；rss 为该事件前 RSS 窗口的最大值）:")
    for now, name in events:
        window = [r for t, r in samples if now - EVENT_WINDOW_S * 1000.0 <= t <= now]
        print(f"  {now:8.0f}  {name:20s} rss={max(window) if window else float('nan'):6.0f} MB")

    buckets: dict[int, float] = {}
    for t, r in samples:
        key = int(t // 250) * 250
        buckets[key] = max(buckets.get(key, 0.0), r)
    print("\nRSS 轨迹（每 250 ms 取窗口最大）:")
    for key in sorted(buckets):
        print(f"  {key:8d} ms  {buckets[key]:7.1f} MB")

    timeline_path.write_text(
        json.dumps(
            {
                "binary": str(args.binary),
                "input": str(args.input),
                "until": args.until,
                "wall_ms": round(wall_ms, 1),
                "peak_rss_mb": round(peak["rss"] / 1048576.0, 1),
                "peak_wset_mb": round(peak["wset"] / 1048576.0, 1),
                "samples": [[round(t, 1), round(r, 1)] for t, r in samples],
                "events": [[round(t, 1), name] for t, name in events],
            },
            ensure_ascii=False,
        )
        + "\n",
        encoding="utf-8",
    )
    print(f"\n[mem] JSON: {timeline_path}")
    if proc.returncode != 0:
        print(stderr.strip()[-800:], file=sys.stderr)
        return proc.returncode
    return 0


if __name__ == "__main__":
    sys.exit(main())
