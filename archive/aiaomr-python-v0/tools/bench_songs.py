"""四首语料的端到端基准：墙钟 + 分阶段耗时 + 准确率（eval 四指标）+ 独立审计。

用法：
    .venv/Scripts/python.exe tools/bench_songs.py                 # 全部跑一遍
    .venv/Scripts/python.exe tools/bench_songs.py --only night-dancer
    .venv/Scripts/python.exe tools/bench_songs.py --score-only    # 不重跑，只重新打分

离线约定：`--provider stub`，模型读数从历史真实调用回放（`replay` 目录的 *.resp.json），
不需要 API key、不发网络。真值：`corpus/truth/*.gp5`（六兆年用外部 .gp 现导 JSON 缓存）。

打分口径：流水线子进程故意不带 `ALPHATAB_PATH`，审计门降级跳过，保证 `ir.json` 一定落盘；
真实审计由本工具用 node（`alpha_env()`）单独跑并在表里单列。生产模式下审计不过会以
`E_AUDIT`（退出码 2）阻断，本工具只测量、不放宽产品行为。

环境变量：`AIAOMR_BENCH_ROOT` 覆盖外部语料根目录（默认 E:/Bass Guitar/AIAOMR）；
`ALPHATAB_PATH` 指向 alphaTab.core.mjs（默认 tools/alphatab/dist/alphaTab.core.mjs）。
"""

from __future__ import annotations

import argparse
import json
import os
import shutil
import subprocess
import sys
import time
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
BENCH_ROOT = Path(os.environ.get("AIAOMR_BENCH_ROOT", r"E:\Bass Guitar\AIAOMR"))
OUT_ROOT_DEFAULT = REPO / "out" / "bench"

#: 四首语料：input/replay 相对仓库根；`ext:` 前缀相对 BENCH_ROOT；truth 为 gp/gp5 路径。
SONGS = [
    {
        "key": "night-dancer",
        "title": "NIGHT DANCER",
        "input": "out/p1/NIGHT DANCER/input",
        "class": 3,
        "replay": ["out/tmp/nd-geo4/calls"],
        "truth": "corpus/truth/NIGHT DANCER.gp5",
    },
    {
        "key": "kletka",
        "title": "Клетка",
        "input": "out/p1/Клетка/input",
        "class": 3,
        "replay": ["out/tmp/xsong2/Клетка/calls"],
        "truth": "corpus/truth/Клетка.gp5",
    },
    {
        "key": "rokunen",
        "title": "六兆年",
        "input": "ext:六兆年と一夜物語",
        "class": 3,
        "replay": ["out/tmp/lz-base/calls", "out/tmp/xsong4/六兆年/calls"],
        "truth": "ext:六兆年と一夜物語/[BASS TAB]Roselia - 六兆年と一夜物語.gp",
    },
    {
        "key": "old-man",
        "title": "老人与海",
        "input": "out/p1/老人与海/input/1.png",
        "class": 3,
        "replay": ["out/tmp/xsong2/老人与海/calls"],
        "truth": "corpus/truth/老人与海.gp5",
    },
]


def resolve(raw: str) -> Path:
    """`ext:` 开头的路径相对外部语料根，其余相对仓库根。"""
    if raw.startswith("ext:"):
        return BENCH_ROOT / raw[4:]
    return REPO / raw


def alpha_env() -> dict[str, str]:
    env = dict(os.environ)
    if "ALPHATAB_PATH" not in env:
        local = REPO / "tools" / "alphatab" / "dist" / "alphaTab.core.mjs"
        if local.exists():
            env["ALPHATAB_PATH"] = str(local)
    return env


def node_json(script: str, *args: str) -> dict | None:
    """跑一个 node 工具并解析 stdout JSON；node/alphaTab 不可用时返回 None。"""
    if shutil.which("node") is None:
        return None
    try:
        done = subprocess.run(
            ["node", str(REPO / "tools" / script), *args],
            cwd=REPO, env=alpha_env(), capture_output=True, text=True,
            encoding="utf-8", errors="replace", timeout=300,
        )
    except (OSError, subprocess.TimeoutExpired):
        return None
    try:
        return json.loads(done.stdout)
    except json.JSONDecodeError:
        return None


