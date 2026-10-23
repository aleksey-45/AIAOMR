#!/usr/bin/env python
"""人工审核用：五线谱"按线定音高"的真图验收（规格 §2.11、SP-01..08）。

吃 `tests/fixtures/staff/` 的裁片与 `manifest.json` 里的逐步真值（样本是哪首歌不写死在这里，
换样本只换 fixtures），调用 `score/staff/read.py::read_system` 判出每小节的发声音高，输出：

1. 逐小节表：盒号 / 真值小节 / 期望音高 / 判出音高 / 命中数 / 状态；
2. 汇总与验收门：音符召回（分母 = 真值音符数）、盒子全对（分母 = 样本盒数，按任务 2 的
   12/17 比例判定）、纯休止盒判出音符数（分母 = manifest 里的纯休止盒数）、abstain 按原因分布；
3. `--json` 落盘 `out/review/check_staff_pitch.json`；
4. 叠加图 `out/review/staff_heads_sysN.png`：在裁片上圈出检出的符头并标 step/pitch，
   绿 = 命中期望音高，红 = 音高不在期望里，黄 = abstain（pitch 为空），
   蓝细圈 = 符头候选（`find_noteheads` 的原始输出，便于分辨"候选没被读成音"）。

用法（在仓库根目录）：
    .venv/Scripts/python.exe tools/review/check_staff_pitch.py
    .venv/Scripts/python.exe tools/review/check_staff_pitch.py --system sys1 --json
    .venv/Scripts/python.exe tools/review/check_staff_pitch.py --no-image

退出码：0 = 三条验收门全过；1 = 有门没过；2 = 被测模块还没实现（ImportError）。
这是审核工具，不进产品路径；打分逻辑只有这一份，语料测试直接 import 本脚本的
`evaluate_cases()`，避免两处各写一套口径。
"""

from __future__ import annotations

import argparse
import json
import sys
from collections import Counter
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parents[2]
for _path in (str(ROOT / "src"), str(ROOT)):
    if _path not in sys.path:
        sys.path.insert(0, _path)

# 验收门（任务 2 B 段）：口径与任务一致，不放宽。分母一律从 manifest 数出来，不写死某一首歌。
GATE_NOTE_RECALL = 0.95
# 任务原始口径是"盒子全对 ≥ 12/17"；换样本后盒数会变，按同一比例判定，分母 = 样本盒数。
GATE_BOX_EXACT_SOURCE = "12/17"
GATE_BOX_EXACT_RATE = 12 / 17
# 临时记号识别的四个类别（evidence 字符串按子串归类，见 `_accidental_kind`）。
_KINDS = ("sharp", "flat", "natural", "unknown")

DEFAULT_JSON = ROOT / "out" / "review" / "check_staff_pitch.json"
DEFAULT_IMAGE_DIR = ROOT / "out" / "review"

GREEN = (20, 150, 60)
RED = (210, 30, 30)
YELLOW = (230, 170, 20)
BLUE = (40, 90, 220)


def _font(size: int = 12) -> ImageFont.ImageFont:
    for name in ("msyh.ttc", "arial.ttf"):
        try:
            return ImageFont.truetype(name, size)
        except OSError:
            continue
    return ImageFont.load_default()


def _attr(obj: object, name: str, default: object = None) -> object:
    """接口字段可能还没定稿：取不到就给默认值，别把审核工具搞崩。"""
    return getattr(obj, name, default)


def _reason(note: object) -> str:
    """判读证据 / abstain 原因（SP-08）：优先 `StaffNote.evidence`，兼容 reason / abstain 写法。

    识别成功时通常是 `grid_ok`；临时记号识别后可能出现 `accidental_sharp` /
    `accidental_flat` / `accidental_natural`；判不准仍是 `accidental_unrecognized` 等。
    """
    for name in ("evidence", "reason", "abstain"):
        value = _attr(note, name)
        if value is None or value == "":
            continue
        if isinstance(value, dict):
            for key in ("evidence", "abstain", "reason", "code"):
                if value.get(key):
                    return str(value[key])
            return json.dumps(value, ensure_ascii=False, sort_keys=True)
        return str(value)
    return "unknown"


