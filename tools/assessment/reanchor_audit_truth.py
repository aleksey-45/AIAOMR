"""一次性迁移：把 audit_truth 的 cell/bbox 重新锚定到新的 fixed dump。

原因：purify/skeleton 行序/切格变化后，truth 的 `cell` 索引对应的 measure 内容可能不同
（旧 truth 绑定旧 dump），直接用旧索引会制造假 FN。本脚本按 measure 裁片内容（sha256 精确匹配 →
letterbox NCC 内容匹配 → system/printed 位置映射）把 annotation 迁移到新 dump，并写入
`measure_crop_sha256` / `anchor_confidence` / `anchor_lost`，同时更新 sampled_cells。

用法（生成物/truth 更新，不 commit）：
    .venv/Scripts/python.exe tools/assessment/reanchor_audit_truth.py \
        --old-root build/tmp/eval_fixed --new-root build/tmp/eval_m4 \
        --report build/tmp/reanchor/report.json
    `--unit da_shi_sui_xiong_kou` 可只迁移一个单元；`--dry-run` 只输出报告不改 truth。

匹配口径：
1. full crop PNG sha256 完全相同 → confidence 1.0（method=sha256）；
2. tab.png sha256 相同 → 0.999；
3. full crop 灰度 letterbox resize(64x64) NCC top1 ≥ 0.92 → confidence=NCC（method=content）；
4. old system → new system 映射（printed 首格 + 系统内格数；再用邻接偏移推断无 printed 系统），
   系统内按 cell 位置映射，且 note 序列一致或 NCC≥0.85 → confidence≈0.9（method=system）；
5. 都不行 → annotation 记 anchor_lost（保留旧 cell/bbox，不静默丢弃）。

bbox 映射：新旧 crop 尺寸相同则原 bbox 不变；不同则按 (new_w/old_w, new_h/old_h) 缩放并
clamp 到新 crop 范围；缩放比写入 annotation `anchor_scale`。
"""
from __future__ import annotations

import argparse
import hashlib
import itertools
import json
import sys
from pathlib import Path
from typing import Any

import numpy as np
from PIL import Image

ROOT = Path(__file__).resolve().parents[2]
SIG_BOX = 64
CONTENT_THRESHOLD = 0.92

TRUTH_PATHS = {
    "da_shi_sui_xiong_kou": "assessment/V/da_shi_sui_xiong_kou/truth/audit_truth.json",
    "hanabi": "assessment/V/hanabi/truth/audit_truth.json",
    "kletka": "assessment/P/kletka/truth/audit_truth.json",
    "stay_with_me": "assessment/V/stay_with_me/truth/audit_truth.json",
    "yuai": "assessment/V/yuai/truth/audit_truth.json",
}
UNIT_CLASS = {"da_shi_sui_xiong_kou": "V", "hanabi": "V", "kletka": "P",
              "stay_with_me": "V", "yuai": "V"}


def sha256_file(path: Path) -> str:
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def cell_of_crop(path: Path) -> int:
    return int(path.name.split("_")[1].split(".")[0])


def crop_path(dump: Path, cell: int, kind: str = "crop") -> Path:
    return dump / "skeleton" / f"measure_{cell}.{kind}.png"


