"""从 truth dump 派生 key 模式关系 GT（tab-note / chord-member / tie）。

输入是 `tools/scores.py dump` 的 JSON（`tools/dump.mjs` 产物），输出 GT v1 JSON
（字段见 `docs/annotation-protocol.md`）。只写机械可得的边：bbox 视觉关系
（head-stem/stem-beam/beam-group/flag-stem/rest-tab/dot-attach）只能人工标注，
不在本工具范围；truth 不可用、缺字段或 tie 配不上时明确报错或记 unresolved，不硬造。
顶层 `scope` 写 `{measures, edgeTypes, complete: true}`：edgeTypes 只列实际派生出的类型。

用法：
    .venv/Scripts/python.exe tools/relation_gt.py --dump <dump.json> --out <gt.json> \
        --corpus <名> --source <truth.gp5|.gp> [--measures 1-51] [--split heldout]
"""

from __future__ import annotations

import argparse
import hashlib
import json
import os
import re
import sys
import tempfile
from pathlib import Path

VERSION = 1
RULE_VERSION = "key-1"
SAMPLE_TARGET = 30
NODE_KINDS = ("head", "tab_block", "chord")
EDGE_TYPES = ("tab-note", "chord-member", "tie")
CHORD_MEMBER_REASON = (
    f"truth 中同 onset 多音组为 0；key 模式无法派生，需含和弦的页人工 bbox 标注（目标 ≥{SAMPLE_TARGET} 组）"
)
ADJUDICATION = "机械派生（truth GP5 key 模式），未经双人标注与裁决"


def _sha256(path: Path) -> str:
    digest = hashlib.sha256()
    with open(path, "rb") as handle:
        for chunk in iter(lambda: handle.read(1 << 20), b""):
            digest.update(chunk)
    return digest.hexdigest()


def _parse_measures(spec: str | None) -> list[tuple[int, int]] | None:
    """把 "1-51" / "1,3-5" 解析成闭区间列表；None 表示全曲。"""
    if spec is None:
        return None
    ranges = []
    for part in spec.split(","):
        text = part.strip()
        match = re.fullmatch(r"(\d+)(?:-(\d+))?", text)
        if match is None:
            raise ValueError(f'格式应为 "1-51" 或 "1,3-5"，收到 {text!r}')
        start = int(match.group(1))
        end = int(match.group(2) or start)
        if start < 1 or end < start:
            raise ValueError(f"范围非法：{text}")
        ranges.append((start, end))
    return ranges


def _in_scope(measure_index: int, ranges: list[tuple[int, int]] | None) -> bool:
    return ranges is None or any(start <= measure_index <= end for start, end in ranges)


def _load_dump(path: Path) -> dict:
    try:
        with open(path, encoding="utf-8") as handle:
            dump = json.load(handle)
    except OSError as exc:
        raise ValueError(f"读不到 truth dump {path.as_posix()}：{exc}") from exc
    except json.JSONDecodeError as exc:
        raise ValueError(f"truth dump 不是合法 JSON {path.as_posix()}：{exc}") from exc
    if not isinstance(dump, dict):
        raise ValueError(f"truth dump 顶层必须是对象：{path.as_posix()}")
    if not dump.get("available"):
        reason = dump.get("error") or "未知原因"
        raise ValueError(f"truth dump 不可用（available=false）：{reason}")
    if not isinstance(dump.get("measures"), list):
        raise ValueError(f"truth dump 缺 measures 数组：{path.as_posix()}")
    return dump


def _note_key(measure: int, beat: int, string: int, fret: int) -> dict:
    return {"measure": measure, "beat": beat, "string": string, "fret": fret}