def _accidental_kind(evidence: str | None) -> str | None:
    """从 evidence 字符串里认临时记号类别：sharp / flat / natural / unknown；非临时记号返回 None。

    不写死完整字段名：accidental-author 的实现可能叫 `accidental_flat`、
    `accidental_flat_applied` 之类，按子串归类，字段名最终以他的报告为准。
    """
    if not evidence:
        return None
    text = str(evidence).lower()
    if "accidental" not in text and "natural" not in text and "sharp" not in text and "flat" not in text:
        return None
    for kind in ("sharp", "flat", "natural"):
        if kind in text:
            return kind
    return "unknown"


def _note_pitch(note: object) -> int | None:
    """音符的发声音高；判不出（abstain）时返回 None。"""
    value = _attr(note, "pitch")
    if value is None:
        return None
    try:
        return int(value)
    except (TypeError, ValueError):
        return None


def _point(obj: object) -> tuple[float, float]:
    """符头/音符的绘制参考点：优先中心 (x, y)，退回外接框左上角 + 半宽高。"""
    x, y = _attr(obj, "x"), _attr(obj, "y")
    if x is not None and y is not None:
        return float(x), float(y)
    left, top = _attr(obj, "left"), _attr(obj, "top")
    if left is not None and top is not None:
        width = float(_attr(obj, "width", 0) or 0)
        height = float(_attr(obj, "height", 0) or 0)
        return float(left) + width / 2.0, float(top) + height / 2.0
    return 0.0, 0.0


def _match(expected: list[int], actual: list[int]) -> tuple[int, int, int]:
    """多重集匹配：返回（命中, 多检, 漏检）。重复音高（同音反复）按次数算。"""
    expected_counter, actual_counter = Counter(expected), Counter(actual)
    matched = sum(
        min(expected_counter[pitch], actual_counter[pitch])
        for pitch in set(expected_counter) | set(actual_counter)
    )
    return matched, len(actual) - matched, len(expected) - matched


