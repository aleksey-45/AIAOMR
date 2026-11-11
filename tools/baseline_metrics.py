"""canonical metrics artifact 的冻结与对比（计划 P0-1，dev-only，不入产品链路）。

用法（在仓库根跑，python 用 .venv）：

    .venv/Scripts/python.exe tools/baseline_metrics.py freeze ^
      --corpus v6 --out-dir out/tmp/e2e/baseline-v6-cur --input out/tmp/frames ^
      --truth out/tmp/truth/hanabi-user.json ^
      --out out/analysis/structural-scoring/baseline-v6.json
    .venv/Scripts/python.exe tools/baseline_metrics.py check ^
      --baseline out/analysis/structural-scoring/baseline-v6.json ^
      --out-dir out/tmp/e2e/baseline-v6-cur --truth out/tmp/truth/hanabi-user.json

`freeze` 把一次 run 目录里的确定性产物 sha、cache 版本、代码状态、指标与机制证据冻结成
JSON；`check` 用同一口径重算并与基线逐项对比（耗时属于非确定字段，不进可比字段）。
`--provider stub` 回放时 `<out-dir>/calls/` 就是回放目录（现行 CLI 没有 `--replay` 参数；
见 `cli/control.py::make_provider`），先拷 calls 再跑。
"""

from __future__ import annotations

import argparse
import hashlib
import json
import subprocess
import sys
from datetime import datetime, timezone
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]

#: plan P0-1 固定的产物清单；gp5 文件名随曲名变化，单独按 `*.gp5` 补。
ARTIFACTS = ("input.json", "pageset.json", "class5.json", "class5-align.json",
             "class5-stitch.json", "skeleton.json", "printed-chain.json",
             "tab-geometry.json", "rhythm-geometry.json", "ir.json",
             "judgements.json", "events.ndjson", "metrics.json")
#: 随运行目录/时间变化的字段：对比时从稳定视图里丢掉，剩余字段必须逐字段相等。
DROP_KEYS = frozenset({"generatedAt", "layoutKey", "ts", "stagesMs", "timings",
                       "seconds", "durationMs", "wallS"})
#: 并发读调用的事件到达顺序不稳定（线程池）；它们不属于机制证据，稳定视图里剔除。
CONCURRENT_EVENTS = frozenset({"read.call.started", "read.call.finished", "read.call.failed"})
#: 判定/证据里允许为空的键：None 时 check 不当作差异。
OPTIONAL_METRIC_KEYS = frozenset({"eval"})