def _derive(dump: dict, ranges: list[tuple[int, int]] | None):
    """按 measure/beat 顺序遍历 truth，返回节点、边、样本量、未解决项与 scope。"""
    nodes: list[dict] = []
    tab_edges: list[dict] = []
    chord_edges: list[dict] = []
    tie_edges: list[dict] = []
    unresolved: list[dict] = []
    pending: dict[int, list[tuple[str, int, int, int | None]]] = {}
    samples = {
        "measures": 0, "beats": 0, "rests": 0, "notes": 0,
        "dottedBeats": 0, "chordOnsets": 0, "tiePairs": 0,
    }
    durations: dict[str, int] = {}
    head_count = block_count = chord_count = 0
    scope: list[int] = []
    for ordinal, measure in enumerate(dump["measures"], 1):
        measure_index = int(measure.get("index", ordinal))
        if not _in_scope(measure_index, ranges):
            continue
        samples["measures"] += 1
        scope = [scope[0], measure_index] if scope else [measure_index, measure_index]
        for beat_ordinal, beat in enumerate(measure.get("beats") or [], 1):
            samples["beats"] += 1
            dotted = bool(beat.get("dots"))
            if beat.get("rest"):
                samples["rests"] += 1
                if dotted:
                    samples["dottedBeats"] += 1
                continue
            if dotted:
                samples["dottedBeats"] += 1
            raw_notes = beat.get("notes") or []
            notes = sorted(
                (note for note in raw_notes
                 if note.get("string") is not None and note.get("fret") is not None),
                key=lambda note: (note["string"], note["fret"]),
            )
            if len(notes) < len(raw_notes):
                unresolved.append({
                    "reason": "note_missing_string_fret",
                    "measure": measure_index, "beat": beat_ordinal,
                })
            head_ids = []
            for note in notes:
                head_count += 1
                head_id = f"h{head_count}"
                key = _note_key(measure_index, beat_ordinal, note["string"], note["fret"])
                nodes.append({"id": head_id, "kind": "head", "key": key})
                block_count += 1
                block_id = f"t{block_count}"
                nodes.append({"id": block_id, "kind": "tab_block", "key": dict(key)})
                tab_edges.append({
                    "edge_type": "tab-note", "source_id": block_id,
                    "target_id": head_id, "status": "support", "decision": None,
                })
                head_ids.append(head_id)
                samples["notes"] += 1
                duration = str(beat.get("duration", "?"))
                durations[duration] = durations.get(duration, 0) + 1
                _match_tie(note, head_id, measure_index, beat_ordinal, pending,
                           tie_edges, unresolved, samples)
            if len(notes) >= 2:
                chord_count += 1
                chord_id = f"c{chord_count}"
                nodes.append({
                    "id": chord_id, "kind": "chord",
                    "key": {"measure": measure_index, "beat": beat_ordinal,
                            "string": None, "fret": None},
                })
                for head_id in head_ids:
                    chord_edges.append({
                        "edge_type": "chord-member", "source_id": head_id,
                        "target_id": chord_id, "status": "support", "decision": None,
                    })
                samples["chordOnsets"] += 1
    for string, stack in pending.items():
        for _, measure_index, beat_ordinal, fret in stack:
            unresolved.append({
                "reason": "tie_origin_without_destination",
                "measure": measure_index, "beat": beat_ordinal,
                "string": string, "fret": fret,
            })
    samples["notesByDuration"] = {
        key: durations[key]
        for key in sorted(durations, key=lambda item: (item == "?", item))
    }
    edges = tab_edges + chord_edges + tie_edges
    return nodes, edges, samples, unresolved, scope


def _match_tie(note: dict, head_id: str, measure_index: int, beat_ordinal: int,
               pending: dict, tie_edges: list[dict], unresolved: list[dict], samples: dict) -> None:
    """同弦 LIFO 配对 tie 起止；配不上记 unresolved，不造边。"""
    string = note["string"]
    if note.get("tie"):
        pending.setdefault(string, []).append(
            (head_id, measure_index, beat_ordinal, note.get("fret")))
    if not note.get("tieFromPrevious"):
        return
    stack = pending.get(string) or []
    if stack:
        origin_id = stack.pop()[0]
        tie_edges.append({
            "edge_type": "tie", "source_id": origin_id, "target_id": head_id,
            "status": "support", "decision": None,
        })
        samples["tiePairs"] += 1
    else:
        unresolved.append({
            "reason": "tie_destination_without_origin",
            "measure": measure_index, "beat": beat_ordinal,
            "string": string, "fret": note.get("fret"),
        })


def _counts(nodes: list[dict], edges: list[dict]) -> dict:
    node_counts = {kind: 0 for kind in NODE_KINDS}
    edge_counts = {edge_type: 0 for edge_type in EDGE_TYPES}
    for node in nodes:
        node_counts[node["kind"]] = node_counts.get(node["kind"], 0) + 1
    for edge in edges:
        edge_counts[edge["edge_type"]] = edge_counts.get(edge["edge_type"], 0) + 1
    return {"nodes": node_counts, "edges": edge_counts}


