"""review 产物的查询/截图（生产工具，不进产品运行链）。

只读 ``assessment/review/``：列单元、折异常、按小节号找审核图坐标、裁一格图。
图只写到 ``build/tmp/inspect/``（生成物不落在 review 目录里）。

命令行入口：``python tools/assessment/review_inspect.py ...``
"""
from __future__ import annotations

import argparse
import json
import re
import sys
from pathlib import Path
from typing import Any

ROOT = Path(__file__).resolve().parents[2]
REVIEW_ROOT = ROOT / "assessment" / "review"
OUT_DIR = ROOT / "build" / "tmp" / "inspect"


def load_report(root: Path = REVIEW_ROOT) -> dict[str, Any]:
    path = Path(root) / "report.json"
    if not path.is_file():
        raise SystemExit(f"缺少 {path}；先跑 tools/assessment/run_assessment.py")
    return json.loads(path.read_text(encoding="utf-8"))


def unit_report(report: dict[str, Any], unit_id: str) -> dict[str, Any]:
    for unit in report.get("units") or []:
        if unit.get("id") == unit_id:
            return unit
    known = ", ".join(str(unit.get("id")) for unit in report.get("units") or [])
    raise SystemExit(f"未知单元 {unit_id}；本次 review 里有: {known}")


def unit_dir(unit: dict[str, Any]) -> Path:
    path = Path(str(unit.get("review_dir") or ""))
    return path if path.is_absolute() else ROOT / path


def load_json(path: Path) -> Any:
    path = Path(path)
    return json.loads(path.read_text(encoding="utf-8")) if path.is_file() else None


def measures(unit: dict[str, Any]) -> list[dict[str, Any]]:
    doc = load_json(unit_dir(unit) / "json" / "skeleton.json") or {}
    return sorted(doc.get("measures") or [], key=lambda item: int(item.get("index") or 0))


def measure_boxes(unit: dict[str, Any]) -> dict[int, dict[str, Any]]:
    """measure 序号 → {image, bbox}；bbox 是审核图坐标 [x0,y0,x1,y1]。"""
    doc = load_json(unit_dir(unit) / "json" / "annotations.measure.review.json") or {}
    boxes: dict[int, dict[str, Any]] = {}
    for item in doc.get("items") or []:
        label = str(item.get("label") or "")
        if item.get("kind") != "measure" or not label.startswith("M"):
            continue
        try:
            # 标签可能是 M<cell>、M<cell> p<printed>、M<cell> x<multi_rest>；定位仍按 cell。
            index = int(label[1:].split(" ", 1)[0])
        except ValueError:
            continue
        boxes[index] = {"image": str(item.get("image")),
                        "bbox": [int(value) for value in item.get("bbox") or []]}
    return boxes


def unit_corpus_dir(unit: dict[str, Any]) -> Path:
    """单元语料目录 assessment/<class>/<instrument>/<id>（review 目录不是语料目录）。"""
    return (ROOT / "assessment" / str(unit.get("class") or "")
            / str(unit.get("instrument") or "") / str(unit.get("id") or ""))


def truth_bars(unit: dict[str, Any]) -> list[dict[str, Any]]:
    """truth 的小节映射表；只读 JSON truth。

    ``truth.path`` 可能是仓库根相对（review 报告里的绝对化写法）或单元目录相对
    （manifest / expected 的写法），两种基准都试。顶层键 ``bars``（alphaTab 导出）与
    ``measures``（measure JSON truth）归一化成同一索引数组。

    ``truth.path`` 常指向 ``truth/<song>.gp``（GP7 二进制）或其它非 JSON 文件：
    这类 truth 明确跳过（返回空表，由印刷号/顺序回退定位），不把二进制按 UTF-8 解码。
    坏 JSON/不可读 JSON 同样跳过，避免 review_inspect 因 truth 形态崩溃。
    """
    truth = unit.get("truth")
    raw = truth.get("path") if isinstance(truth, dict) else None
    if not raw:
        return []
    for base in (ROOT, unit_corpus_dir(unit)):
        path = base / str(raw)
        if path.suffix.lower() != ".json" or not path.is_file():
            continue
        try:
            doc = json.loads(path.read_text(encoding="utf-8"))
        except (OSError, UnicodeDecodeError, json.JSONDecodeError):
            continue
        if not isinstance(doc, dict):
            continue
        bars = doc.get("bars")
        if not isinstance(bars, list):
            bars = doc.get("measures")
        if isinstance(bars, list):
            return bars
    return []