def truth_json(song: dict, cache_dir: Path) -> Path | None:
    """真值 JSON：gp5/gp → alphaTab dump；找不到源文件或 alphaTab 时返回 None。"""
    source = resolve(song["truth"])
    if not source.exists():
        return None
    cache = cache_dir / f"{song['key']}.json"
    if cache.exists():
        return cache
    dumped = node_json("dump.mjs", str(source))
    if not dumped or not dumped.get("available", False):
        return None
    cache.parent.mkdir(parents=True, exist_ok=True)
    cache.write_text(json.dumps(dumped, ensure_ascii=False), encoding="utf-8")
    return cache


def seed_replay(song: dict, out_dir: Path) -> int:
    """把历史真实调用的 *.resp.json 拷进本次 out/calls，供 stub 回放。"""
    calls = out_dir / "calls"
    copied = 0
    for raw in song["replay"] or []:
        replay = resolve(raw)
        if not replay.is_dir():
            continue
        calls.mkdir(parents=True, exist_ok=True)
        for path in replay.glob("*.resp.json"):
            shutil.copy2(path, calls / path.name)
            copied += 1
    return copied


def run_song(song: dict, out_root: Path, timeout: int = 900) -> dict:
    """跑一首歌的完整流水线（离线 replay），返回计时与产物信息。"""
    row: dict = {"key": song["key"], "title": song["title"]}
    input_path = resolve(song["input"])
    if not input_path.exists():
        row["skipped"] = f"输入不存在：{input_path}"
        return row
    out_dir = out_root / song["key"]
    if out_dir.exists():
        shutil.rmtree(out_dir)
    out_dir.mkdir(parents=True, exist_ok=True)
    row["replayCalls"] = seed_replay(song, out_dir)
    cmd = [
        sys.executable, "-m", "aiaomr", "run",
        "--input", str(input_path), "--class", str(song["class"]),
        "--provider", "stub", "--out", str(out_dir), "--song", song["title"],
    ]
    # 跑流水线时故意不给 ALPHATAB_PATH：alphaTab 不可用 → 审计门降级跳过，
    # 这样即使真实审计有错也仍会写出 ir.json/metrics.json，才能给四指标打分；
    # 真实审计由 collect() 用 alpha_env() 单独跑（见 _audit）。
    run_env = dict(os.environ)
    run_env.pop("ALPHATAB_PATH", None)
    started = time.perf_counter()
    done = subprocess.run(
        cmd, cwd=REPO, env=run_env, capture_output=True, text=True,
        encoding="utf-8", errors="replace", timeout=timeout,
    )
    row["wallS"] = round(time.perf_counter() - started, 2)
    row["exitCode"] = done.returncode
    (out_dir / "bench.stdout.ndjson").write_text(done.stdout, encoding="utf-8")
    (out_dir / "bench.stderr.log").write_text(done.stderr, encoding="utf-8")
    return collect(song, out_dir, row)


