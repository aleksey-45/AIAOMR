#!/usr/bin/env python3
"""Decouple 回归工具：把一次 assessment 的 review + report 规范化成可对比清单。

用法：
  python tools/assessment/normalize_artifacts.py \
      --review out/baseline_review --report out/assessment/report.json \
      --out out/baseline_manifest.json
  python tools/assessment/normalize_artifacts.py \
      --review out/check_review --report out/assessment/report.json \
      --compare out/baseline_manifest.json

只依赖 Python 标准库。允许的差异只有时间/耗时/绝对路径；其它差异退出码 1。
"""
from __future__ import annotations

import argparse
import hashlib
import json
import sys
from pathlib import Path
from typing import Any

ROOT = Path(__file__).resolve().parents[2]

# 这些键在时间/环境/路径相关字段里，比较前统一删除或置零。
DROP_KEYS = {
    "generated_at", "run", "timezone", "exe",
    # 运行路径/命令属于环境信息，拆分对比时允许不同：
    "review_root", "review_dir", "out_dir", "command",
}
ZERO_KEYS = {"duration_ms", "durationMs"}


def normalize_json(value: Any) -> Any:
    if isinstance(value, dict):
        out: dict[str, Any] = {}
        for key in sorted(value):
            if key in DROP_KEYS:
                continue
            item = value[key]
            if key in ZERO_KEYS:
                out[key] = 0
            else:
                out[key] = normalize_json(item)
        return out
    if isinstance(value, list):
        return [normalize_json(item) for item in value]
    return value


def json_digest(value: Any) -> str:
    text = json.dumps(normalize_json(value), sort_keys=True, separators=(",", ":"),
                      ensure_ascii=False)
    return hashlib.sha256(text.encode("utf-8")).hexdigest()


def sha256_file(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as handle:
        for block in iter(lambda: handle.read(1 << 20), b""):
            digest.update(block)
    return digest.hexdigest()


def load_json(path: Path) -> Any:
    return json.loads(path.read_text(encoding="utf-8"))


def collect(review_root: Path, report_path: Path) -> dict[str, Any]:
    files: dict[str, str] = {}
    json_digests: dict[str, str] = {}
    if review_root.is_dir():
        for path in sorted(p for p in review_root.rglob("*") if p.is_file()):
            rel = path.relative_to(review_root).as_posix()
            if path.suffix.lower() == ".json":
                json_digests[rel] = json_digest(load_json(path))
            else:
                files[rel] = sha256_file(path)
    report = load_json(report_path) if report_path.is_file() else None
    report_normalized = normalize_json(report) if report is not None else None
    return {
        "schema_version": 1,
        "review_files": files,
        "review_json": json_digests,
        "report": report_normalized,
        "report_sha256": json_digest(report) if report is not None else None,
    }


def diff_manifest(baseline: dict[str, Any], current: dict[str, Any]) -> list[str]:
    problems: list[str] = []
    for section in ("review_files", "review_json"):
        base = baseline.get(section, {})
        now = current.get(section, {})
        for rel in sorted(set(base) - set(now)):
            problems.append(f"{section}: missing {rel}")
        for rel in sorted(set(now) - set(base)):
            problems.append(f"{section}: extra {rel}")
        for rel in sorted(set(base) & set(now)):
            if base[rel] != now[rel]:
                problems.append(f"{section}: changed {rel}")
    if baseline.get("report_sha256") != current.get("report_sha256"):
        problems.append("report: normalized content changed")
    return problems


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="normalize assessment artifacts for decouple diff")
    parser.add_argument("--review", required=True, help="review root to collect")
    parser.add_argument("--report", required=True, help="assessment report.json")
    parser.add_argument("--out", help="write manifest to this path")
    parser.add_argument("--compare", help="baseline manifest to compare against")
    args = parser.parse_args(argv)

    review_root = Path(args.review)
    report_path = Path(args.report)
    if not review_root.is_dir():
        print(f"review root not found: {review_root}", file=sys.stderr)
        return 2
    if not report_path.is_file():
        print(f"report not found: {report_path}", file=sys.stderr)
        return 2

    current = collect(review_root, report_path)
    if args.out:
        out = Path(args.out)
        out.parent.mkdir(parents=True, exist_ok=True)
        out.write_text(json.dumps(current, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
        print(f"manifest: {out}")

    if args.compare:
        baseline = json.loads(Path(args.compare).read_text(encoding="utf-8"))
        problems = diff_manifest(baseline, current)
        if problems:
            print(f"DIFF: {len(problems)} problem(s) vs {args.compare}", file=sys.stderr)
            for problem in problems:
                print(f"  {problem}", file=sys.stderr)
            return 1
        print(f"OK: no differences vs {args.compare}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