def cell_marks(unit: dict[str, Any], cell: int, origin: list[int] | None = None) -> list[dict]:
    """该格检出的标记；给了 origin（裁片框左上角）就换算成审核图绝对坐标。"""
    doc = load_json(unit_dir(unit) / "json" / "staff.json") or {}
    dx, dy = (origin[0], origin[1]) if origin else (0, 0)
    for item in doc.get("cells") or []:
        if int(item.get("index") or 0) != cell:
            continue
        marks = []
        for kind in ("noteheads", "flags", "beams", "stems", "accidentals", "dots"):
            for mark in item.get(kind) or []:
                box = mark.get("box")
                if isinstance(box, list) and len(box) >= 4:
                    marks.append({"kind": kind,
                                  "box": [box[0] + dx, box[1] + dy, box[2], box[3]]})
        return marks
    return []


def resolve_cell(unit: dict[str, Any], bar: int | None, cell: int | None) -> int:
    if cell is not None:
        return cell
    if bar is None:
        raise SystemExit("需要 --bar 或 --cell")
    unit_measures = measures(unit)
    bars = truth_bars(unit)
    if bars and len(bars) == len(unit_measures):
        mapping = {int(b["index"]): int(m["index"]) for m, b in zip(unit_measures, bars)
                   if b.get("index") is not None}
        if bar in mapping:
            return mapping[bar]
    # 无 truth（dev-only）或号不连续：按印刷号直接命中，再退“第 N 格”。
    exact = [int(m["index"]) for m in unit_measures if int(m.get("printed") or 0) == bar]
    if exact:
        return exact[0]
    if 1 <= bar <= len(unit_measures):
        return int(unit_measures[bar - 1]["index"])
    known = sorted({int(m.get("printed") or 0) for m in unit_measures if m.get("printed")})
    raise SystemExit(f"{unit['id']} 里找不到 bar {bar}；可用的印刷号: {known[:15]}...")


def anomalies(unit: dict[str, Any]) -> list[dict[str, Any]]:
    """失败/待办/记录项差异，一条一行：{kind, bar, detail}。"""
    rows: list[dict[str, Any]] = []
    for message in unit.get("failures") or []:
        rows.append({"kind": "fail", "bar": _bar_of(message), "detail": str(message)})
    for message in unit.get("pending") or []:
        rows.append({"kind": "pending", "bar": _bar_of(message), "detail": str(message)})
    for item in (unit.get("staff") or {}).get("count_mismatch") or []:
        rows.append({"kind": "staff_count", "bar": int(item.get("bar") or 0),
                     "detail": "{key}: expected={expected} actual={actual}".format(**item)})
    for name, metric in ((unit.get("measure") or {}).get("metrics") or {}).items():
        if metric.get("status") == "fail" or metric.get("observed") == "fail":
            rows.append({"kind": metric.get("status"), "bar": 0,
                         "detail": f"{name}: {metric.get('detail', '')}"})
    for cell in (unit.get("measure") or {}).get("diff_cells") or []:
        rows.append({"kind": "measure_cell", "bar": int(cell),
                     "detail": f"diff cell {cell}"})
    return rows


def _bar_of(message: str) -> int:
    found = re.search(r"\bbar\s*(\d+)", str(message))
    return int(found.group(1)) if found else 0