def collect(song: dict, out_dir: Path, row: dict | None = None) -> dict:
    """从一次运行的产物里取耗时/规模/准确率/审计；缺文件就记 skipped。"""
    row = dict(row or {"key": song["key"], "title": song["title"]})
    metrics_path = out_dir / "metrics.json"
    if metrics_path.exists():
        metrics = json.loads(metrics_path.read_text(encoding="utf-8"))
        row["stagesMs"] = metrics.get("stagesMs", {})
        row["measures"] = metrics.get("measures")
        row["calls"] = metrics.get("calls")
        row["alarms"] = metrics.get("alarms")
    row["mode"] = _read_mode(out_dir / "events.ndjson")
    row.setdefault("wallS", _wall_seconds(out_dir / "events.ndjson"))
    row.setdefault("exitCode", _exit_code(out_dir / "events.ndjson"))
    row["replayMisses"] = _count_replay_misses(out_dir / "events.ndjson")
    row["readCalls"] = _read_call_stats(out_dir / "events.ndjson")
    gp5 = sorted(out_dir.glob("*.gp5"))
    if gp5:
        row["gp5"] = str(gp5[0].relative_to(REPO)) if gp5[0].is_relative_to(REPO) else str(gp5[0])
        row["gp5Bytes"] = gp5[0].stat().st_size
        row["audit"] = _audit(gp5[0])
    row["_outDir"] = str(out_dir)
    truth = truth_json(song, out_dir.parent / "truth")
    ir_path = out_dir / "ir.json"
    if truth is None:
        row["accuracy"] = {"available": False, "reason": "真值/alphaTab 不可用"}
    elif not ir_path.exists():
        row["accuracy"] = {"available": False, "reason": "没有 ir.json（运行未到 assemble）"}
    else:
        row["accuracy"] = _accuracy(ir_path, truth)
    return row


def _read_mode(events: Path) -> str | None:
    if not events.exists():
        return None
    for line in events.read_text(encoding="utf-8").splitlines():
        try:
            event = json.loads(line)
        except json.JSONDecodeError:
            continue
        if event.get("event") == "read.done":
            return event.get("data", {}).get("mode")
    return None


def _count_replay_misses(events: Path) -> int:
    if not events.exists():
        return 0
    return events.read_text(encoding="utf-8").count("回放文件不存在")


def _run_bounds(events: Path) -> tuple[str | None, str | None, int | None]:
    """从事件流取 run.started/run.finished 的时间戳与退出码（score-only 时没有 metrics.json）。"""
    started = finished = None
    exit_code = None
    if not events.exists():
        return started, finished, exit_code
    for line in events.read_text(encoding="utf-8").splitlines():
        try:
            event = json.loads(line)
        except json.JSONDecodeError:
            continue
        if event.get("event") == "run.started":
            started = event.get("ts")
        elif event.get("event") == "run.finished":
            finished = event.get("ts")
            exit_code = event.get("data", {}).get("exitCode")
    return started, finished, exit_code


def _wall_seconds(events: Path) -> float | None:
    from datetime import datetime

    started, finished, _ = _run_bounds(events)
    if not started or not finished:
        return None
    begin = datetime.fromisoformat(started.replace("Z", "+00:00"))
    end = datetime.fromisoformat(finished.replace("Z", "+00:00"))
    return round((end - begin).total_seconds(), 2)


def _exit_code(events: Path) -> int | None:
    return _run_bounds(events)[2]


def _read_call_stats(events: Path) -> dict[str, int]:
    """读调用统计：ok=采纳，schema=响应被校验拒收，http=回放缺文件/请求失败。"""
    stats = {"ok": 0, "schema": 0, "http": 0}
    if not events.exists():
        return stats
    for line in events.read_text(encoding="utf-8").splitlines():
        try:
            event = json.loads(line)
        except json.JSONDecodeError:
            continue
        if event.get("event") != "read.call.finished":
            continue
        code = event.get("data", {}).get("errorCode")
        if code is None:
            stats["ok"] += 1
        elif code == "E_VLM_SCHEMA":
            stats["schema"] += 1
        else:
            stats["http"] += 1
    return stats


def _audit(gp5: Path) -> dict:
    dumped = node_json("audit.mjs", str(gp5))
    if dumped is None or not dumped.get("available", False):
        return {"available": False}
    return {
        "available": True,
        "pitchMismatch": dumped.get("pitchMismatch"),
        "barErrors": dumped.get("barErrors"),
    }