def evaluate_cases(cases: list, total_boxes: int | None = None) -> dict:
    """对样本逐盒打分。导入懒做：被测模块没实现时抛 ImportError，由 main 报退出码 2。

    `total_boxes` 是**全部**样本的盒数；传进来才能分辨 `--system` 子集运行（子集不判
    "盒子全对"比例门，免得调试运行误报）。不传则当作跑满全部样本。
    """
    from aiaomr.score.staff.read import read_system  # noqa: PLC0415
    from aiaomr.score.locate.staff.heads import find_noteheads  # noqa: PLC0415

    systems: list[dict] = []
    totals = {
        "expectedNotes": 0,
        "actualNotes": 0,
        "noteCandidates": 0,
        "matchedNotes": 0,
        "boxes": 0,
        "boxExact": 0,
        "restBoxes": 0,
        "restBoxesClean": 0,
        "abstains": Counter(),
        "evidence": Counter(),
        "accidentalKinds": Counter(),
        "unexpectedBoxes": [],
        "missingBoxes": [],
        "errors": [],
    }

    for case in cases:
        try:
            pitch_sets = read_system(
                case.arr,
                case.system,
                case.key_signatures,
                case.clef_transpose,
                case.deg,
            )
        except Exception as exc:  # noqa: BLE001 - 审核工具要如实记录失败，不阻断其它系统
            totals["errors"].append(f"{case.name}: read_system 失败：{type(exc).__name__}: {exc}")
            systems.append({"name": case.name, "error": f"{type(exc).__name__}: {exc}",
                            "boxes": [], "heads": []})
            continue

        expected_by_box = {measure.index: sorted(measure.pitches) for measure in case.measures}
        actual_by_box: dict[int, list[int]] = {}
        notes_out: list[dict] = []
        abstains: Counter = Counter()
        for pitch_set in pitch_sets:
            box = int(_attr(pitch_set, "measure", -1))
            pitches = [int(pitch) for pitch in (_attr(pitch_set, "pitches", None) or [])]
            actual_by_box[box] = sorted(pitches)
            for note in _attr(pitch_set, "notes", None) or []:
                pitch = _note_pitch(note)
                evidence = _reason(note)
                if pitch is None:
                    abstains[evidence] += 1
                x, y = _point(note)
                notes_out.append({
                    "measure": box,
                    "x": round(x, 1),
                    "y": round(y, 1),
                    "pitch": pitch,
                    "step": _attr(note, "step"),
                    "evidence": evidence,
                    "abstain": evidence if pitch is None else None,
                })

        boxes: list[dict] = []
        for index, expected in expected_by_box.items():
            actual = actual_by_box.get(index, [])
            matched, false_positives, missed = _match(expected, actual)
            box_evidence = Counter(
                note["evidence"] for note in notes_out if note["measure"] == index
            )
            boxes.append({
                "box": index,
                "truthMeasures": list(next(m for m in case.measures if m.index == index).truth_measures),
                "multiRest": int(next(m for m in case.measures if m.index == index).multi_rest),
                "expected": expected,
                "actual": actual,
                "matched": matched,
                "falsePositives": false_positives,
                "missed": missed,
                "exact": Counter(expected) == Counter(actual),
                "isRestBox": len(expected) == 0,
                "evidence": dict(sorted(box_evidence.items())),
            })
        unexpected = sorted(set(actual_by_box) - set(expected_by_box))
        missing = sorted(set(expected_by_box) - set(actual_by_box))

        try:
            head_objects = list(find_noteheads(case.arr, case.system, case.deg))
            heads = [
                {
                    "x": round(_point(head)[0], 1),
                    "y": round(_point(head)[1], 1),
                    "width": float(_attr(head, "width", 0) or 0),
                    "height": float(_attr(head, "height", 0) or 0),
                    "filled": bool(_attr(head, "filled", False)),
                    "score": round(float(_attr(head, "score", 0) or 0), 3),
                }
                for head in head_objects
            ]
        except Exception as exc:  # noqa: BLE001 - 候选检不出不影响音高打分，但要在报告里留痕
            heads = []
            totals["errors"].append(f"{case.name}: find_noteheads 失败：{type(exc).__name__}: {exc}")

        system_expected = sum(len(box["expected"]) for box in boxes)
        system_actual = sum(len(box["actual"]) for box in boxes)
        system_matched = sum(box["matched"] for box in boxes)
        system_evidence = Counter(note["evidence"] for note in notes_out)
        system_kinds = Counter()
        for note in notes_out:
            kind = _accidental_kind(note["evidence"])
            if kind is not None:
                system_kinds[kind] += 1
        system_report = {
            "name": case.name,
            "expectedNotes": system_expected,
            "actualNotes": system_actual,
            "matchedNotes": system_matched,
            "boxes": len(boxes),
            "boxExact": sum(1 for box in boxes if box["exact"]),
            "restBoxes": sum(1 for box in boxes if box["isRestBox"]),
            "restBoxesClean": sum(1 for box in boxes if box["isRestBox"] and not box["actual"]),
            "abstains": dict(sorted(abstains.items())),
            "evidence": dict(sorted(system_evidence.items())),
            "accidentalKinds": {kind: int(system_kinds[kind]) for kind in _KINDS},
            "unexpectedBoxes": unexpected,
            "missingBoxes": missing,
            "detail": boxes,
            "heads": heads,
            "notes": notes_out,
        }
        systems.append(system_report)

        totals["expectedNotes"] += system_expected
        totals["actualNotes"] += system_actual
        totals["noteCandidates"] += len(notes_out)
        totals["matchedNotes"] += system_matched
        totals["boxes"] += len(boxes)
        totals["boxExact"] += system_report["boxExact"]
        totals["restBoxes"] += system_report["restBoxes"]
        totals["restBoxesClean"] += system_report["restBoxesClean"]
        totals["abstains"].update(abstains)
        totals["evidence"].update(system_evidence)
        for kind in _KINDS:
            totals["accidentalKinds"][kind] += system_kinds[kind]
        totals["unexpectedBoxes"].extend(unexpected)
        totals["missingBoxes"].extend(missing)

    expected, matched = totals["expectedNotes"], totals["matchedNotes"]
    recall = matched / expected if expected else 0.0
    box_exact_rate = totals["boxExact"] / totals["boxes"] if totals["boxes"] else 0.0
    # "盒子全对"这条门只在跑满全部样本时判定；--system 子集运行标不适用，别让调试运行误报失败。
    full_run = total_boxes is None or totals["boxes"] >= total_boxes
    gates = {
        "noteRecall": {
            "value": round(recall, 4),
            "numerator": matched,
            "denominator": expected,
            "required": GATE_NOTE_RECALL,
            "pass": expected > 0 and recall >= GATE_NOTE_RECALL,
        },
        "boxExact": {
            "value": totals["boxExact"],
            "denominator": totals["boxes"],
            "rate": round(box_exact_rate, 4),
            "required": GATE_BOX_EXACT_SOURCE,
            "requiredRate": round(GATE_BOX_EXACT_RATE, 4),
            "applicable": full_run,
            "pass": (not full_run) or (totals["boxes"] > 0 and box_exact_rate >= GATE_BOX_EXACT_RATE),
        },
        "restBoxesClean": {
            "value": totals["restBoxesClean"],
            "denominator": totals["restBoxes"],
            "required": totals["restBoxes"],
            "pass": totals["restBoxesClean"] == totals["restBoxes"],
        },
        # 任务 5（临时记号识别）的验收门：识别补上后应当 0 abstain；仍用旧实现时这条会红。
        "abstainFree": {
            "value": sum(totals["abstains"].values()),
            "denominator": totals["noteCandidates"],
            "required": 0,
            "pass": sum(totals["abstains"].values()) == 0,
        },
    }
    return {
        "systems": systems,
        "overall": {
            "expectedNotes": expected,
            "actualNotes": totals["actualNotes"],
            "noteCandidates": totals["noteCandidates"],
            "matchedNotes": matched,
            "missedNotes": expected - matched,
            "falsePositives": totals["actualNotes"] - matched,
            "noteRecall": round(recall, 4),
            "boxes": totals["boxes"],
            "boxExact": totals["boxExact"],
            "boxExactRate": round(box_exact_rate, 4),
            "restBoxes": totals["restBoxes"],
            "restBoxesClean": totals["restBoxesClean"],
            "abstains": dict(sorted(totals["abstains"].items())),
            "abstainTotal": sum(totals["abstains"].values()),
            "evidence": dict(sorted(totals["evidence"].items())),
            "accidentalKinds": {kind: int(totals["accidentalKinds"][kind]) for kind in _KINDS},
            "unexpectedBoxes": totals["unexpectedBoxes"],
            "missingBoxes": totals["missingBoxes"],
            "errors": totals["errors"],
        },
        "gates": gates,
    }