def build_gt(dump: dict, *, corpus: str, split: str, ranges: list[tuple[int, int]] | None,
             source_path: Path, dump_path: Path) -> dict:
    """把 truth dump 变成 GT v1 对象（纯函数，便于测试与复用）。"""
    nodes, edges, samples, unresolved, scope = _derive(dump, ranges)
    counts = _counts(nodes, edges)
    # scope.edgeTypes 只列实际派生出的类型；0 条的类型进 degraded，避免检测侧被算成全 FP。
    edge_types = [edge_type for edge_type in EDGE_TYPES if counts["edges"][edge_type] > 0]
    degraded = []
    if counts["edges"]["chord-member"] == 0:
        degraded.append({
            "edge_type": "chord-member", "count": 0, "reason": CHORD_MEMBER_REASON,
        })
    return {
        "version": VERSION,
        "corpus": corpus,
        "mode": "key",
        "split": split,
        "scope": {"measures": scope, "edgeTypes": edge_types, "complete": True},
        "source": {
            "kind": "truth_gp5",
            "path": source_path.as_posix(),
            "sha256": _sha256(source_path),
            "dumpPath": dump_path.as_posix(),
            "dumpSha256": _sha256(dump_path),
            "derivedBy": "tools/relation_gt.py",
            "ruleVersion": RULE_VERSION,
        },
        "nodes": nodes,
        "edges": edges,
        "counts": counts,
        "samples": samples,
        "degraded": degraded,
        "unresolved": unresolved,
        "annotation": {"annotators": [], "adjudication": ADJUDICATION, "iaa": None},
    }


def _dump_lines(data: dict) -> str:
    """单个 JSON 对象，但每个节点/边占一行：便于人工 diff 与逐行校验。"""
    header = json.dumps(
        {key: value for key, value in data.items() if key not in ("nodes", "edges")},
        ensure_ascii=False, separators=(",", ":"),
    )
    pieces = [header[:-1]]
    for key in ("nodes", "edges"):
        items = data[key]
        body = ",\n".join(
            json.dumps(item, ensure_ascii=False, separators=(",", ":")) for item in items)
        pieces.append(f',"{key}":[' + body + "]" if items else f',"{key}":[]')
    return "".join(pieces) + "}\n"


def _write_json(path: Path, data: dict) -> None:
    """JSON 先写同目录临时文件再改名（红线：不留半成品）。"""
    path.parent.mkdir(parents=True, exist_ok=True)
    handle_fd, temp_name = tempfile.mkstemp(
        dir=str(path.parent), prefix=f"{path.name}.", suffix=".tmp")
    try:
        with os.fdopen(handle_fd, "w", encoding="utf-8", newline="\n") as handle:
            handle.write(_dump_lines(data))
        os.replace(temp_name, path)
    except BaseException:
        Path(temp_name).unlink(missing_ok=True)
        raise


def _build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        description="从 truth dump 派生 key 模式关系 GT（tab-note/chord-member/tie）。")
    parser.add_argument("--dump", required=True, help="tools/scores.py dump 输出的 JSON")
    parser.add_argument("--out", required=True, help="GT JSON 输出路径")
    parser.add_argument("--corpus", required=True, help="GT 语料名，写进 artifact")
    parser.add_argument("--source", required=True, help="dump 来源的 .gp/.gp5，用于 sha256")
    parser.add_argument("--measures", default=None, help='可选小节范围，如 "1-51"')
    parser.add_argument("--split", default="heldout", choices=["train", "val", "heldout"])
    return parser


def main(argv: list[str] | None = None) -> int:
    args = _build_parser().parse_args(argv)
    try:
        ranges = _parse_measures(args.measures)
    except ValueError as exc:
        print(f"错误：--measures {exc}", file=sys.stderr)
        return 2
    dump_path = Path(args.dump)
    source_path = Path(args.source)
    out_path = Path(args.out)
    try:
        dump = _load_dump(dump_path)
        if not source_path.is_file():
            raise ValueError(f"source 文件不存在：{source_path.as_posix()}")
    except (OSError, ValueError) as exc:
        print(f"错误：{exc}", file=sys.stderr)
        return 2
    gt = build_gt(dump, corpus=args.corpus, split=args.split, ranges=ranges,
                  source_path=source_path, dump_path=dump_path)
    _write_json(out_path, gt)
    counts = gt["counts"]
    nodes_total = sum(counts["nodes"].values())
    edges_total = sum(counts["edges"].values())
    print(f"已派生 {gt['corpus']}：{nodes_total} 个节点 / {edges_total} 条边 → {out_path.as_posix()}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
