#!/usr/bin/env python
"""人工审核：字形自举库的 LOO / 混淆 / A8、A8b 统计（规格 R-14、§6.1 A8/A8b）。

用法（在仓库根）：
    .venv/Scripts/python.exe tools/review/check_glyphs.py \
        --run out/nd-rerun-v2 --json-out out/review/check_glyphs.json \
        --contact-sheet out/review/glyph_samples.png

只读一次真实 run 的产物（pageset/measures/crops + skeleton），不调模型、不写产物目录以外的东西。
"""

from __future__ import annotations

import argparse
import importlib.util
import json
import sys
from collections import Counter, defaultdict
from pathlib import Path

import numpy as np
from PIL import Image

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "src"))

from aiaomr.kernel.config import load_config  # noqa: E402
from aiaomr.kernel.contracts import MeasureRead, PageSet  # noqa: E402
from aiaomr.measure.crop_plan import plan  # noqa: E402
from aiaomr.score.locate.tab.glyphs import GlyphLibrary  # noqa: E402
from aiaomr.score.tab.read import GlyphSample, read_tab_facts  # noqa: E402
from aiaomr.score.verify.digit_check import (  # noqa: E402
    check_digit_counts,
    check_glyph_labels,
)


def load_run(run_dir: Path) -> dict:
    """读取一次 run 的 pageset / 读数 / 多小节休止段。"""
    pageset = PageSet.model_validate_json((run_dir / "pageset.json").read_text(encoding="utf-8"))
    reads: list[MeasureRead] = []
    for path in sorted((run_dir / "measures").glob("*.json")):
        result = json.loads(path.read_text(encoding="utf-8"))
        for read in result.get("reads", []):
            reads.append(MeasureRead.model_validate(read))
    skeleton_path = run_dir / "skeleton.json"
    sections: dict[int, int] = {}
    if skeleton_path.exists():
        skeleton = json.loads(skeleton_path.read_text(encoding="utf-8"))
        sections = {int(section["measure"]): int(section["count"])
                    for section in skeleton.get("multiRest") or []}
    reads.sort(key=lambda item: item.index)
    return {"dir": run_dir, "pageset": pageset, "reads": reads,
            "skip": set(sections), "sections": sections}


def build_inputs(
    run: dict, cfg, out_dir: Path | None = None
) -> tuple[list, dict, dict]:
    """裁片规划 → (tasks, systems, crop_images)。

    `out_dir` 是裁片输出根目录；不传时沿用旧行为（`out/tmp/check-glyphs/<run>`）。
    测试传自己的临时目录，避免写共享 `out/` 造成并发冲突。
    """
    base_dir = Path(out_dir) if out_dir is not None else (
        ROOT / "out" / "tmp" / "check-glyphs" / run["dir"].name
    )
    tasks = []
    for page_index, page in enumerate(run["pageset"].pages):
        path = Path(page.path)
        if not path.exists():
            continue
        image = Image.open(path).convert("RGB")
        tasks.extend(
            plan(image, page.systems, base_dir / f"page{page_index + 1:02d}", cfg,
                 page_index=page_index, skip_measures=run["skip"])
        )
    systems = {
        (page_number, system.id): system
        for page_number, page in enumerate(run["pageset"].pages, start=1)
        for system in page.systems
    }
    images = {
        task.callId: np.asarray(Image.open(task.crop.path).convert("L"), dtype=np.float32)
        for task in tasks
        if Path(task.crop.path).exists()
    }
    return tasks, systems, images


def collect_tab_facts(run_dir: Path, out_dir: Path | None = None):
    """构建一次 run 的 TabFacts（工具入口，供测试复用）。

    `out_dir` 透传给 `build_inputs`；测试传临时目录时不会写共享 `out/tmp/check-glyphs`。
    """
    cfg = load_config("deepseek_flash")
    run = load_run(run_dir)
    tasks, systems, images = build_inputs(run, cfg, out_dir)
    return read_tab_facts(tasks, systems, images, run["reads"])


def _confusion(details: list[dict]) -> dict[str, int]:
    counts: Counter = Counter()
    for item in details:
        if item["pred"] is not None and item["pred"] != item["label"]:
            counts[f"{item['label']}->{item['pred']}"] += 1
    return dict(sorted(counts.items(), key=lambda pair: -pair[1]))