def draw_overlay(case, result: dict, out_path: Path, font_size: int = 12) -> Path:
    """在裁片上方留白画逐盒标注，圈出候选符头与判出的音符。"""
    top_pad, bottom_pad = 56, 34
    arr = case.arr
    image = Image.fromarray(arr).convert("RGB")
    width, height = image.size
    canvas = Image.new("RGB", (width, height + top_pad + bottom_pad), (255, 255, 255))
    canvas.paste(image, (0, top_pad))
    draw = ImageDraw.Draw(canvas)
    font = _font(font_size)
    small = _font(max(9, font_size - 2))

    # 小节框的左右边界（竖线只画在谱带范围内，别糊住上下留白）。
    for measure in case.system.measures:
        for x in (measure.x0, measure.x1):
            draw.line([x, top_pad + case.system.y0, x, top_pad + case.system.y1],
                      fill=BLUE, width=1)

    boxes = {box["box"]: box for box in result.get("detail", [])}
    remaining = {index: Counter(box["expected"]) for index, box in boxes.items()}
    for measure in case.system.measures:
        box = boxes.get(measure.index)
        if box is None:
            label = f"#{measure.index} 读不出"
            color = RED
        else:
            label = (
                f"#{measure.index} 期望{len(box['expected'])} 判出{len(box['actual'])} "
                f"命中{box['matched']} 漏{box['missed']} 多{box['falsePositives']}"
            )
            color = GREEN if box["exact"] else RED
        draw.text((measure.x0 + 2, 2), label, fill=color, font=small)

    # 蓝色细圈：find_noteheads 的原始候选（含没被读成音符的候选）。
    for head in result.get("heads", []):
        x, y = float(head["x"]), float(head["y"])
        half_w = max(2.0, float(head["width"]) / 2.0)
        half_h = max(2.0, float(head["height"]) / 2.0)
        draw.ellipse([x - half_w, y - half_h + top_pad, x + half_w, y + half_h + top_pad],
                     outline=BLUE, width=1)

    # 粗圈：判出的音符（按音高是否命中分绿/红；pitch 为 None 的黄圈 = abstain）。
    radius = max(3.0, 0.45 * float(case.deg))
    for note in result.get("notes", []):
        x, y = float(note["x"]), float(note["y"])
        pitch = note["pitch"]
        evidence = note.get("evidence")
        kind = _accidental_kind(evidence)
        if pitch is None:
            color, text = YELLOW, f"abstain:{note.get('abstain') or 'unknown'}"
        else:
            candidates = remaining.get(int(note["measure"]), Counter())
            step = note.get("step")
            label = f"{step}/{pitch}" if step is not None else str(pitch)
            if kind is not None:
                # 识别出的临时记号加个 ASCII 短标记（#=升、b=降、n=还原），避免字体/编码问题。
                mark = {"sharp": "#", "flat": "b", "natural": "n"}.get(kind, "?")
                label = f"{label}[{mark}]"
            if candidates.get(pitch, 0) > 0:
                candidates[pitch] -= 1
                color, text = GREEN, label
            else:
                color, text = RED, label + "?"
        draw.ellipse([x - radius, y - radius + top_pad, x + radius, y + radius + top_pad],
                     outline=color, width=2)
        draw.text((x + radius + 1, y + top_pad - font_size - 1), text, fill=color, font=font)

    out_path.parent.mkdir(parents=True, exist_ok=True)
    canvas.save(out_path)
    return out_path