def load_signature(path: Path, box: int = SIG_BOX) -> np.ndarray | None:
    """灰度 letterbox 到 box×box 后零均值/单位范数，避免宽高比变化造成 NCC 失真。"""
    try:
        image = Image.open(path).convert("L")
    except OSError:
        return None
    width, height = image.size
    scale = box / max(width, height)
    size = (max(1, round(width * scale)), max(1, round(height * scale)))
    image = image.resize(size, Image.BILINEAR)
    canvas = Image.new("L", (box, box), 255)
    canvas.paste(image, ((box - size[0]) // 2, (box - size[1]) // 2))
    array = np.asarray(canvas, dtype=np.float32)
    array -= array.mean()
    norm = float(np.linalg.norm(array))
    return array / norm if norm > 0 else None


def crop_size(path: Path) -> tuple[int, int] | None:
    try:
        with Image.open(path) as image:
            return image.size
    except OSError:
        return None


class DumpIndex:
    """新/旧 dump 的 cell 描述：crop sha、尺寸、系统、printed、note 序列、signature/系统映射。"""

    def __init__(self, dump: Path, unit: str) -> None:
        self.dump = Path(dump)
        self.unit = unit
        skeleton = self.dump / "skeleton" / "skeleton.json"
        measure = self.dump / "measure" / "measure.json"
        if not skeleton.is_file() or not measure.is_file():
            raise SystemExit(f"dump 缺 skeleton/measure: {self.dump}")
        skeleton_data = json.loads(skeleton.read_text(encoding="utf-8"))
        measure_data = json.loads(measure.read_text(encoding="utf-8"))
        self.measure_cells = {int(item["index"]): item
                              for item in measure_data.get("measures") or []}
        self.rows: dict[int, dict[str, Any]] = {}
        for item in skeleton_data.get("measures") or []:
            cell = int(item["index"])
            self.rows[cell] = {
                "index": cell,
                "system": int(item.get("system", 0)),
                "printed": int(item.get("printed", 0) or 0),
                "crop": self.dump / "skeleton" / f"measure_{cell}.crop.png",
            }
        self.sha: dict[int, str] = {}
        self.tab_sha: dict[int, str] = {}
        for cell in self.rows:
            crop = self.rows[cell]["crop"]
            if crop.is_file():
                self.sha[cell] = sha256_file(crop)
            tab = self.dump / "skeleton" / f"measure_{cell}.tab.png"
            if tab.is_file():
                self.tab_sha[cell] = sha256_file(tab)
        self.sha_to_cells: dict[str, list[int]] = {}
        for cell, digest in self.sha.items():
            self.sha_to_cells.setdefault(digest, []).append(cell)
        self._signatures: dict[int, np.ndarray] = {}
        self.note_seq = {cell: self._notes(cell) for cell in self.rows}
        self.systems: dict[int, list[int]] = {}
        for cell, row in self.rows.items():
            self.systems.setdefault(int(row["system"]), []).append(cell)
        for system in self.systems:
            self.systems[system].sort()

    def _notes(self, cell: int) -> tuple:
        columns = (self.measure_cells.get(cell) or {}).get("columns") or []
        return tuple((int(note.get("string", 0)), int(note.get("fret", 0)),
                      bool(note.get("tied")))
                     for column in columns for note in (column.get("notes") or []))

    def signature(self, cell: int) -> np.ndarray | None:
        if cell not in self._signatures:
            self._signatures[cell] = load_signature(self.rows[cell]["crop"])
        return self._signatures[cell]

    def first_printed(self) -> dict[int, int]:
        return {system: int(self.rows[cells[0]]["printed"])
                for system, cells in self.systems.items()
                if int(self.rows[cells[0]]["printed"]) > 0}


def build_system_map(old: DumpIndex, new: DumpIndex) -> dict[int, int]:
    """old system -> new system（printed 首格 + 系统内格数唯一；再用邻接偏移补齐）。"""
    old_printed = old.first_printed()
    new_printed: dict[int, list[int]] = {}
    for system, printed in new.first_printed().items():
        new_printed.setdefault(printed, []).append(system)
    mapping: dict[int, int] = {}
    for old_system, printed in sorted(old_printed.items()):
        candidates = [system for system in new_printed.get(printed, [])
                      if len(new.systems[system]) == len(old.systems[old_system])]
        if len(candidates) == 1:
            mapping[old_system] = candidates[0]
    # 邻接偏移：在已映射系统之间，若 old/new 系统序号偏移一致且格数相同则补齐。
    mapped = sorted(mapping.items())
    for left, right in itertools.pairwise(mapped):
        old_left, new_left = left
        old_right, new_right = right
        if old_right - old_left != new_right - new_left:
            continue
        for old_system in range(old_left + 1, old_right):
            new_system = new_left + (old_system - old_left)
            if new_system in new.systems \
                    and len(new.systems[new_system]) == len(old.systems[old_system]):
                mapping[old_system] = new_system
    return mapping


def match_cell(old: DumpIndex, new: DumpIndex, old_cell: int,
               system_map: dict[int, int]) -> tuple[int | None, float, str, str]:
    """返回 (new_cell, confidence, method, detail)；失败 new_cell=None，method=lost。"""
    old_sha = old.sha.get(old_cell)
    if old_sha:
        candidates = new.sha_to_cells.get(old_sha) or []
        if candidates:
            if old_cell in candidates:
                chosen = old_cell
            else:
                chosen = min(candidates)
            return chosen, 1.0, "sha256", "full crop 逐字节一致"
    # 内容匹配（letterbox NCC），要求 top1 足够高且与 top2 有间隔
    old_sig = old.signature(old_cell)
    scored: list[tuple[float, int]] = []
    if old_sig is not None:
        for cell in new.rows:
            signature = new.signature(cell)
            if signature is None:
                continue
            scored.append((float(np.sum(old_sig * signature)), cell))
    scored.sort(reverse=True)
    best = scored[0] if scored else (0.0, -1)
    second = scored[1] if len(scored) > 1 else (0.0, -1)
    if best[1] >= 0 and best[0] >= CONTENT_THRESHOLD:
        margin = best[0] - second[0]
        if margin >= 0.02 or best[0] >= 0.99:
            return best[1], round(best[0], 4), "content", \
                f"NCC={best[0]:.4f} (top2={second[0]:.4f})"
    # system/printed 位置映射：同系统、同位置、内容一致才接受
    old_system = int(old.rows[old_cell]["system"])
    new_system = system_map.get(old_system)
    if new_system is not None:
        old_cells = old.systems[old_system]
        new_cells = new.systems[new_system]
        if len(old_cells) == len(new_cells):
            position = old_cells.index(old_cell)
            candidate = new_cells[position]
        else:
            candidate = None
        if candidate is not None:
            old_notes = old.note_seq.get(old_cell)
            if old_notes and old_notes == new.note_seq.get(candidate):
                return candidate, 0.9, "system", \
                    f"system {old_system}->{new_system} 位置 {position} + note 序列一致"
            old_signature = old.signature(old_cell)
            candidate_signature = new.signature(candidate)
            if old_signature is not None and candidate_signature is not None:
                score = float(np.sum(old_signature * candidate_signature))
                if score >= 0.85:
                    return candidate, round(min(0.9, score), 4), "system", \
                        f"system {old_system}->{new_system} 位置 {position} + NCC={score:.4f}"
    return None, round(best[0], 4), "lost", \
        f"无匹配（best NCC={best[0]:.4f} @ cell {best[1]}）"


def scale_bbox(bbox: list[int], old_size: tuple[int, int],
               new_size: tuple[int, int]) -> tuple[list[int], tuple[float, float]]:
    old_w, old_h = old_size
    new_w, new_h = new_size
    if (old_w, old_h) == (new_w, new_h):
        return [int(value) for value in bbox], (1.0, 1.0)
    sx = new_w / float(old_w) if old_w else 1.0
    sy = new_h / float(old_h) if old_h else 1.0
    scaled = [round(int(bbox[i]) * (sx if i % 2 == 0 else sy)) for i in range(4)]
    scaled[0] = max(0, min(new_w, scaled[0]))
    scaled[2] = max(0, min(new_w, scaled[2]))
    scaled[1] = max(0, min(new_h, scaled[1]))
    scaled[3] = max(0, min(new_h, scaled[3]))
    return scaled, (round(sx, 4), round(sy, 4))


def reanchor_truth(truth_path: Path, old: DumpIndex, new: DumpIndex) -> dict[str, Any]:
    truth = json.loads(truth_path.read_text(encoding="utf-8"))
    old_truth_sha = sha256_file(truth_path)
    system_map = build_system_map(old, new)
    # 旧 cell -> (new_cell, confidence, method, detail)，同一 cell 只算一次
    cell_cache: dict[int, tuple[int | None, float, str, str]] = {}

    def match(old_cell: int):
        if old_cell not in cell_cache:
            cell_cache[old_cell] = match_cell(old, new, old_cell, system_map)
        return cell_cache[old_cell]

    decisions: list[dict[str, Any]] = []
    method_counts: dict[str, int] = {}
    lost_annotations = 0
    annotations = truth.get("annotations") or []
    for annotation in annotations:
        old_cell = int(annotation["cell"])
        new_cell, confidence, method, detail = match(old_cell)
        method_counts[method] = method_counts.get(method, 0) + 1
        old_crop = crop_path(old.dump, old_cell)
        old_size = crop_size(old_crop)
        record = {"old_cell": old_cell, "new_cell": new_cell, "method": method,
                  "confidence": confidence, "detail": detail,
                  "label": annotation.get("label")}
        decisions.append(record)
        if new_cell is None:
            annotation["anchor_lost"] = True
            annotation["anchor_confidence"] = confidence
            lost_annotations += 1
            continue
        new_crop = crop_path(new.dump, new_cell)
        new_size = crop_size(new_crop)
        if old_size and new_size and "bbox" in annotation:
            scaled, scale = scale_bbox(annotation["bbox"], old_size, new_size)
            annotation["bbox"] = scaled
            annotation["anchor_scale"] = list(scale)
        annotation["anchor_old_cell"] = old_cell
        annotation["cell"] = new_cell
        annotation["measure_crop_sha256"] = new.sha.get(new_cell)
        annotation["anchor_confidence"] = confidence
        annotation.pop("anchor_lost", None)
    # 迁移 sampled_cells（无 annotation 的抽样 cell 也要按内容映射）
    old_sampled = [int(cell) for cell in truth.get("sampled_cells") or []]
    refs: list[dict[str, Any]] = []
    for old_cell in old_sampled:
        new_cell, confidence, method, detail = match(old_cell)
        if new_cell is None:
            refs.append({"old_cell": old_cell, "cell": old_cell,
                         "anchor_lost": True, "anchor_confidence": confidence,
                         "method": method, "detail": detail})
            continue
        refs.append({"old_cell": old_cell, "cell": new_cell,
                     "measure_crop_sha256": new.sha.get(new_cell),
                     "anchor_confidence": confidence, "method": method})
    truth["sampled_cell_refs"] = refs
    truth["sampled_cells"] = sorted({ref["cell"] for ref in refs
                                     if not ref.get("anchor_lost")})
    # audit_missed 的 cell 也要迁移；lost 保留旧 cell 并标 anchor_lost
    migrated_missed: list[dict[str, Any]] = []
    for item in truth.get("audit_missed") or []:
        old_cell = int(item["cell"])
        new_cell, confidence, method, detail = match(old_cell)
        migrated = dict(item)
        migrated["anchor_old_cell"] = old_cell
        if new_cell is None:
            migrated["anchor_lost"] = True
            migrated["anchor_confidence"] = confidence
        else:
            migrated["cell"] = new_cell
            migrated["measure_crop_sha256"] = new.sha.get(new_cell)
            migrated["anchor_confidence"] = confidence
        migrated_missed.append(migrated)
    truth["audit_missed"] = migrated_missed
    truth["anchor_meta"] = {
        "source_dump": str(old.dump),
        "target_dump": str(new.dump),
        "source_truth_sha256": old_truth_sha,
        "method_counts": method_counts,
        "lost_annotations": lost_annotations,
        "system_map": {str(key): value for key, value in sorted(system_map.items())},
        "note": "task-56：cell 索引/bbox 已按 measure 裁片内容重新锚定到新 dump；"
                "measure_crop_sha256 用于 eval harness 校验 truth 是否过期。",
    }
    truth_path.write_text(json.dumps(truth, indent=2, ensure_ascii=False) + "\n",
                          encoding="utf-8")
    return {
        "unit": truth.get("unit"),
        "truth_path": str(truth_path),
        "truth_sha256_before": old_truth_sha,
        "truth_sha256_after": sha256_file(truth_path),
        "dump_sha256": hashlib.sha256(
            (new.dump / "skeleton" / "skeleton.json").read_bytes()).hexdigest(),
        "annotations": len(annotations),
        "lost_annotations": lost_annotations,
        "method_counts": method_counts,
        "lost": [record for record in decisions if record["new_cell"] is None],
        "system_map_size": len(system_map),
        "decisions": decisions,
        "sampled_refs": refs,
    }


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="audit truth 跨 dump 重新锚定")
    parser.add_argument("--old-root", default=str(ROOT / "build" / "tmp" / "eval_fixed"))
    parser.add_argument("--new-root", default=str(ROOT / "build" / "tmp" / "eval_m4"))
    parser.add_argument("--unit", action="append", default=None,
                        help="只迁移指定 unit（可重复）；默认全部 3 个真值单元")
    parser.add_argument("--report", default=None)
    parser.add_argument("--dry-run", action="store_true")
    args = parser.parse_args(argv)
    units = args.unit or list(TRUTH_PATHS)
    reports: list[dict[str, Any]] = []
    for unit in units:
        truth_rel = TRUTH_PATHS.get(unit)
        if truth_rel is None:
            print(f"未知 unit: {unit}", file=sys.stderr)
            return 2
        truth_path = ROOT / truth_rel
        old = DumpIndex(Path(args.old_root) / unit / "dump", unit)
        new = DumpIndex(Path(args.new_root) / unit / "dump", unit)
        if args.dry_run:
            print(f"[reanchor] dry-run {unit}（不写 truth）", file=sys.stderr)
            report = _dry_run_report(truth_path, old, new)
        else:
            report = reanchor_truth(truth_path, old, new)
        reports.append(report)
        print(f"[reanchor] {unit}: annotations={report['annotations']} "
              f"lost={report['lost_annotations']} methods={report['method_counts']} "
              f"truth_sha={report['truth_sha256_after'][:12]}", file=sys.stderr)
        for lost in report.get("lost") or []:
            print(f"  lost old_cell={lost['old_cell']} label={lost['label']} "
                  f"detail={lost['detail']}", file=sys.stderr)
    if args.report:
        path = Path(args.report)
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(json.dumps({"schema_version": 1, "units": reports},
                                   indent=2, ensure_ascii=False) + "\n",
                        encoding="utf-8")
        print(f"[reanchor] report: {path}", file=sys.stderr)
    return 0


def _dry_run_report(truth_path: Path, old: DumpIndex, new: DumpIndex) -> dict[str, Any]:
    """dry-run：只计算决策统计，不修改 truth。"""
    truth = json.loads(truth_path.read_text(encoding="utf-8"))
    system_map = build_system_map(old, new)
    decisions = []
    for annotation in truth.get("annotations") or []:
        old_cell = int(annotation["cell"])
        new_cell, confidence, method, detail = match_cell(old, new, old_cell, system_map)
        decisions.append({"old_cell": old_cell, "new_cell": new_cell, "method": method,
                          "confidence": confidence, "detail": detail,
                          "label": annotation.get("label")})
    method_counts: dict[str, int] = {}
    for record in decisions:
        method_counts[record["method"]] = method_counts.get(record["method"], 0) + 1
    return {
        "unit": truth.get("unit"),
        "truth_path": str(truth_path),
        "truth_sha256_before": sha256_file(truth_path),
        "truth_sha256_after": sha256_file(truth_path),
        "annotations": len(decisions),
        "lost_annotations": sum(1 for record in decisions if record["new_cell"] is None),
        "method_counts": method_counts,
        "lost": [record for record in decisions if record["new_cell"] is None],
        "system_map_size": len(system_map),
        "decisions": decisions,
        "sampled_refs": [],
        "dry_run": True,
    }


if __name__ == "__main__":
    raise SystemExit(main())
