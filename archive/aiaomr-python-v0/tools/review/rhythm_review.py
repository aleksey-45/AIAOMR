#!/usr/bin/env python
"""可疑五线谱小节的节奏复审实验（AD-06..AD-08；不接产品流水线）。

流程：
1. 从历史 run 缓存（模型第一遍读数 + 裁片）与几何节奏证据挑候选；
2. 对每个候选把 TAB 带抹白，送"只看五线谱、只判节奏"的复审（给几何参考节奏）；
3. 对照真值打 exact / 照抄 / 改对 / 改错 分，产出报告。

本文件在 `out/` 之外不写任何东西；模型调用经 L2 `measure/rhythm_review.py`。
"""

from __future__ import annotations

import argparse
import importlib.util
import json
import sys
from dataclasses import dataclass
from pathlib import Path

import numpy as np
from PIL import Image

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "src"))

from aiaomr.kernel.config import load_config  # noqa: E402
from aiaomr.kernel.ir import TimeSignature  # noqa: E402
from aiaomr.score.staff.rhythm import read_system_rhythm  # noqa: E402

ARMS = ("with-reference", "without-reference")
PER_CALL_YUAN = 0.0015
DEFAULT_RUN = ROOT / "out" / "nd-rerun-v2"
DEFAULT_TRUTH = ROOT / "out" / "tmp" / "nd_truth_rerun.json"
DEFAULT_OUT = ROOT / "out" / "review"


@dataclass(frozen=True)
class Candidate:
    """一个待复审的单小节：参考/第一遍/真值序列 + 原裁片与几何。"""

    bar: int
    call_id: str
    reference: tuple[tuple[str, int, bool], ...]
    model_seq: tuple[tuple[str, int, bool], ...]
    truth_seq: tuple[tuple[str, int, bool], ...]
    image: np.ndarray
    staff_lines: tuple[float, ...]
    crop_box: tuple[float, float, float, float]
    deg: float
    has_clef: bool
    time_signature: str
    tab_top: float