def _ranges(numbers: list[int]) -> str:
    """把连续小节号压成 "1-16" 这种形式，表里不占太多宽度。"""
    if not numbers:
        return "-"
    parts: list[str] = []
    start = previous = numbers[0]
    for number in numbers[1:]:
        if number == previous + 1:
            previous = number
            continue
        parts.append(f"{start}-{previous}" if previous != start else str(start))
        start = previous = number
    parts.append(f"{start}-{previous}" if previous != start else str(start))
    return ",".join(parts)


def _evidence_short(evidence: str) -> str:
    """把 evidence 字符串压短：`accidental_flat` → `flat`，其它原样。"""
    text = str(evidence)
    return text[len("accidental_"):] if text.startswith("accidental_") else text


def _evidence_text(notes: list[dict]) -> str:
    """逐盒表里的"证据"列：只列非 `grid_ok` 的音，格式 `step→pitch:evidence`。"""
    parts = []
    for note in notes:
        evidence = note.get("evidence") or "unknown"
        if evidence == "grid_ok":
            continue
        pitch = note.get("pitch")
        pitch_text = "abstain" if pitch is None else str(pitch)
        parts.append(f"{note.get('step')}→{pitch_text}:{_evidence_short(evidence)}")
    return "; ".join(parts) if parts else "—"


def _notes_map(report: dict) -> dict[int, list[dict]]:
    """把报告里的逐音列表按盒号分组，并按 x 排序（用于改动前/改动后逐音对比）。"""
    grouped: dict[int, list[dict]] = {}
    for system in report.get("systems", []):
        for note in system.get("notes", []):
            grouped.setdefault(int(note["measure"]), []).append(note)
    for notes in grouped.values():
        notes.sort(key=lambda note: note.get("x", 0.0))
    return grouped