def loo(samples: list[GlyphSample], *, strict: bool = True) -> dict:
    """留一法：每个样本从库里排除自己再分类。

    strict=True 用产品阈值（accept score/margin）；strict=False 只看最近类（不 abstain），
    便于看分类器上限。
    """
    if not samples:
        return {"accuracy": 0.0, "accepted": 0, "abstain": 0, "details": []}
    library = GlyphLibrary()
    for sample in samples:
        library.add(sample.mask, sample.label, sample.origin)
    details: list[dict] = []
    kwargs = {} if strict else {"accept_score": 0.0, "accept_margin": 0.0}
    for index, sample in enumerate(samples):
        label, score, margin = library.classify(sample.mask, exclude={index}, **kwargs)
        details.append(
            {"label": sample.label, "pred": label, "score": score, "margin": margin,
             "measure": sample.measure, "origin": sample.origin}
        )
    accepted = [item for item in details if item["pred"] is not None]
    correct = sum(1 for item in accepted if item["pred"] == item["label"])
    per_class: Counter = Counter(item["label"] for item in details)
    per_class_ok: Counter = Counter(
        item["label"] for item in accepted if item["pred"] == item["label"]
    )
    return {
        "accuracy": correct / len(accepted) if accepted else 0.0,
        "accepted": len(accepted),
        "abstain": len(details) - len(accepted),
        "classes": dict(sorted(per_class.items())),
        "per_class_accuracy": {label: f"{per_class_ok[label]}/{total}"
                               for label, total in sorted(per_class.items())},
        "confusion": _confusion(details),
        "low_confidence": sorted(
            (item for item in details if item["pred"] is not None),
            key=lambda item: (item["score"], item["margin"]),
        )[:20],
        "details": details,
    }


def write_contact_sheet(samples: list[GlyphSample], path: Path, per_class: int = 10) -> None:
    """把每类前 N 个字形拼成一张图，供人看切分/归一化是否干净。"""
    import cv2

    by_class: dict[str, list[np.ndarray]] = defaultdict(list)
    for sample in samples:
        if len(by_class[sample.label]) < per_class:
            by_class[sample.label].append(sample.mask)
    width, height = 64, 88
    rows = []
    for label in sorted(by_class):
        row: list[np.ndarray] = []
        for mask in by_class[label]:
            image = (1.0 - mask) * 255.0
            row.append(cv2.resize(image.astype(np.uint8), (width, height), interpolation=cv2.INTER_NEAREST))
        while len(row) < per_class:
            row.append(np.full((height, width), 220, dtype=np.uint8))
        rows.append(np.hstack(row))
    if rows:
        path.parent.mkdir(parents=True, exist_ok=True)
        cv2.imwrite(str(path), np.vstack(rows))



def display_mapping(run: dict) -> dict[int, list[int]]:
    """显示小节号 → 真值小节号列表（展开多小节休止）。"""
    bars = max((box.index for page in run["pageset"].pages
                for system in page.systems for box in system.measures), default=0)
    sections = dict(run.get("sections", {}))
    mapping: dict[int, list[int]] = {}
    position = 1
    for bar in range(1, bars + 1):
        if bar in sections:
            mapping[bar] = list(range(position, position + sections[bar]))
            position += sections[bar]
        else:
            mapping[bar] = [position]
            position += 1
    return mapping


def truth_eval(run: dict, truth_path: Path) -> dict[str, list[int]]:
    """按真值把显示小节分成"模型读错"与"模型自称 unreadable"两类。

    逐音顺序比较（多小节休止段跳过）。unreadable 是模型的主动弃读，不是"读错"，
    A8/A8b 本来就跳过它，指标里要单列，不能算成漏报。
    """
    truth = json.loads(Path(truth_path).read_text(encoding="utf-8"))
    truth_order = {
        int(measure["index"]): [int(note["fret"]) for beat in measure.get("beats", [])
                                 for note in beat.get("notes", [])]
        for measure in truth["measures"]
    }
    reads = {read.index: read for read in run["reads"]}
    mapping = display_mapping(run)
    wrong: list[int] = []
    unreadable: list[int] = []
    for bar, pair in mapping.items():
        if len(pair) != 1 or bar not in reads:
            continue
        read = reads[bar]
        if read.unreadable:
            unreadable.append(bar)
            continue
        got = [int(note.fret) for beat in read.beats for note in beat.notes]
        if got != truth_order.get(pair[0]):
            wrong.append(bar)
    return {"wrong": sorted(wrong), "unreadable": sorted(unreadable)}


