"""关系指标工具（dev-only）：检测图 nodes+edges JSON + 关系 GT → relations-{corpus}.json。

严格 `json.loads`；输出 UTF-8 非转义、先写临时文件再改名；stdout 只打一行摘要 JSON。
`--internal` 不需要 GT，只报内部自洽率；产物写 `--out` 指定路径。

用法：
    .venv/Scripts/python.exe tools/relation_metrics.py --detect detect.json --gt gt.json \
        --out relations-hanabi.json
    .venv/Scripts/python.exe tools/relation_metrics.py --detect detect.json \
        --out relations-internal.json --internal
"""

from __future__ import annotations

import argparse
import hashlib
import json
import sys
from datetime import datetime, timezone
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
if str(ROOT / "src") not in sys.path:
    sys.path.insert(0, str(ROOT / "src"))

from aiaomr.score.metrics import evaluate_relations  # noqa: E402

USAGE = "用法：python tools/relation_metrics.py --detect <detect.json> [--gt <gt.json>] --out <out.json> [--internal]"


def _sha256(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def _load_json(path: str, label: str) -> dict:
    try:
        payload = json.loads(Path(path).read_text(encoding="utf-8"))
    except json.JSONDecodeError as exc:
        raise ValueError(f"{label} 不是合法 JSON：{path}（{exc}）") from exc
    if not isinstance(payload, dict):
        raise ValueError(f"{label} 顶层必须是对象：{path}")
    return payload


def _normalise_graph(payload: dict, label: str) -> dict:
    """接受扁平 nodes/edges，或 structure dump 的页级 `systems:[{nodes,edges}]` 包装。"""
    if isinstance(payload.get("nodes"), list) or isinstance(payload.get("edges"), list):
        flattened = dict(payload)
        flattened["nodes"] = payload.get("nodes") or []
        flattened["edges"] = payload.get("edges") or []
        return flattened
    systems = payload.get("systems")
    if not isinstance(systems, list):
        raise ValueError(f"{label} 既没有 nodes/edges，也不是 systems 页级结构")
    nodes: list[dict] = []
    edges: list[dict] = []
    for index, system in enumerate(systems):
        if not isinstance(system, dict):
            raise ValueError(f"{label}.systems[{index}] 必须是对象")
        system_id = system.get("system", index + 1)
        prefix = f"sys{system_id}:"
        id_map: dict[str, str] = {}
        for node in system.get("nodes") or []:
            if not isinstance(node, dict) or "id" not in node:
                raise ValueError(f"{label}.systems[{index}] 节点缺 id")
            mapped_id = f"{prefix}{node['id']}"
            id_map.setdefault(str(node["id"]), mapped_id)
            nodes.append({**node, "id": mapped_id, "system": system_id})
        for edge in system.get("edges") or []:
            if not isinstance(edge, dict):
                raise ValueError(f"{label}.systems[{index}] 关系边必须是对象")
            source_id = id_map.get(str(edge.get("source_id")))
            target_id = id_map.get(str(edge.get("target_id")))
            if source_id is None or target_id is None:
                raise ValueError(f"{label}.systems[{index}] 关系边引用了不存在的节点")
            edges.append({**edge, "source_id": source_id, "target_id": target_id})
    flattened = dict(payload)
    flattened["nodes"] = nodes
    flattened["edges"] = edges
    return flattened


def _write_json_atomic(path: Path, payload: dict) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    temporary = path.with_name(path.name + ".tmp")
    temporary.write_text(json.dumps(payload, ensure_ascii=False, indent=1), encoding="utf-8")
    temporary.replace(path)


def _parse_args(argv):
    parser = argparse.ArgumentParser(prog="tools/relation_metrics.py", description=__doc__)
    parser.add_argument("--detect", required=True, help="检测方 nodes+edges JSON")
    parser.add_argument("--gt", help="关系 GT JSON（人工标注或 truth 派生）")
    parser.add_argument("--out", required=True, help="artifact 输出路径 relations-{corpus}.json")
    parser.add_argument("--internal", action="store_true", help="无 GT：只报内部自洽率")
    parser.add_argument("--corpus", help="语料名（缺省取 GT/detect 的 corpus 字段或文件名）")
    parser.add_argument("--match-mode", choices=("auto", "bbox", "key"), default="auto",
                        help="节点匹配模式；auto=两侧节点全部带 key 才走 key")
    return parser.parse_args(argv)


def _detect_corpus(name, detect: dict, gt: dict | None, detect_path: str) -> str:
    if name:
        return name
    if gt and gt.get("corpus"):
        return str(gt["corpus"])
    if detect.get("corpus"):
        return str(detect["corpus"])
    return Path(detect_path).stem


def main(argv: list[str] | None = None) -> int:
    try:
        args = _parse_args(argv)
    except SystemExit as exc:
        return int(exc.code or 0)
    if args.internal and args.gt:
        print("错误：--internal 与 --gt 互斥", file=sys.stderr)
        return 2
    if not args.internal and not args.gt:
        print(f"错误：需要 --gt，或用 --internal 只报内部自洽率\n{USAGE}", file=sys.stderr)
        return 2
    try:
        detect_path = Path(args.detect)
        detect = _normalise_graph(_load_json(args.detect, "--detect"), "--detect")
        gt_path = None if args.internal else Path(args.gt)
        gt = None if gt_path is None else _normalise_graph(
            _load_json(args.gt, "--gt"), "--gt")
        corpus = _detect_corpus(args.corpus, detect, gt, args.detect)
        source = {"inputSha256": _sha256(detect_path),
                  "codeState": detect.get("codeState"),
                  "cacheVersions": detect.get("cacheVersions"),
                  "generatedAt": datetime.now(timezone.utc).isoformat(timespec="milliseconds")}
        gt_source = None if gt_path is None else {
            "path": str(gt_path), "sha256": _sha256(gt_path)}
        artifact = evaluate_relations(detect, gt, match_mode=args.match_mode, corpus=corpus,
                                      source=source, gt_source=gt_source)
    except (OSError, ValueError, TypeError) as exc:
        print(f"错误：{exc}", file=sys.stderr)
        return 2
    try:
        _write_json_atomic(Path(args.out), artifact)
    except OSError as exc:
        print(f"错误：写入 {args.out} 失败（{exc}）", file=sys.stderr)
        return 2
    summary = {"mode": artifact["mode"], "corpus": artifact["corpus"],
               "out": str(Path(args.out)),
               "thresholdPoints": len(artifact.get("thresholds", []))}
    print(json.dumps(summary, ensure_ascii=False))
    return 0


if __name__ == "__main__":
    sys.exit(main())