def compare_reports(before: dict, after: dict) -> dict:
    """改动前/改动后对比（同一命令、同一真值）。

    逐盒口径：期望音高来自 manifest 没变，比"判出音高多重集 + 命中数 + 是否全对"；
    逐音口径：按盒分组、按 x 配对，比发声音高（None = abstain），用来确认"除目标音外其它音不变"。
    """
    before_overall = before.get("overall", {})
    after_overall = after.get("overall", {})

    def _metric(overall: dict) -> dict:
        return {
            "noteRecall": overall.get("noteRecall"),
            "matchedNotes": overall.get("matchedNotes"),
            "expectedNotes": overall.get("expectedNotes"),
            "noteCandidates": overall.get("noteCandidates"),
            "boxExact": overall.get("boxExact"),
            "boxes": overall.get("boxes"),
            "abstainTotal": overall.get("abstainTotal"),
            "falsePositives": overall.get("falsePositives"),
            "missedNotes": overall.get("missedNotes"),
        }

    box_names: dict[int, str] = {}
    before_boxes: dict[int, dict] = {}
    for system in before.get("systems", []):
        for box in system.get("detail", []):
            before_boxes[box["box"]] = box
    after_boxes: dict[int, dict] = {}
    for system in after.get("systems", []):
        for box in system.get("detail", []):
            after_boxes[box["box"]] = box
            box_names[box["box"]] = system["name"]

    box_changes = []
    for box_index in sorted(after_boxes):
        old = before_boxes.get(box_index)
        new = after_boxes[box_index]
        if old is None:
            box_changes.append({"box": box_index, "change": "基线里没有这个盒"})
            continue
        if old["actual"] != new["actual"]:
            box_changes.append({
                "system": box_names[box_index],
                "box": box_index,
                "before": {"actual": old["actual"], "matched": old["matched"], "exact": old["exact"]},
                "after": {"actual": new["actual"], "matched": new["matched"], "exact": new["exact"]},
            })

    before_notes = _notes_map(before)
    after_notes = _notes_map(after)
    note_changes = []
    unchanged_notes = 0
    total_notes = 0
    for box_index in sorted(set(before_notes) | set(after_notes)):
        old_list = before_notes.get(box_index, [])
        new_list = after_notes.get(box_index, [])
        total_notes += len(new_list)
        if len(old_list) != len(new_list):
            note_changes.append({
                "system": box_names.get(box_index, "?"),
                "box": box_index,
                "change": f"条数 {len(old_list)} → {len(new_list)}",
            })
            continue
        for old, new in zip(old_list, new_list):
            if old.get("pitch") == new.get("pitch"):
                unchanged_notes += 1
            else:
                note_changes.append({
                    "system": box_names.get(box_index, "?"),
                    "box": box_index,
                    "x": new.get("x"),
                    "before": old.get("pitch"),
                    "after": new.get("pitch"),
                    "evidence": new.get("evidence"),
                })

    return {
        "before": _metric(before_overall),
        "after": _metric(after_overall),
        "boxChanges": box_changes,
        "noteChanges": note_changes,
        "unchangedNotes": unchanged_notes,
        "totalNotes": total_notes,
    }


def _print_baseline_diff(diff: dict) -> None:
    before, after = diff["before"], diff["after"]

    def pair(key: str) -> str:
        return f"{before.get(key)} → {after.get(key)}"

    print("\n== 与基线对比（改动前 → 改动后）==")
    print(f"召回 {pair('matchedNotes')}/{after.get('expectedNotes')}"
          f"（{before.get('noteRecall')} → {after.get('noteRecall')}）；"
          f"盒子全对 {pair('boxExact')}/{after.get('boxes')}；"
          f"abstain {pair('abstainTotal')}；误检 {pair('falsePositives')}")
    print(f"逐盒变化 {len(diff['boxChanges'])} 处：")
    for change in diff["boxChanges"]:
        if "change" in change:
            print(f"  {change.get('system', '?')} 盒{change['box']}：{change['change']}")
            continue
        old, new = change["before"], change["after"]
        print(
            f"  {change['system']} 盒{change['box']}：A {old['actual']} → {new['actual']}"
            f"（命中 {old['matched']} → {new['matched']}，"
            f"{'全对' if old['exact'] else '不一致'} → {'全对' if new['exact'] else '不一致'}）"
        )
    print(f"逐音：{diff['unchangedNotes']}/{diff['totalNotes']} 个音的 (盒, x, 发声音高) 与基线完全一致；"
          f"变化 {len(diff['noteChanges'])} 处：")
    for change in diff["noteChanges"]:
        if "change" in change:
            print(f"  {change.get('system', '?')} 盒{change['box']}：{change['change']}")
            continue
        print(
            f"  {change['system']} 盒{change['box']} x={change['x']}："
            f"{change['before']} → {change['after']}（evidence={change['evidence']}）"
        )