def truth_wrong_measures(run: dict, truth_path: Path) -> list[int]:
    """只取"读错"（不含 unreadable），保留给脚本/测试的简单入口。"""
    return truth_eval(run, truth_path)["wrong"]

def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="字形自举库审核（R-14 / A8 / A8b）")
    parser.add_argument("--run", required=True, help="一次真实 run 的输出目录（含 pageset/measures）")
    parser.add_argument("--json-out", default=None, help="汇总 JSON 输出路径")
    parser.add_argument("--contact-sheet", default=None, help="每类字形样本拼图输出路径")
    parser.add_argument("--truth", default=None, help="可选：真值 JSON，输出 A8/A8b 的精确率/召回")
    args = parser.parse_args(argv)

    run_dir = Path(args.run)
    tab = collect_tab_facts(run_dir)
    metrics = loo(tab.samples, strict=True)
    raw_metrics = loo(tab.samples, strict=False)
    alarms = check_glyph_labels(tab.facts)
    count_alarms = check_digit_counts(tab.counts)
    precision = None
    if args.truth:
        evaluation = truth_eval(load_run(run_dir), Path(args.truth))
        wrong = evaluation["wrong"]
        a8_measures = {alarm.measure for alarm in alarms}
        a8b_measures = {alarm.measure for alarm in count_alarms}
        precision = {
            "truthWrong": wrong,
            "unreadable": evaluation["unreadable"],
            "a8FalseAlarm": sorted(a8_measures - set(wrong)),
            "a8Missed": sorted(set(wrong) - a8_measures),
            "a8bFalseAlarm": sorted(a8b_measures - set(wrong)),
            "a8bMissed": sorted(set(wrong) - a8b_measures),
            "unionMissed": sorted(set(wrong) - a8_measures - a8b_measures),
        }
    summary = {
        "run": str(run_dir),
        "samples": len(tab.samples),
        "classes": tab.classes,
        "removed": tab.removed,
        "abstainedBlocks": tab.abstained_blocks,
        "loo": {key: metrics[key] for key in ("accuracy", "accepted", "abstain", "classes",
                                              "per_class_accuracy", "confusion")},
        "looRaw": {key: raw_metrics[key] for key in ("accuracy", "accepted", "abstain")},
        "a8": [alarm.as_dict() for alarm in alarms],
        "a8b": [alarm.as_dict() for alarm in count_alarms],
        "lowConfidence": metrics["low_confidence"],
    }
    print(f"samples {len(tab.samples)}  classes {tab.classes}")
    print(f"LOO(strict) accuracy {metrics['accuracy']:.3f}  accepted {metrics['accepted']} "
          f"abstain {metrics['abstain']}")
    print(f"LOO(raw)    accuracy {raw_metrics['accuracy']:.3f}  accepted {raw_metrics['accepted']}")
    print(f"confusion {metrics['confusion']}")
    print(f"A8 {len(alarms)}  A8b {len(count_alarms)}")
    for alarm in alarms[:10]:
        print(f"  A8  m{alarm.measure}: model {alarm.claimed} vs glyph {alarm.expected}")
    for alarm in count_alarms[:10]:
        print(f"  A8b m{alarm.measure}: notes {alarm.claimed} vs blocks {alarm.expected}")
    if precision is not None:
        print("unreadable(模型自称弃读)", precision["unreadable"])
        print("A8 false alarm", precision["a8FalseAlarm"], "missed", precision["a8Missed"])
        print("A8b false alarm", precision["a8bFalseAlarm"], "missed", precision["a8bMissed"])
    if args.json_out:
        target = Path(args.json_out)
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_text(json.dumps(summary, ensure_ascii=False, indent=1), encoding="utf-8")
        print("写出", target)
    if args.contact_sheet:
        write_contact_sheet(tab.samples, Path(args.contact_sheet))
        print("写出", args.contact_sheet)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