def _accuracy(ir_path: Path, truth_path: Path) -> dict:
    from aiaomr.eval.score import EvalError, load_truth, measure
    from aiaomr.kernel.ir import IR

    try:
        truth = load_truth(truth_path)
    except EvalError as exc:
        return {"available": False, "reason": f"真值校验失败：{exc}"}
    ir = IR.model_validate_json(ir_path.read_text(encoding="utf-8"))
    metrics = measure(ir, truth)
    return {
        "available": True,
        "truthMeasures": len(truth.get("measures", [])),
        "irMeasures": len(ir.measures),
        "metrics": {
            name: {"value": round(metric.value, 4), "matched": metric.matched, "total": metric.total}
            for name, metric in metrics.items()
        },
    }


def summary_markdown(rows: list[dict]) -> str:
    lines = [
        "| 曲目 | 小节 | mode | calls | 读调用(收/拒/缺) | 墙钟 s | locate/read/verify s | alignment | string_fret | pitch_exact | bars_add_up | audit |",
        "|---|---|---|---|---|---|---|---|---|---|---|---|",
    ]
    for row in rows:
        if row.get("skipped"):
            lines.append(f"| {row['title']} | — | — | — | — | — | skip：{row['skipped']} | | | | |")
            continue
        stages = row.get("stagesMs") or {}
        stage_s = "/".join(
            f"{stages.get(key, 0) / 1000:.2f}" for key in ("locate", "read", "verify")
        )
        acc = row.get("accuracy") or {}
        if acc.get("available"):
            cells = [
                f"{acc['metrics'][name]['value'] * 100:.1f}% ({acc['metrics'][name]['matched']}/{acc['metrics'][name]['total']})"
                for name in ("alignment", "string_fret", "pitch_exact", "bars_add_up")
            ]
        else:
            cells = ["—"] * 4
        audit = row.get("audit") or {}
        audit_text = (
            f"pitch={audit.get('pitchMismatch')} bar={audit.get('barErrors')}"
            if audit.get("available")
            else "不可用"
        )
        call_stats = row.get("readCalls") or {}
        call_text = (
            f"{call_stats.get('ok', 0)}收/{call_stats.get('schema', 0)}拒/"
            f"{call_stats.get('http', 0)}缺"
        )
        lines.append(
            f"| {row['title']} | {row.get('measures')} | {row.get('mode')} | {row.get('calls')} "
            f"| {call_text} | **{row.get('wallS')}** | {stage_s} | "
            + " | ".join(cells) + f" | {audit_text} |"
        )
    return "\n".join(lines)


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--only", help="只跑指定 key，逗号分隔")
    parser.add_argument("--out-root", default=str(OUT_ROOT_DEFAULT))
    parser.add_argument("--score-only", action="store_true", help="不重跑，按已有 out 目录重新打分")
    parser.add_argument("--timeout", type=int, default=900)
    args = parser.parse_args(argv)
    only = set(args.only.split(",")) if args.only else None
    out_root = Path(args.out_root)
    rows = []
    for song in SONGS:
        if only and song["key"] not in only:
            continue
        if args.score_only:
            out_dir = out_root / song["key"]
            rows.append(collect(song, out_dir) if out_dir.is_dir() else {"key": song["key"], "title": song["title"], "skipped": "没有已有产物"})
        else:
            rows.append(run_song(song, out_root, args.timeout))
        print(f"[bench] {rows[-1]['title']}: " + json.dumps(
            {k: rows[-1].get(k) for k in ("wallS", "exitCode", "measures", "mode", "calls")},
            ensure_ascii=False), file=sys.stderr)
    for row in rows:
        row.pop("_outDir", None)
    out_root.mkdir(parents=True, exist_ok=True)
    (out_root / "results.json").write_text(json.dumps(rows, ensure_ascii=False, indent=1), encoding="utf-8")
    markdown = summary_markdown(rows)
    (out_root / "results.md").write_text(markdown + "\n", encoding="utf-8")
    print(markdown)
    failed = [row for row in rows if row.get("exitCode", 0) != 0 and not row.get("skipped")]
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