def _print_table(report: dict) -> None:
    header = (
        f"{'系统':<16} {'盒':>3} {'真值小节':<10} {'期望音高':<30} "
        f"{'判出音高':<30} {'命中':>7} {'证据（非 grid_ok 的音）':<34} 状态"
    )
    print(header)
    print("-" * len(header))
    for system in report["systems"]:
        if system.get("error"):
            print(f"{system['name']:<16} 调用失败：{system['error']}")
            continue
        notes_by_box: dict[int, list[dict]] = {}
        for note in system.get("notes", []):
            notes_by_box.setdefault(int(note["measure"]), []).append(note)
        for box in system["detail"]:
            truth = _ranges(box["truthMeasures"])
            expected = ",".join(str(pitch) for pitch in box["expected"]) or "-"
            actual = ",".join(str(pitch) for pitch in box["actual"]) or "-"
            matched = f"{box['matched']}/{len(box['expected'])}"
            evidence = _evidence_text(notes_by_box.get(box["box"], []))
            if box["isRestBox"]:
                status = "OK(纯休止)" if not box["actual"] else f"多检 {box['falsePositives']} 个音"
            elif box["exact"]:
                status = "OK"
            else:
                status = f"漏 {box['missed']} 多 {box['falsePositives']}"
            print(
                f"{system['name']:<16} {box['box']:>3} {truth:<10} {expected:<30} "
                f"{actual:<30} {matched:>7} {evidence:<34} {status}"
            )


def _print_notes(report: dict) -> None:
    """逐音明细（--notes）：核对 evidence / step / pitch 用。"""
    print("\n== 逐音明细 ==")
    print(f"{'系统':<16} {'盒':>3} {'x':>8} {'y':>7} {'step':>4} {'pitch':>5}  evidence")
    for system in report["systems"]:
        for note in system.get("notes", []):
            print(
                f"{system['name']:<16} {note['measure']:>3} {note['x']:>8.1f} {note['y']:>7.1f} "
                f"{str(note.get('step')):>4} {str(note.get('pitch')):>5}  {note.get('evidence')}"
            )