def _sha256(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as handle:
        for chunk in iter(lambda: handle.read(1 << 20), b""):
            digest.update(chunk)
    return digest.hexdigest()


def _load(path: Path) -> dict | list | None:
    try:
        return json.loads(path.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError):
        return None


def _write_json(path: Path, data: dict) -> None:
    """UTF-8 非转义 + 临时文件改名（AGENTS：JSON 原子写）。"""
    path.parent.mkdir(parents=True, exist_ok=True)
    temporary = path.with_name(path.name + ".tmp")
    temporary.write_text(json.dumps(data, ensure_ascii=False, indent=1), encoding="utf-8")
    temporary.replace(path)


def _roots(out_dir: Path) -> list[tuple[str, str]]:
    """稳定视图里的路径替换表：运行目录 → `<out>`，仓库根 → `<repo>`（长的先换）。"""
    pairs = [(str(Path(out_dir).resolve()), "<out>"), (str(REPO), "<repo>")]
    return sorted(pairs, key=lambda pair: len(pair[0]), reverse=True)


def _normalize(value, roots: list[tuple[str, str]]):
    if isinstance(value, dict):
        return {key: _normalize(item, roots) for key, item in value.items()
                if key not in DROP_KEYS}
    if isinstance(value, list):
        return [_normalize(item, roots) for item in value]
    if isinstance(value, str):
        for source, marker in roots:
            value = value.replace(source, marker)
        return value
    return value


def _stable_digest(path: Path, roots: list[tuple[str, str]]) -> str | None:
    """去掉路径/耗时字段后的稳定 sha；用于目录相关或含时间戳的产物。"""
    if path.suffix == ".ndjson":
        rows = []
        try:
            for line in path.read_text(encoding="utf-8").splitlines():
                if not line.strip():
                    continue
                event = json.loads(line)
                if event.get("event") not in CONCURRENT_EVENTS:
                    rows.append(_normalize(event, roots))
        except (OSError, json.JSONDecodeError):
            return None
        body = json.dumps(rows, ensure_ascii=False, sort_keys=True)
    else:
        payload = _load(path)
        if payload is None:
            return None
        body = json.dumps(_normalize(payload, roots), ensure_ascii=False, sort_keys=True)
    return hashlib.sha256(body.encode("utf-8")).hexdigest()


def _artifact(run_dir: Path, name: str, roots) -> dict:
    path = run_dir / name
    if not path.exists():
        return {"present": False, "reason": f"缺文件：{path.name}"}
    stable = _stable_digest(path, roots) if path.suffix in (".json", ".ndjson") else None
    return {"present": True, "sha256": _sha256(path), "bytes": path.stat().st_size,
            "stableSha256": stable}


def _gp5(run_dir: Path, roots) -> tuple[str, dict] | None:
    files = sorted(path for path in run_dir.glob("*.gp5") if path.is_file())
    if not files:
        return None
    return files[0].name, _artifact(run_dir, files[0].name, roots)


def _input_frames(input_path: Path | None, run_input: dict) -> list[Path]:
    if input_path is not None:
        candidate = Path(input_path)
        if not candidate.is_absolute():
            candidate = (REPO / candidate).resolve()
        if candidate.is_dir():
            return sorted(path for path in candidate.iterdir() if path.is_file())
        if candidate.exists():
            return [candidate]
    files = []
    for raw in run_input.get("files") or []:
        path = Path(raw)
        files.append(path if path.is_absolute() else (REPO / path).resolve())
    return files


def _frame_shas(frames: list[Path]) -> list[str | None]:
    shas: list[str | None] = []
    for frame in frames:
        try:
            shas.append(_sha256(frame))
        except OSError:
            shas.append(None)
    return shas


def _cache_versions(run_dir: Path) -> dict:
    """代码里的缓存版本常量 + 本次产物信封里的版本（两者不一致就是跨代际）。"""
    code: dict = {}
    try:
        from aiaomr.cli.geometry_cache import (
            PAGE_PROFILE_CACHE_VERSION,
            PAGESET_CACHE_VERSION,
            PRINTED_CHAIN_CACHE_VERSION,
            SKELETON_CACHE_VERSION,
        )
        from aiaomr.cli.stage_input import ALIGN_CACHE_VERSION, STITCH_CACHE_VERSION
        from aiaomr.score.rhythm_second_opinion_cache import CACHE_VERSION as RHYTHM_VERSION
        code = {"align": ALIGN_CACHE_VERSION, "stitch": STITCH_CACHE_VERSION,
                "rhythm": RHYTHM_VERSION, "pageset": PAGESET_CACHE_VERSION,
                "skeleton": SKELETON_CACHE_VERSION,
                "printedChain": PRINTED_CHAIN_CACHE_VERSION,
                "pageProfile": PAGE_PROFILE_CACHE_VERSION}
    except Exception as exc:  # noqa: BLE001 - dev 工具：常量取不到就记原因，不阻断冻结
        code = {"error": f"{type(exc).__name__}: {exc}"}

    def envelope(name: str) -> int | None:
        payload = _load(run_dir / name)
        return (payload.get("_cache") or {}).get("version") if isinstance(payload, dict) else None

    artifacts = {"align": envelope("class5-align.json"), "stitch": envelope("class5-stitch.json"),
                 "pageset": envelope("pageset.json"), "skeleton": envelope("skeleton.json")}
    for name, key in (("class5.json", "class5"), ("printed-chain.json", "printedChain"),
                      ("tab-geometry.json", "tabGeometry"),
                      ("rhythm-geometry.json", "rhythmGeometry")):
        payload = _load(run_dir / name)
        artifacts[key] = payload.get("version") if isinstance(payload, dict) else None
    return {"code": code, "artifacts": artifacts}


def _events(run_dir: Path) -> list[dict]:
    path = run_dir / "events.ndjson"
    rows: list[dict] = []
    try:
        for line in path.read_text(encoding="utf-8").splitlines():
            if line.strip():
                rows.append(json.loads(line))
    except (OSError, json.JSONDecodeError):
        return []
    return rows


def _event_data(events: list[dict], name: str) -> dict | None:
    for event in events:
        if event.get("event") == name:
            return event.get("data") or {}
    return None


def _event_all(events: list[dict], name: str) -> list[dict]:
    return [event.get("data") or {} for event in events if event.get("event") == name]


def _histogram(values: list[str]) -> dict[str, int]:
    counts: dict[str, int] = {}
    for value in values:
        counts[value] = counts.get(value, 0) + 1
    return dict(sorted(counts.items()))


def _stats(values: list[float]) -> dict | None:
    if not values:
        return None
    return {"min": min(values), "max": max(values), "mean": round(sum(values) / len(values), 4),
            "n": len(values)}


def _closure_evidence(events: list[dict], run_dir: Path) -> dict:
    payload = _load(run_dir / "class5.json") or {}
    pages = payload.get("pages") or [] if isinstance(payload, dict) else []
    bars = [item for page in pages for item in (page.get("closedBarlines") or [])]
    ui = _event_data(events, "class5.ui") or {}
    return {
        "source": "class5.json:pages[].closedBarlines + events:class5.ui",
        "present": bool(bars),
        "closedBarlines": len(bars),
        "rightEdge": sum(1 for item in bars if item.get("rightEdge")),
        "whiteCover": _stats([float(item.get("whiteCover") or 0.0) for item in bars]),
        "staffCover": _stats([float(item.get("staffCover") or 0.0) for item in bars]),
        "reasons": _histogram([str(item.get("reason")) for item in bars]),
        "items": [{key: item.get(key) for key in ("page", "system", "x", "whiteCover",
                                                  "rightEdge", "reason")} for item in bars],
        "ui": {"overlays": sum(int(count) for count in ui.get("overlays") or []),
               "closed": sum(int(count) for count in ui.get("closed") or [])},
    }


def _consensus_evidence(run_dir: Path) -> dict:
    payload = _load(run_dir / "class5-stitch.json")
    if not isinstance(payload, dict):
        return {"present": False, "reason": "缺 class5-stitch.json"}
    consensus = payload.get("consensus")
    if not isinstance(consensus, dict):
        return {"present": False, "samples": None, "score": None, "fallback": None,
                "reason": "class5-stitch.json 无 consensus 字段（多帧一致性拼页默认关闭）"}
    return {"present": True, "samples": consensus.get("samples"),
            "score": consensus.get("score"), "fallback": consensus.get("fallback"),
            "used": consensus.get("used")}


def _ink_evidence(events: list[dict]) -> dict:
    data = _event_data(events, "read.class5.ink")
    if data is None:
        return {"present": False, "reason": "本次无 read.class5.ink 事件（非 class-5 或未触发二次读）"}
    rejected = data.get("rejected") or []
    return {"present": True, "source": "events:read.class5.ink",
            "targets": data.get("targets"), "adopted": len(data.get("adopted") or []),
            "rejected": len(rejected), "skipped": len(data.get("skipped") or []),
            "rejectedReasons": _histogram([str(item.get("reason")) for item in rejected]),
            "pageQuality": data.get("pageQuality") or []}


def _cut_evidence(events: list[dict]) -> dict:
    data = _event_data(events, "read.class5.cut_consensus")
    if data is None:
        return {"present": False, "reason": "本次无 read.class5.cut_consensus 事件"
                                            "（无 band 采纳且无分歧时按设计不发）"}
    return {"present": True, "source": "events:read.class5.cut_consensus",
            "pageClean": len(data.get("page_clean") or []),
            "bandClean": len(data.get("band_clean") or []),
            "bandAdopted": len(data.get("band_adopted") or []),
            "disagreements": len(data.get("disagreements") or [])}


def _count_glyph_evidence(events: list[dict], run_dir: Path) -> dict:
    source = _event_data(events, "skeleton.source") or {}
    skeleton = _load(run_dir / "skeleton.json") or {}
    sections = (skeleton.get("multiRest") or []) if isinstance(skeleton, dict) else []
    rejected = [item for data in _event_all(events, "skeleton.multirest_rejected")
                for item in (data.get("sections") or [])]
    conflicts = [item for data in _event_all(events, "skeleton.multirest_conflict")
                 for item in (data.get("conflicts") or [])]
    printed = [item for data in _event_all(events, "skeleton.printed_multirest")
               for item in (data.get("added") or [])]
    return {"present": source.get("multiRest") is not None,
            "source": source.get("multiRest"),
            "sourceEvent": "events:skeleton.source",
            "sections": len(sections),
            "multiRest": sections,
            "rejected": len(rejected), "rejectedSections": rejected,
            "conflicts": len(conflicts), "printedAdded": printed}


def _code_state(events: list[dict], run_dir: Path) -> dict:
    stitch = _load(run_dir / "class5-stitch.json")
    stitch_ready = isinstance(stitch, dict) and "consensus" in stitch
    ink = _ink_evidence(events)
    cut = _cut_evidence(events)
    count = _count_glyph_evidence(events, run_dir)
    return {
        "consensus": {"active": bool(stitch_ready),
                      "used": ((stitch or {}).get("consensus") or {}).get("used")
                      if isinstance(stitch, dict) else None,
                      "source": "class5-stitch.json:consensus"},
        "dualCut": {"active": cut["present"], "source": cut.get("source")},
        "ink": {"active": ink["present"], "source": ink.get("source")},
        "countGlyph": {"active": count.get("source") == "count_glyph",
                       "source": count.get("sourceEvent")},
    }


def _ir_structure(ir: dict) -> dict:
    measures = ir.get("measures") or []
    notes = sum(len(beat.get("notes") or [])
                for measure in measures for beat in measure.get("beats") or [])
    printed = [measure.get("printed") for measure in measures]
    continuous = printed == list(range(1, len(measures) + 1))
    return {"measures": len(measures), "notes": notes, "printedContinuous": continuous,
            "multiRest": [{"index": measure.get("index"), "printed": measure.get("printed"),
                           "count": measure.get("multiRest")}
                          for measure in measures if int(measure.get("multiRest") or 1) > 1]}


def _beat_diff(ir: dict, truth: dict) -> dict:
    """拍级对比：时值 tick + 是否休止逐拍比较（顺序敏感），multiRest 空拍视为一致。"""
    from aiaomr.score.verify.invariants import ticks_of_duration

    truth_measures = {int(item["index"]): item for item in truth.get("measures") or []}
    different = []
    for measure in ir.get("measures") or []:
        beats = measure.get("beats") or []
        target = truth_measures.get(int(measure.get("index")))
        if not beats or target is None:
            continue
        got = [(ticks_of_duration(beat["duration"], int(beat.get("dots") or 0)) * 120,
                bool(beat.get("rest"))) for beat in beats]
        want = [(int(beat.get("ticks") or 0), bool(beat.get("rest")))
                for beat in target.get("beats") or []]
        if got != want:
            different.append(int(measure.get("index")))
    return {"measureExact": len(truth_measures) - len(different),
            "total": len(truth_measures), "beatDiffMeasures": different}


def _eval_metrics(run_dir: Path, truth_path: Path | None) -> dict:
    if truth_path is None:
        return {"available": False, "reason": "未给 --truth（雨爱 truth 待补，只报结构/audit）"}
    from aiaomr.eval.score import EvalError, load_truth, measure
    from aiaomr.kernel.ir import IR

    try:
        truth = load_truth(truth_path)
        ir = IR.model_validate_json((run_dir / "ir.json").read_text(encoding="utf-8"))
    except (OSError, ValueError, EvalError) as exc:
        return {"available": False, "reason": f"{type(exc).__name__}: {exc}"}

    def dump(metrics: dict) -> dict:
        return {name: {"value": round(metric.value, 4), "matched": metric.matched,
                       "total": metric.total} for name, metric in metrics.items()}

    page1 = dump(measure(ir, truth, max_measures=51))
    full = dump(measure(ir, truth))
    return {"available": True, "truth": {"path": str(truth_path),
                                         "sha256": _sha256(truth_path)},
            "page1": page1, "full": full,
            "beatLevel": _beat_diff(ir.model_dump(), truth)}


def _structure_metrics(run_dir: Path, events: list[dict]) -> dict:
    ir = _load(run_dir / "ir.json") or {}
    metrics = _load(run_dir / "metrics.json") or {}
    judgements = _load(run_dir / "judgements.json") or {}
    pageset = _load(run_dir / "pageset.json") or {}
    located = _event_data(events, "locate.done") or {}
    read = _event_data(events, "read.done") or {}
    summary = _event_data(events, "metrics.summary") or {}
    structure = _ir_structure(ir if isinstance(ir, dict) else {})
    build = (ir.get("build") if isinstance(ir, dict) else None) or {}
    structure.update({
        "systems": located.get("systems"),
        "locatedMeasures": located.get("measures"),
        "pages": len(pageset.get("pages") or []) if isinstance(pageset, dict) else None,
        "readMode": (judgements.get("readMode") if isinstance(judgements, dict) else None),
        "readCalls": read.get("calls"), "readCached": read.get("cached"),
        "suspicious": read.get("suspicious"),
        "calls": metrics.get("calls"), "alarms": metrics.get("alarms"),
        "emptyReturns": summary.get("emptyReturns"),
        "budget": {key: metrics.get(key) for key in ("cny", "cnyPer8", "cnyActual")},
        "build": {"roundtrip": build.get("roundtrip"), "audit": build.get("audit")},
    })
    audit_event = _event_data(events, "audit.result") or {}
    structure["audit"] = {"available": (metrics.get("audit") or {}).get("available"),
                          "pitchMismatch": (metrics.get("audit") or {}).get("pitchMismatch"),
                          "barErrors": (metrics.get("audit") or {}).get("barErrors"),
                          "notes": audit_event.get("notes")}
    return structure


def _head_sha() -> str | None:
    try:
        return subprocess.run(["git", "rev-parse", "HEAD"], cwd=REPO, capture_output=True,
                              text=True, timeout=30).stdout.strip() or None
    except (OSError, subprocess.SubprocessError):
        return None


def _generation(run_dir: Path, input_path: Path | None, command: str | None) -> dict:
    calls = run_dir / "calls"
    replay = sorted(calls.glob("*.resp.json")) if calls.is_dir() else []
    song = next((path.stem for path in run_dir.glob("*.gp5")), None)
    return {
        "command": command,
        "derivedCommand": (
            f'.venv/Scripts/python.exe -m aiaomr run --input {input_path or "<input>"} '
            f'--class 5 --song {song or "<song>"} --out {run_dir} --provider stub '
            f'--format ndjson   # 先把回放 calls 拷到 <out>/calls/'),
        "provider": "stub",
        "replayDir": str(calls) if calls.is_dir() else None,
        "replayFiles": len(replay),
        "outDir": str(run_dir),
        "headSha": _head_sha(),
        "python": sys.version.split()[0],
        "argv": sys.argv,
        "ts": datetime.now(timezone.utc).isoformat(timespec="milliseconds").replace("+00:00", "Z"),
    }


def collect(out_dir: str | Path, input_path: str | Path | None = None,
            corpus: str | None = None, truth_path: str | Path | None = None,
            command: str | None = None) -> dict:
    """把一次 run 目录收集成 canonical artifact（不写文件；freeze/check 共用）。"""
    run_dir = Path(out_dir)
    if not run_dir.is_dir():
        raise SystemExit(f"run 目录不存在：{run_dir}")
    roots = _roots(run_dir)
    run_input = _load(run_dir / "input.json") or {}
    if not isinstance(run_input, dict):
        run_input = {}
    frames = _input_frames(Path(input_path) if input_path else None, run_input)
    frame_shas = _frame_shas(frames)
    align = _load(run_dir / "class5-align.json") or {}
    align_shas = ((align.get("_cache") or {}).get("frameShas")
                  if isinstance(align, dict) else None)
    artifacts = {name: _artifact(run_dir, name, roots) for name in ARTIFACTS}
    gp5 = _gp5(run_dir, roots)
    if gp5 is not None:
        artifacts[gp5[0]] = gp5[1]
    events = _events(run_dir)
    return {
        "version": 1,
        "corpus": corpus,
        "input": {"inputSha256": run_input.get("inputSha256"),
                  "class": run_input.get("class"), "kind": run_input.get("kind"),
                  "files": [str(path) for path in frames],
                  "frameShas": frame_shas,
                  "alignCacheFrameShas": align_shas,
                  "framesMatchAlignCache": align_shas == frame_shas},
        "artifactShas": artifacts,
        "cacheVersions": _cache_versions(run_dir),
        "codeState": _code_state(events, run_dir),
        "metrics": {"structure": _structure_metrics(run_dir, events),
                    "eval": _eval_metrics(run_dir, Path(truth_path) if truth_path else None)},
        "evidence": {"closure": _closure_evidence(events, run_dir),
                     "consensus": _consensus_evidence(run_dir),
                     "ink": _ink_evidence(events),
                     "dualCut": _cut_evidence(events),
                     "countGlyph": _count_glyph_evidence(events, run_dir)},
        "generation": _generation(run_dir, Path(input_path) if input_path else None, command),
    }


def _compare(baseline: dict, current: dict) -> list[dict]:
    """冻结值与当前值的逐项对比；耗时/路径字段不进可比集合（见 DROP_KEYS）。"""
    differences: list[dict] = []

    def note(field: str, old, new) -> None:
        differences.append({"field": field, "baseline": old, "current": new})

    for key in ("inputSha256", "class", "kind", "frameShas"):
        if baseline["input"].get(key) != current["input"].get(key):
            note("input." + key, baseline["input"].get(key), current["input"].get(key))
    for name, old in (baseline.get("artifactShas") or {}).items():
        new = (current.get("artifactShas") or {}).get(name)
        if new is None:
            note("artifactShas." + name, old, "<missing>")
            continue
        if not old.get("present") or not new.get("present"):
            if old.get("present") != new.get("present"):
                note("artifactShas." + name + ".present", old.get("present"), new.get("present"))
            continue
        old_stable, new_stable = old.get("stableSha256"), new.get("stableSha256")
        old_value, new_value = (old_stable, new_stable) if old_stable else (old.get("sha256"),
                                                                           new.get("sha256"))
        if old_value != new_value:
            note("artifactShas." + name + (".stableSha256" if old_stable else ".sha256"),
                 old_value, new_value)
    for section in ("cacheVersions", "codeState", "evidence"):
        old = baseline.get(section) or {}
        new = current.get(section) or {}
        for key in sorted(set(old) | set(new)):
            if old.get(key) != new.get(key):
                note(section + "." + key, old.get(key), new.get(key))
    old_metrics = baseline.get("metrics") or {}
    new_metrics = current.get("metrics") or {}
    for section in ("structure", "eval"):
        old = old_metrics.get(section) or {}
        new = new_metrics.get(section) or {}
        for key in sorted(set(old) | set(new)):
            if key in OPTIONAL_METRIC_KEYS:
                continue
            if old.get(key) != new.get(key):
                note(f"metrics.{section}.{key}", old.get(key), new.get(key))
    return differences


def freeze(args) -> int:
    payload = collect(args.out_dir, args.input, args.corpus, args.truth, args.run_command)
    _write_json(Path(args.out), payload)
    summary = {"ok": True, "corpus": args.corpus, "out": str(args.out),
               "artifacts": sum(1 for item in payload["artifactShas"].values() if item["present"]),
               "measures": payload["metrics"]["structure"].get("measures"),
               "audit": payload["metrics"]["structure"].get("audit"),
               "evidence": {key: payload["evidence"][key].get("present")
                            for key in payload["evidence"]}}
    print(json.dumps(summary, ensure_ascii=False))
    return 0


def check(args) -> int:
    baseline = _load(Path(args.baseline))
    if not isinstance(baseline, dict):
        result = {"ok": False, "error": f"基线不可读：{args.baseline}"}
        if args.out:
            _write_json(Path(args.out), result)
        print(json.dumps(result, ensure_ascii=False))
        return 2
    current = collect(args.out_dir, args.input, baseline.get("corpus"), args.truth)
    differences = _compare(baseline, current)
    result = {"ok": not differences, "baseline": str(args.baseline),
              "outDir": str(args.out_dir), "differences": differences}
    if args.out:
        _write_json(Path(args.out), result)
    print(json.dumps(result, ensure_ascii=False))
    return 0 if not differences else 1


#: class-3 四曲 bench 的确定性产物口径（plan 2026-11-08-machine-first T0：
#: 4 曲 × rhythm-geometry/tab-geometry/judgements/.gp5 = 16 artifact）。
BENCH_SONGS = ("night-dancer", "kletka", "rokunen", "old-man")
CLASS3_ARTIFACTS = ("rhythm-geometry.json", "tab-geometry.json", "judgements.json")
#: 旁证口径（Lead 2026-11-11 用 pageset/ir/judgements/gp5 复核过 12/16 相同）。
SECONDARY_ARTIFACTS = ("pageset.json", "ir.json", "judgements.json")
#: bench 结果里不进可比集合的耗时/路径字段（timings 不参与比较）。
_EXCLUDED_RESULT_KEYS = frozenset({"stagesMs", "wallS", "gp5", "_outDir"})


def _artifact_item(path: Path) -> dict:
    if not path.exists():
        return {"present": False, "reason": f"缺 {path.name}"}
    item = {"present": True, "sha256": _sha256(path), "bytes": path.stat().st_size}
    if path.suffix in (".json", ".ndjson"):
        item["stableSha256"] = _stable_digest(path, _roots(path.parent))
    return item


def _bench_artifacts(root: Path, names=CLASS3_ARTIFACTS) -> dict:
    songs: dict = {}
    for key in BENCH_SONGS:
        run = root / key
        files = {name: _artifact_item(run / name) for name in names}
        gp5 = next(iter(sorted(run.glob("*.gp5"))), None) if run.is_dir() else None
        files[gp5.name if gp5 else "gp5"] = (
            _artifact_item(gp5) if gp5 else {"present": False, "reason": "缺 gp5"})
        songs[key] = files
    return songs


def _bench_results(root: Path) -> dict:
    data = _load(root / "results.json")
    rows: dict = {}
    for row in data if isinstance(data, list) else []:
        rows[row.get("key")] = {key: value for key, value in row.items()
                                if key not in _EXCLUDED_RESULT_KEYS}
    return rows


def _diff_keys(old: dict, new: dict, prefix: str = "") -> list[str]:
    """两棵 dict 的叶子差异路径；跳过耗时/路径键。"""
    fields: list[str] = []
    for key in sorted(set(old) | set(new)):
        if key in _EXCLUDED_RESULT_KEYS:
            continue
        left, right = old.get(key), new.get(key)
        path = f"{prefix}.{key}" if prefix else str(key)
        if isinstance(left, dict) and isinstance(right, dict):
            fields.extend(_diff_keys(left, right, path))
        elif left != right:
            fields.append(path)
    return fields


def _artifact_diff(old: dict, new: dict) -> dict:
    """逐 artifact 比原始 sha 与稳定 sha；稳定 sha 只对 JSON 生效（gp5 用原始 sha）。"""
    raw: list[str] = []
    stable: list[str] = []
    for song in BENCH_SONGS:
        for name, item in (old.get(song) or {}).items():
            other = (new.get(song) or {}).get(name) or {}
            if item.get("sha256") != other.get("sha256"):
                raw.append(f"{song}/{name}")
            left = item.get("stableSha256") or item.get("sha256")
            right = other.get("stableSha256") or other.get("sha256")
            if left != right:
                stable.append(f"{song}/{name}")
    return {"raw": raw, "stable": stable}


def _bench_pair(old: dict, new: dict, results_old: dict, results_new: dict, root: str) -> dict:
    diff = _artifact_diff(old, new)
    return {"root": root, "artifactDiffRaw": diff["raw"],
            "artifactDiffStable": diff["stable"],
            "metricDifferences": _diff_keys(results_old, results_new),
            "artifactCount": sum(len(files) for files in old.values()),
            "ok": not diff["stable"] and not _diff_keys(results_old, results_new)}


def bench(args) -> int:
    run_root = Path(args.run_root)
    results = _bench_results(run_root)
    artifacts = _bench_artifacts(run_root)
    comparisons: dict = {}
    for label, root in (("runVsRepeat", args.repeat_root),
                        ("runVsHistorical", args.historical)):
        if root:
            comparisons[label] = _bench_pair(
                artifacts, _bench_artifacts(Path(root)), results, _bench_results(Path(root)),
                str(root))
    secondary = {"definition": list(SECONDARY_ARTIFACTS) + ["<song>.gp5"],
                 "artifacts": _bench_artifacts(run_root, SECONDARY_ARTIFACTS)}
    for label, root in (("runVsRepeat", args.repeat_root),
                        ("runVsHistorical", args.historical)):
        if root:
            secondary[label] = _bench_pair(
                secondary["artifacts"], _bench_artifacts(Path(root), SECONDARY_ARTIFACTS),
                results, _bench_results(Path(root)), str(root))
    payload = {
        "version": 1,
        "definition": {"count": 16, "artifacts": list(CLASS3_ARTIFACTS) + ["<song>.gp5"],
                       "note": "plan 2026-11-08-machine-first T0 口径：4 曲 × "
                               "rhythm-geometry/tab-geometry/judgements/.gp5",
                       "comparisonRule": "原始 sha 需同 out-root 才逐字节可比；stableSha256 "
                                         "去掉 generatedAt/layoutKey/绝对路径后跨 out-root 可比"},
        "generation": {
            "command": f".venv/Scripts/python.exe tools/bench_songs.py --out-root {run_root}",
            "headSha": _head_sha(),
            "provider": "stub",
            "python": sys.version.split()[0],
            "ts": datetime.now(timezone.utc).isoformat(timespec="milliseconds")
            .replace("+00:00", "Z"),
            "runRoot": str(run_root),
            "repeatRoot": args.repeat_root,
            "historicalRoot": args.historical,
            "replayNote": "bench_songs.py 的 replay 目录在仓库里不存在：模型调用全部走 "
                          "E_VLM_HTTP 回放 miss 降级，与 out/bench 历史结果同条件；"
                          "stagesMs/wallS 等耗时字段不计入可比集合",
        },
        "artifacts": artifacts,
        "repeatArtifacts": _bench_artifacts(Path(args.repeat_root)) if args.repeat_root else None,
        "historical": ({"root": str(args.historical),
                        "artifacts": _bench_artifacts(Path(args.historical)),
                        "metrics": _bench_results(Path(args.historical))}
                       if args.historical else None),
        "metrics": results,
        "comparisons": comparisons,
        "secondaryCheck": secondary,
        "ok": all(item["ok"] for item in comparisons.values())
        and all(item["ok"] for key, item in secondary.items() if isinstance(item, dict)
                and "ok" in item),
    }
    _write_json(Path(args.out), payload)
    print(json.dumps({"ok": payload["ok"], "out": str(args.out),
                      "comparisons": comparisons,
                      "secondary": {k: {"ok": v["ok"], "raw": len(v["artifactDiffRaw"]),
                                        "stable": len(v["artifactDiffStable"])}
                                    for k, v in secondary.items() if isinstance(v, dict) and "ok" in v},
                      "metrics": results}, ensure_ascii=False)[:3000])
    return 0 if payload["ok"] else 1


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = parser.add_subparsers(dest="command", required=True)
    freeze_parser = sub.add_parser("freeze")
    freeze_parser.add_argument("--corpus", required=True, choices=("v6", "yuai"),
                               help="语料名（决定 baseline-{corpus}.json 口径）")
    freeze_parser.add_argument("--out", required=True, help="基线 JSON 输出路径")
    check_parser = sub.add_parser("check")
    check_parser.add_argument("--baseline", required=True, help="freeze 产出的基线 JSON")
    check_parser.add_argument("--out", default=None, help="差异报告 JSON 输出（可选）")
    for item in (freeze_parser, check_parser):
        item.add_argument("--out-dir", required=True, help="要收集/对比的 run 目录")
        item.add_argument("--input", default=None, help="输入帧目录（算 frameShas）")
        item.add_argument("--truth", default=None, help="真值 dump JSON（只评分；可缺省）")
        item.add_argument("--run-command", dest="run_command", default=None,
                          help="冻结时记录的真实回放命令")
    bench_parser = sub.add_parser("bench", help="四曲 bench 的 16 artifact sha 基线")
    bench_parser.add_argument("--run-root", required=True,
                              help="bench_songs.py --out-root 的产物根（含各曲目录）")
    bench_parser.add_argument("--repeat-root", default=None, help="第二次 bench 的产物根")
    bench_parser.add_argument("--historical", default=None, help="历史 bench 产物根（如 out/bench）")
    bench_parser.add_argument("--out", required=True, help="baseline-class3.json 输出路径")
    return parser


def main(argv: list[str] | None = None) -> int:
    args = build_parser().parse_args(argv)
    return {"freeze": freeze, "check": check, "bench": bench}[args.command](args)


if __name__ == "__main__":
    sys.exit(main())