def _check_glyphs():
    """加载审核工具里的 run 缓存读取函数（与 tests/corpus/test_tab_machine.py 同一写法）。"""
    path = ROOT / "tools" / "review" / "check_glyphs.py"
    spec = importlib.util.spec_from_file_location("check_glyphs_for_rhythm_review", path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def format_reference(beats) -> str:
    """逐拍序列 → 提示词里的参考文本（`r` 后缀=休止，`.`=附点）。"""
    parts: list[str] = []
    for duration, dots, rest in beats:
        text = str(duration) + "." * int(dots)
        if rest:
            text += "r"
        parts.append(text)
    return " ".join(parts)


def _seq_tuples(beats) -> tuple[tuple[str, int, bool], ...]:
    return tuple((beat.duration, int(beat.dots), bool(beat.rest)) for beat in beats)


def _truth_seq(measure: dict) -> tuple[tuple[str, int, bool], ...]:
    denominators = {1: "whole", 2: "half", 4: "quarter", 8: "eighth", 16: "16th", 32: "32nd"}
    sequence: list[tuple[str, int, bool]] = []
    for beat in measure.get("beats", []):
        if "duration" in beat:
            duration = denominators[int(beat["duration"])]
            dots = int(beat.get("dots", 0))
        else:  # 部分曲目的 dump 只给 ticks：按 GP tick 反推
            ticks = int(beat.get("ticks", 0))
            inferred = None
            for denominator, base in ((1, 3840), (2, 1920), (4, 960), (8, 480), (16, 240),
                                      (32, 120)):
                for dot_count, factor in ((0, 1.0), (1, 1.5), (2, 1.75)):
                    if abs(ticks - base * factor) < 1:
                        inferred = (denominators[denominator], dot_count)
                        break
                if inferred is not None:
                    break
            if inferred is None:
                continue
            duration, dots = inferred
        sequence.append((duration, dots, bool(beat.get("rest"))))
    return tuple(sequence)


def _time_signature_text(measure: dict) -> str:
    signature = measure.get("timeSignature") or {}
    return f"{int(signature.get('numerator', 4))}/{int(signature.get('denominator', 4))}"


def candidate_bars(rows: list[dict]) -> list[int]:
    """候选 = 单小节 + 参考非空 + （几何判定不好 或 与第一遍读数不一致）。"""
    candidates: set[int] = set()
    for row in rows:
        if row.get("multiRest"):
            continue
        geometry = tuple(row.get("geomSeq") or ())
        if not geometry:
            continue
        model = tuple(row.get("modelSeq") or ())
        if (
            row.get("geomStatus") != "ok"
            or row.get("geomSumMatches") is not True
            or model != geometry
        ):
            candidates.add(int(row["bar"]))
    return sorted(candidates)


def estimate_cost(calls: int, per_call_yuan: float = PER_CALL_YUAN) -> float:
    return round(calls * per_call_yuan, 4)


def _budget_guard(calls: int, max_calls: int, budget_yuan: float) -> None:
    """调用前硬闸：超过次数或预算直接退出，绝不先花钱。"""
    if calls > max_calls:
        print(f"预算闸：需要 {calls} 次调用，超过上限 {max_calls} 次，停止。", file=sys.stderr)
        raise SystemExit(2)
    cost = estimate_cost(calls)
    if cost > budget_yuan:
        print(f"预算闸：预计 RMB {cost}，超过硬上限 RMB {budget_yuan}，停止。", file=sys.stderr)
        raise SystemExit(2)


def score_arm(records: list[dict], truth: dict[int, tuple], reference: dict[int, tuple]) -> dict:
    """一条臂的评分：exact/照抄/改对/改错/unreadable。"""
    exact = determined = unreadable = echoes = corrected = broken = 0
    for record in records:
        bar = int(record["bar"])
        expected = truth.get(bar)
        ref = reference.get(bar)
        review = record.get("review")
        if record.get("unreadable") or not review:
            unreadable += 1
            continue
        determined += 1
        reviewed = tuple(review)
        if expected is not None and reviewed == tuple(expected):
            exact += 1
        if ref is not None and reviewed == tuple(ref):
            echoes += 1
        if ref is not None and expected is not None:
            if tuple(ref) != tuple(expected) and reviewed == tuple(expected):
                corrected += 1
            if tuple(ref) == tuple(expected) and reviewed != tuple(expected):
                broken += 1
    total = len(records)
    return {
        "exact": exact,
        "determined": determined,
        "unreadable": unreadable,
        "echoes": echoes,
        "corrected": corrected,
        "broken": broken,
        "total": total,
        "exactRate": round(exact / total, 4) if total else 0.0,
        "echoRate": round(echoes / total, 4) if total else 0.0,
    }


def _load_truth(path: Path) -> dict[int, dict]:
    data = json.loads(path.read_text(encoding="utf-8"))
    return {int(measure["index"]): measure for measure in data["measures"]}


def _time_signatures(truth: dict[int, dict], bars: list[int]) -> list[TimeSignature]:
    signature = truth.get(bars[0]) if bars else None
    text = _time_signature_text(signature or {})
    numerator, denominator = (int(part) for part in text.split("/"))
    return [TimeSignature(measure=1, beats=numerator, beatType=denominator)]


def _page_bars(run: dict, page: int, systems_filter: str | None) -> list[int]:
    """第 page 页（1-based）的物理小节盒号；`systems_filter` 形如 "1-5,7"。"""
    if page < 1 or page > len(run["pageset"].pages):
        return []
    allowed: set[int] | None = None
    if systems_filter:
        allowed = set()
        for part in systems_filter.split(","):
            if "-" in part:
                start, end = (int(value) for value in part.split("-", 1))
                allowed.update(range(start, end + 1))
            elif part.strip():
                allowed.add(int(part))
    bars: list[int] = []
    for system in run["pageset"].pages[page - 1].systems:
        if allowed is not None and system.id not in allowed:
            continue
        bars.extend(box.index for box in system.measures)
    return bars


def build_geometry(run: dict, truth: dict[int, dict], page: int = 1) -> dict[int, object]:
    """用几何节奏层读第 page 页每个系统的逐小节节奏（模型零调用）。"""
    page_model = run["pageset"].pages[page - 1]
    image = np.asarray(Image.open(page_model.path).convert("L"), dtype=np.float32)
    bars = _page_bars(run, page, None)
    signatures = _time_signatures(truth, bars)
    geometry: dict[int, object] = {}
    for system in page_model.systems:
        for measure in read_system_rhythm(image, system, signatures, page_model.deg):
            geometry[measure.measure] = measure
    return geometry


def build_rows(run: dict, geometry: dict[int, object], mapping: dict[int, list[int]],
               truth: dict[int, dict], bars: list[int]) -> list[dict]:
    """每个单小节一行：几何/第一遍/真值序列与几何判定（真值只做标签，不参与候选）。"""
    reads = {read.index: read for read in run["reads"]}
    rows: list[dict] = []
    for bar in bars:
        pair = mapping.get(bar) or []
        read = reads.get(bar)
        geom = geometry.get(bar)
        truth_measure = truth.get(pair[0]) if len(pair) == 1 else None
        rows.append({
            "bar": bar,
            "multiRest": len(pair) > 1,
            "modelSeq": tuple(_seq_tuples(read.beats)) if read else (),
            "readUnreadable": bool(read.unreadable) if read else None,
            "geomSeq": tuple(_seq_tuples(geom.beats)) if geom else (),
            "geomStatus": getattr(geom, "status", None),
            "geomSumMatches": getattr(geom, "sumMatches", None),
            "truthSeq": _truth_seq(truth_measure) if truth_measure else (),
            "truthMeasure": truth_measure,
        })
    return rows


def _candidates_from_rows(run: dict, rows: list[dict], geometry: dict[int, object],
                          mapping: dict[int, list[int]]) -> list[Candidate]:
    """把候选行补上裁片/几何信息（真实调用用；dry-run 不建裁片）。"""
    tool = _check_glyphs()
    config = load_config("deepseek_flash")
    tasks, systems, images = tool.build_inputs(run, config)
    task_by_bar: dict[int, object] = {}
    for task in tasks:
        for box in task.measures:
            task_by_bar.setdefault(box.index, task)
    candidates: list[Candidate] = []
    for row in rows:
        bar = int(row["bar"])
        if bar not in candidate_bars([row]) or bar not in task_by_bar:
            continue
        task = task_by_bar[bar]
        system = systems.get((int(task.hints.get("page", 1)), int(task.system)))
        if system is None:
            continue
        image = images.get(task.callId)
        if image is None:
            continue
        truth_measure = row.get("truthMeasure") or {}
        candidates.append(Candidate(
            bar=bar,
            call_id=f"rhythm-review-{bar}",
            reference=tuple(row["geomSeq"]),
            model_seq=tuple(row["modelSeq"]),
            truth_seq=tuple(row["truthSeq"]),
            image=np.asarray(image),
            staff_lines=tuple(float(value) for value in system.staffLines),
            crop_box=tuple(float(value) for value in task.crop.box),
            deg=float(task.crop.deg),
            has_clef=bool(task.crop.has_clef),
            time_signature=_time_signature_text(truth_measure),
            tab_top=float(system.tabY0 or 0.0),
        ))
    return candidates


def _utc_stamp() -> str:
    from datetime import datetime, timezone

    return datetime.now(timezone.utc).strftime("%Y%m%dT%H%M%SZ")


def _raw_path(out: Path, arm: str, bar: int) -> Path:
    return out / "raw" / arm / f"{bar}.json"


def _masked_crop(candidate: Candidate, out: Path, arm: str) -> Path:
    """把候选裁片的 TAB 带抹白并落盘，返回新裁片路径（AD-06）。"""
    from aiaomr.measure.rhythm_review import mask_tab_band

    box_height = candidate.crop_box[3] - candidate.crop_box[1]
    scale = candidate.image.shape[0] / box_height if box_height > 0 else 1.0
    masked = mask_tab_band(candidate.image, list(candidate.staff_lines),
                           candidate.crop_box, tab_top=candidate.tab_top, scale=scale)
    path = out / "crops" / arm / f"{candidate.bar}.png"
    path.parent.mkdir(parents=True, exist_ok=True)
    Image.fromarray(masked.astype(np.uint8)).save(path)
    return path


def _build_task(candidate: Candidate, crop_path: Path, arm: str) -> object:
    from aiaomr.kernel.contracts import Crop, MeasureBox, MeasureTask

    box = MeasureBox(index=candidate.bar, printed=None, x0=0.0,
                     x1=float(candidate.image.shape[1]), width=float(candidate.image.shape[1]))
    reference = format_reference(candidate.reference) if arm == "with-reference" else None
    return MeasureTask(
        system=1,
        measures=[box],
        crop=Crop(
            path=str(crop_path),
            box=list(candidate.crop_box),
            kind="reread",
            px=int(candidate.image.shape[0] * candidate.image.shape[1]),
            deg=candidate.deg,
            has_clef=candidate.has_clef,
        ),
        hints={
            "measures": str(candidate.bar),
            "timeSignature": candidate.time_signature,
            "rhythmReference": reference,
            "referenceMode": "with" if arm == "with-reference" else "without",
        },
        callId=f"{arm}-{candidate.bar}",
    )


def _review_from_raw(raw: dict) -> tuple[tuple[str, int, bool], ...] | None:
    """缓存/响应 → 逐拍元组；unreadable/错误返回 None。"""
    if raw.get("errorCode"):
        return None
    reviews = raw.get("reviews") or []
    if not reviews or reviews[0].get("unreadable"):
        return None
    return tuple((beat["duration"], int(beat.get("dots", 0)), bool(beat.get("rest")))
                 for beat in reviews[0].get("beats", []))


def run_arm(
    candidates: list[Candidate],
    provider,
    out: Path,
    arm: str,
    force: bool = False,
) -> dict:
    """一条臂：抹白裁片 → 复审 → 缓存结果。返回 calls/cached/records。"""
    from aiaomr.measure.rhythm_review import PROMPT_VERSION, review_systems

    config = load_config("deepseek_flash")
    calls = cached = 0
    records: list[dict] = []
    for candidate in candidates:
        raw_path = _raw_path(out, arm, candidate.bar)
        raw = None
        if raw_path.exists() and not force:
            raw = json.loads(raw_path.read_text(encoding="utf-8"))
        if raw is not None:
            cached += 1
        else:
            crop_path = _masked_crop(candidate, out, arm)
            task = _build_task(candidate, crop_path, arm)
            result = review_systems([task], provider, config)[0]
            calls += 1
            raw = {
                "bar": candidate.bar,
                "arm": arm,
                "promptVersion": PROMPT_VERSION,
                "reference": format_reference(candidate.reference),
                "reviews": [review.model_dump() for review in result.reviews],
                "errorCode": result.errorCode.value if result.errorCode else None,
                "usage": result.usage,
            }
            raw_path.parent.mkdir(parents=True, exist_ok=True)
            raw_path.write_text(json.dumps(raw, ensure_ascii=False, indent=2),
                                encoding="utf-8")
        review = _review_from_raw(raw)
        records.append({
            "bar": candidate.bar,
            "arm": arm,
            "review": review,
            "reference": candidate.reference,
            "truth": candidate.truth_seq,
            "model_seq": candidate.model_seq,
            "unreadable": review is None,
            "errorCode": raw.get("errorCode"),
        })
    return {"arm": arm, "calls": calls, "cached": cached, "records": records}


def build_report(
    records_by_arm: dict[str, list[dict]],
    reference: dict[int, tuple],
    truth: dict[int, tuple],
) -> dict:
    """双臂评分 + 逐盒对照表（供 json/md）。"""
    arms = {arm: score_arm(records, truth, reference)
            for arm, records in records_by_arm.items()}
    rows: dict[int, dict] = {}
    for arm, records in records_by_arm.items():
        for record in records:
            row = rows.setdefault(int(record["bar"]), {
                "bar": int(record["bar"]),
                "reference": list(reference.get(int(record["bar"])) or ()),
                "truth": list(truth.get(int(record["bar"])) or ()),
                "modelSeq": list(record.get("model_seq") or ()),
                "arms": {},
            })
            review = record.get("review")
            row["arms"][arm] = list(review) if review else None
    return {
        "generatedAt": _utc_stamp(),
        "candidates": sorted(rows),
        "arms": arms,
        "rows": [rows[bar] for bar in sorted(rows)],
    }


def _write_report(report: dict, out_dir: Path, json_out: Path | None) -> tuple[Path, Path]:
    out_dir.mkdir(parents=True, exist_ok=True)
    json_path = json_out or (out_dir / f"rhythm-review-{_utc_stamp()}.json")
    json_path.parent.mkdir(parents=True, exist_ok=True)
    json_path.write_text(json.dumps(report, ensure_ascii=False, indent=2), encoding="utf-8")
    md_path = json_path.with_suffix(".md")
    lines = ["# 节奏复审实验（可疑五线谱，AD-06..AD-08）", ""]
    lines.append(f"- 生成时间（UTC）：{report['generatedAt']}")
    lines.append(f"- 候选：{len(report['candidates'])} 个 {report['candidates']}")
    lines.append("")
    lines.append("| 臂 | exact/总数 | exactRate | 照抄 | 改对 | 改错 | unreadable |")
    lines.append("|---|---|---|---|---|---|---|")
    for arm, score in report["arms"].items():
        lines.append(
            f"| {arm} | {score['exact']}/{score['total']} | {score['exactRate']} | "
            f"{score['echoes']} | {score['corrected']} | {score['broken']} | "
            f"{score['unreadable']} |")
    lines.append("")
    lines.append("| 盒 | 参考（几何） | 第一遍模型 | with-ref 复审 | without-ref 复审 | 真值 |")
    lines.append("|---|---|---|---|---|---|")
    for row in report["rows"]:
        with_ref = row["arms"].get("with-reference")
        without_ref = row["arms"].get("without-reference")
        lines.append(
            f"| {row['bar']} | {format_reference(row['reference']) or '—'} | "
            f"{format_reference(row['modelSeq']) or '—'} | "
            f"{format_reference(with_ref) if with_ref else '—'} | "
            f"{format_reference(without_ref) if without_ref else '—'} | "
            f"{format_reference(row['truth']) or '—'} |")
    md_path.write_text("\n".join(lines) + "\n", encoding="utf-8")
    return json_path, md_path


def _provider(args):
    from aiaomr.providers.registry import get_provider

    if args.provider is None:
        print("真实调用需要 --provider stub|deepseek_flash", file=sys.stderr)
        raise SystemExit(2)
    record_dir = ROOT / "out" / "rhythm-review" / "record"
    return get_provider(args.provider, api_key=args.api_key,
                        offline_dir=args.replay_dir, record_dir=record_dir)


def _cached_count(bars: list[int], out: Path, arms: tuple[str, ...]) -> int:
    total = 0
    for arm in arms:
        total += sum(1 for bar in bars if _raw_path(out, arm, bar).exists())
    return total


def _parse_args(argv: list[str] | None = None) -> argparse.Namespace:
    parser = argparse.ArgumentParser(description="可疑五线谱节奏 AI 复审实验（AD-06..AD-08）")
    parser.add_argument("--run", type=Path, default=DEFAULT_RUN)
    parser.add_argument("--truth", type=Path, default=DEFAULT_TRUTH)
    parser.add_argument("--page", type=int, default=1)
    parser.add_argument("--systems", default=None, help='只跑这些系统，如 "1-7" 或 "1-5,7"')
    parser.add_argument("--arm", choices=(*ARMS, "both"), default="both")
    parser.add_argument("--provider", default=None, choices=("stub", "deepseek_flash"))
    parser.add_argument("--replay-dir", type=Path, default=None)
    parser.add_argument("--api-key", default=None)
    parser.add_argument("--max-calls", type=int, default=32)
    parser.add_argument("--budget-yuan", type=float, default=0.08)
    parser.add_argument("--dry-run", action="store_true")
    parser.add_argument("--report-only", action="store_true")
    parser.add_argument("--force", action="store_true")
    parser.add_argument("--json-out", type=Path, default=None)
    parser.add_argument("--out-dir", type=Path, default=ROOT / "out" / "rhythm-review")
    return parser.parse_args(argv)


def main(argv: list[str] | None = None) -> int:
    args = _parse_args(argv)
    if not args.run.exists():
        print(f"run 目录不存在：{args.run}", file=sys.stderr)
        return 2
    if not args.truth.exists():
        print(f"真值文件不存在：{args.truth}", file=sys.stderr)
        return 2
    tool = _check_glyphs()
    run = tool.load_run(args.run)
    mapping = tool.display_mapping(run)
    truth = _load_truth(args.truth)
    bars = _page_bars(run, args.page, args.systems)
    # 几何读第 page 页（只读图像，不调模型）；候选只看单小节。
    geometry = build_geometry(run, truth, args.page)
    rows = build_rows(run, geometry, mapping, truth, bars)
    candidates = candidate_bars(rows)
    arms = ARMS if args.arm == "both" else (args.arm,)
    print(f"候选 {len(candidates)} 个：{candidates}")
    if args.report_only:
        reference = {int(row["bar"]): tuple(row["geomSeq"]) for row in rows
                     if row["geomSeq"]}
        truth = {int(row["bar"]): tuple(row["truthSeq"]) for row in rows
                 if row["truthSeq"]}
        model_by_bar = {int(row["bar"]): tuple(row["modelSeq"]) for row in rows}
        records_by_arm: dict[str, list[dict]] = {}
        for arm in arms:
            records: list[dict] = []
            for path in sorted((args.out_dir / "raw" / arm).glob("*.json")):
                raw = json.loads(path.read_text(encoding="utf-8"))
                bar = int(raw.get("bar", path.stem))
                review = _review_from_raw(raw)
                records.append({
                    "bar": bar,
                    "arm": arm,
                    "review": review,
                    "reference": reference.get(bar),
                    "truth": truth.get(bar),
                    "model_seq": model_by_bar.get(bar, ()),
                    "unreadable": review is None,
                    "errorCode": raw.get("errorCode"),
                })
            records_by_arm[arm] = records
        if not any(records_by_arm.values()):
            print("没有可重建的缓存（先跑一次真实复审）。", file=sys.stderr)
            return 2
        report = build_report(records_by_arm, reference, truth)
        json_path, md_path = _write_report(report, args.out_dir, args.json_out)
        print(f"报告：{json_path}")
        print(f"报告：{md_path}")
        return 0
    pending = len(candidates) * len(arms) - _cached_count(candidates, args.out_dir, arms)
    print(f"臂：{arms}；待调用 {pending} 次，预计成本 RMB {estimate_cost(pending)}")
    _budget_guard(pending, args.max_calls, args.budget_yuan)
    if args.dry_run:
        print("dry-run：不调用模型。")
        return 0
    provider = _provider(args)
    candidates_full = _candidates_from_rows(run, rows, geometry, mapping)
    pending = len(candidates_full) * len(arms) - _cached_count(
        [candidate.bar for candidate in candidates_full], args.out_dir, arms)
    _budget_guard(pending, args.max_calls, args.budget_yuan)
    reference = {candidate.bar: candidate.reference for candidate in candidates_full}
    truth = {candidate.bar: candidate.truth_seq for candidate in candidates_full}
    records_by_arm = {
        arm: run_arm(candidates_full, provider, args.out_dir, arm, force=args.force)["records"]
        for arm in arms
    }
    report = build_report(records_by_arm, reference, truth)
    json_path, md_path = _write_report(report, args.out_dir, args.json_out)
    for arm, score in report["arms"].items():
        print(f"{arm}: exact {score['exact']}/{score['total']}、照抄 {score['echoes']}、"
              f"改对 {score['corrected']}、改错 {score['broken']}、"
              f"unreadable {score['unreadable']}")
    print(f"报告：{json_path}")
    print(f"报告：{md_path}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