def _print_summary(report: dict) -> None:
    overall = report["overall"]
    gates = report["gates"]
    print("\n== 汇总 ==")
    recall = gates["noteRecall"]
    print(f"音符召回：{recall['numerator']}/{recall['denominator']} = {recall['value']:.4f}"
          f"（要求 ≥ {GATE_NOTE_RECALL}，{'通过' if recall['pass'] else '未通过'}）")
    box_exact = gates["boxExact"]
    source = f"任务口径 {GATE_BOX_EXACT_SOURCE} ≈ {GATE_BOX_EXACT_RATE:.1%}"
    if box_exact.get("applicable", True):
        print(f"盒子全对：{box_exact['value']}/{box_exact['denominator']}"
              f"（要求 ≥ {source}，{'通过' if box_exact['pass'] else '未通过'}）")
    else:
        print(f"盒子全对：{box_exact['value']}/{box_exact['denominator']}"
              f"（子集运行，不判 {source} 门）")
    rest = gates["restBoxesClean"]
    print(f"纯休止盒判出音符：{rest['denominator'] - rest['value']}/{rest['denominator']} 个盒有音"
          f"（要求 0/{rest['denominator']}，{'通过' if rest['pass'] else '未通过'}）")
    print(f"误检音符（不在期望里）：{overall['falsePositives']} 个；漏检音符：{overall['missedNotes']} 个")
    abstains = overall["abstains"]
    abstain_gate = gates["abstainFree"]
    if abstains:
        parts = ", ".join(f"{reason} {count}" for reason, count in abstains.items())
        print(f"abstain 共 {overall['abstainTotal']} 个（按原因）：{parts}"
              f"（要求 0，{'通过' if abstain_gate['pass'] else '未通过'}）")
    else:
        print("abstain 共 0 个（要求 0，通过）")

    print(f"\n== 识别结果统计（按 evidence，分母 = {overall['noteCandidates']} 个检出的音符）==")
    for reason, count in overall["evidence"].items():
        print(f"  {reason:<28} {count}/{overall['noteCandidates']}")
    kinds = overall["accidentalKinds"]
    candidates = overall["noteCandidates"]
    print(f"  临时记号类别：sharp {kinds['sharp']} / flat {kinds['flat']} / "
          f"natural {kinds['natural']} / unknown {kinds['unknown']}"
          f"（分母 = {candidates} 个检出音符）")

    if overall["unexpectedBoxes"]:
        print(f"read_system 多出的盒号：{overall['unexpectedBoxes']}")
    if overall["missingBoxes"]:
        print(f"read_system 没返回的盒号：{overall['missingBoxes']}")
    for error in overall["errors"]:
        print(f"错误：{error}")
    passed = all(gate["pass"] for gate in gates.values())
    print(f"\n验收门：{'全部通过' if passed else '未全部通过'}")


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="五线谱按线定音高的真图验收（真值 = manifest 的发声音高）")
    parser.add_argument("--system", action="append", default=None,
                        help="只跑名字包含该子串的系统，可重复（如 --system sys1 --system sys3）")
    parser.add_argument("--json", nargs="?", const=str(DEFAULT_JSON), default=None,
                        help=f"把完整报告写到该路径（不带值时写 {DEFAULT_JSON}）")
    parser.add_argument("--no-image", action="store_true", help="不画叠加图")
    parser.add_argument("--image-dir", default=str(DEFAULT_IMAGE_DIR), help="叠加图输出目录")
    parser.add_argument("--notes", action="store_true", help="额外打印逐音明细（x/y/step/pitch/evidence）")
    parser.add_argument("--baseline", default=None,
                        help="改动前的报告 JSON（如 out/review/baseline_pre_accidental.json）；给了就打印逐盒/逐音 diff")
    args = parser.parse_args(argv)

    from tests.fixtures.staff import load_cases  # noqa: PLC0415

    all_cases = load_cases()
    if not all_cases:
        print("没有样本：tests/fixtures/staff/manifest.json 不存在", file=sys.stderr)
        return 2
    total_boxes = sum(len(case.measures) for case in all_cases)
    cases = all_cases
    if args.system:
        cases = [
            case for case in cases
            if any(token in case.name for token in args.system)
        ]
        if not cases:
            print(f"--system 没匹配到样本：{args.system}", file=sys.stderr)
            return 2

    try:
        report = evaluate_cases(cases, total_boxes=total_boxes)
    except ImportError as exc:
        print(f"被测模块还没实现（等 staff-geometer）：{exc}", file=sys.stderr)
        return 2
    except FileNotFoundError as exc:
        print(f"样本文件缺失：{exc}", file=sys.stderr)
        return 2

    if args.notes:
        _print_notes(report)
    _print_table(report)
    _print_summary(report)

    if args.baseline:
        baseline_path = Path(args.baseline)
        if not baseline_path.exists():
            print(f"基线报告不存在：{baseline_path}", file=sys.stderr)
            return 2
        baseline = json.loads(baseline_path.read_text(encoding="utf-8"))
        diff = compare_reports(baseline, report)
        _print_baseline_diff(diff)
        report["baselineDiff"] = diff

    if args.json:
        path = Path(args.json)
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(json.dumps(report, ensure_ascii=False, indent=1), encoding="utf-8")
        print(f"\n完整报告：{path}")
    if not args.no_image:
        image_dir = Path(args.image_dir)
        for case, system in zip(cases, report["systems"]):
            if system.get("error"):
                continue
            out_path = image_dir / f"staff_heads_{case.name.split('_')[-1]}.png"
            print(f"叠加图：{draw_overlay(case, system, out_path)}")

    passed = all(gate["pass"] for gate in report["gates"].values())
    return 0 if passed else 1


if __name__ == "__main__":
    raise SystemExit(main())