def crop(unit: dict[str, Any], cell: int, pad: int, scale: float, out: Path | None) -> Path:
    box = measure_boxes(unit).get(cell)
    if box is None:
        raise SystemExit(f"{unit['id']} 的审核图里没有 M{cell} 的框")
    try:
        from PIL import Image
    except ImportError as error:  # pragma: no cover
        raise SystemExit("需要 Pillow 才能截图（.venv 里已装）") from error
    source = Image.open(str(unit_dir(unit) / box["image"]))
    x0 = max(0, box["bbox"][0] - pad)
    y0 = max(0, box["bbox"][1] - pad)
    x1 = min(source.width, box["bbox"][2] + pad)
    y1 = min(source.height, box["bbox"][3] + pad)
    image = source.crop((x0, y0, x1, y1))
    if scale != 1.0:
        image = image.resize((max(1, int(image.width * scale)), max(1, int(image.height * scale))))
    target = Path(out) if out else OUT_DIR / f"{unit['id']}_M{cell}.png"
    target.parent.mkdir(parents=True, exist_ok=True)
    image.save(str(target))
    return target


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="review 查询/截图（只读 review，图写 build/tmp）")
    parser.add_argument("--review-root", help="review 根目录（默认 assessment/review）")
    sub = parser.add_subparsers(dest="command", required=True)

    units = sub.add_parser("units", help="单元与关键计数")
    units.add_argument("--json", action="store_true")

    bad = sub.add_parser("anomalies", help="失败/待办/记录项差异")
    bad.add_argument("units", nargs="*", help="只列这些单元（默认全部）")
    bad.add_argument("--json", action="store_true")

    locate = sub.add_parser("locate", help="小节号/格号 → 审核图 + 框")
    locate.add_argument("unit")
    locate.add_argument("--bar", type=int)
    locate.add_argument("--cell", type=int)
    locate.add_argument("--json", action="store_true")

    clip = sub.add_parser("crop", help="按框截一张 PNG")
    clip.add_argument("unit")
    clip.add_argument("--bar", type=int)
    clip.add_argument("--cell", type=int)
    clip.add_argument("--pad", type=int, default=40)
    clip.add_argument("--scale", type=float, default=1.0)
    clip.add_argument("--out")

    page = sub.add_parser("page", help="列页图 / 导缩略图")
    page.add_argument("unit")
    page.add_argument("--page", type=int, help="第几张（1 起）")
    page.add_argument("--scale", type=float, default=0.5)
    page.add_argument("--out")

    args = parser.parse_args(argv)
    root = Path(args.review_root) if args.review_root else REVIEW_ROOT
    report = load_report(root)

    if args.command == "units":
        if args.json:
            print(json.dumps(report.get("units") and
                             [{key: unit.get(key) for key in ("id", "class", "status")}
                              for unit in report["units"]], ensure_ascii=False))
            return 0
        summary = report.get("summary") or {}
        print(f"run={report.get('run_name')} until={report.get('until')} "
              f"pass={summary.get('pass')}/{summary.get('units')}")
        print(f"{'unit':<24}{'cls':<5}{'status':<7}{'systems':>8}{'cells':>7}{'notes':>7}")
        for unit in report.get("units") or []:
            done = {event.get("event"): event.get("data") or {}
                    for event in unit.get("events") or []}
            cell = done.get("measure.done") or {}
            print(f"{unit.get('id', ''):<24}{unit.get('class', ''):<5}{unit.get('status', ''):<7}"
                  f"{(done.get('skeleton.done') or {}).get('systems', '-'):>8}"
                  f"{cell.get('cells', '-'):>7}{cell.get('notes', '-'):>7}")
        return 0

    if args.command == "anomalies":
        chosen = ([unit_report(report, unit_id) for unit_id in args.units] if args.units
                  else list(report.get("units") or []))
        rows = [{"unit": unit.get("id"), "items": items}
                for unit in chosen for items in [anomalies(unit)] if items]
        if args.json:
            print(json.dumps(rows, ensure_ascii=False, indent=2))
            return 0
        if not rows:
            print("没有失败/待办项")
            return 0
        for entry in rows:
            print(f"== {entry['unit']}")
            for row in entry["items"]:
                print(f"   [{row['kind']}] {('bar ' + str(row['bar'])) if row['bar'] else '-'}: "
                      f"{row['detail']}")
        return 0

    unit = unit_report(report, args.unit)
    if args.command == "page":
        pages = sorted(unit_dir(unit).glob("page_*.review.png"))
        if not pages:
            raise SystemExit(f"{unit['id']} 没有 page_*.review.png")
        if args.page is None:
            for path in pages:
                print(path)
            return 0
        from PIL import Image
        image = Image.open(str(pages[args.page - 1]))
        scaled = image.resize((max(1, int(image.width * args.scale)),
                               max(1, int(image.height * args.scale))))
        out = Path(args.out) if args.out else OUT_DIR / f"{unit['id']}_page{args.page}.png"
        out.parent.mkdir(parents=True, exist_ok=True)
        scaled.save(str(out))
        print(out)
        return 0

    truth = unit.get("truth")
    truth_path = str(truth.get("path") or "") if isinstance(truth, dict) else ""
    if truth_path and Path(truth_path).suffix.lower() != ".json":
        print(f"[review_inspect] {unit.get('id')}: truth 不是 JSON（{truth_path}），"
              "跳过 truth 小节映射，按印刷号/顺序定位", file=sys.stderr)
    cell = resolve_cell(unit, args.bar, getattr(args, "cell", None))
    if args.command == "crop":
        print(crop(unit, cell, args.pad, args.scale, Path(args.out) if args.out else None))
        return 0

    box = measure_boxes(unit).get(cell)
    if box is None:
        raise SystemExit(f"{unit['id']} 的审核图里没有 M{cell} 的框")
    info = {"unit": unit.get("id"), "cell": cell, "image": str(unit_dir(unit) / box["image"]),
            "bbox": box["bbox"], "marks": cell_marks(unit, cell, box["bbox"])}
    if args.json:
        print(json.dumps(info, ensure_ascii=False, indent=2))
        return 0
    print(f"{info['unit']} cell=M{cell} -> {info['image']}")
    print(f"  bbox={info['bbox']}")
    for mark in info["marks"][:12]:
        print(f"  mark {mark['kind']:<12} {mark['box']}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
