"""用真值审计过的标签重建干净字形清单，并重新生成 SVG 资产（GP 默认 + Клетка 两套）。

GP 套 = ND-v2 + 六兆年（同一刻印字体，标签来自真值逐位对齐）；
Клетка 套 = Клетка（字体不同；标签来自模型 digit 的类 medoid，只覆盖它实际出现的 3/5/6）。
X 用六兆年里找到的 2 个真实 X；括号用 32 个真实括号按重心分左右。
"""

from __future__ import annotations

import importlib.util
import json
import sys
from collections import Counter, defaultdict
from pathlib import Path

import cv2
import numpy as np

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "src"))

spec = importlib.util.spec_from_file_location("check_glyphs", ROOT / "tools" / "review" / "check_glyphs.py")
tool = importlib.util.module_from_spec(spec)
spec.loader.exec_module(tool)

from aiaomr.kernel.config import load_config  # noqa: E402
from aiaomr.score.locate.tab.digits import crop_layout, ink_mask, scan_blocks_in_crop  # noqa: E402
from aiaomr.score.locate.tab.glyphs import normalize, template_priors  # noqa: E402

ASSETS = ROOT / "assets" / "glyphs"
OUT = ROOT / "out" / "glyph-clean"
X_PRIOR = template_priors()["X"]
RUNS = {
    "ND-v2": (ROOT / "out" / "nd-rerun-v2", ROOT / "out" / "tmp" / "nd_truth_rerun.json"),
    "六兆年": (ROOT / "out" / "p1" / "六兆年", ROOT / "out" / "p1" / "六兆年" / "truth.json"),
    "Клетка": (ROOT / "out" / "p1" / "Клетка", None),
}
# 括号只取字形，不用它的标签；旧 ND run 与新版同一刻印字体，可以并进来扩大括号样本。
PAREN_RUNS = [ROOT / "out" / "nd-rerun-v2", ROOT / "out" / "p1" / "NIGHT DANCER",
              ROOT / "out" / "p1" / "六兆年", ROOT / "out" / "p1" / "Клетка"]


def sim(a: np.ndarray, b: np.ndarray) -> float:
    denominator = float(np.linalg.norm(a) * np.linalg.norm(b))
    return float(np.dot(a.ravel(), b.ravel()) / denominator) if denominator else 0.0


def medoid(masks: list[np.ndarray]) -> np.ndarray:
    normalized = [normalize(mask) for mask in masks]
    best_index, best = 0, -2.0
    for index, mask in enumerate(normalized):
        score = float(np.mean([sim(mask, other) for other in normalized]))
        if score > best:
            best_index, best = index, score
    return masks[best_index]


def contours_to_svg(mask: np.ndarray, size: int = 100, pad: int = 3) -> str:
    binary = (mask > 0).astype(np.uint8)
    contours, hierarchy = cv2.findContours(binary, cv2.RETR_CCOMP, cv2.CHAIN_APPROX_SIMPLE)
    height, width = binary.shape
    scale = (size - 2 * pad) / max(height, width)
    offset_x = (size - width * scale) / 2.0
    offset_y = (size - height * scale) / 2.0

    def path_of(contour) -> str:
        approx = cv2.approxPolyDP(contour, 0.65, True)
        points = [(offset_x + float(p[0][0]) * scale, offset_y + float(p[0][1]) * scale) for p in approx]
        if len(points) < 3:
            return ""
        commands = [f"M {points[0][0]:.1f},{points[0][1]:.1f}"]
        commands += [f"L {x:.1f},{y:.1f}" for x, y in points[1:]]
        commands.append("Z")
        return " ".join(commands)

    if hierarchy is None:
        return ""
    parts = []
    for index, contour in enumerate(contours):
        fill = "#fff" if hierarchy[0][index][3] >= 0 else "#000"
        path = path_of(contour)
        if path:
            parts.append(f'<path d="{path}" fill="{fill}" />')
    return "\n  ".join(parts)


def write_svg(path: Path, body: str) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(
        f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 100 100">\n  {body}\n</svg>\n',
        encoding="utf-8",
    )


def collect_gp(run_name: str, run_dir: Path, truth_path: Path) -> dict:
    tab = tool.collect_tab_facts(run_dir)
    run = tool.load_run(run_dir)
    mapping = tool.display_mapping(run)
    truth = json.loads(Path(truth_path).read_text(encoding="utf-8"))
    truth_order = {
        int(measure["index"]): [int(n["fret"]) for beat in measure.get("beats", [])
                                 for n in beat.get("notes", [])]
        for measure in truth["measures"]
    }
    masks_by_block: dict[tuple[int, int, int], np.ndarray] = {}
    for sample in tab.samples:
        parts = sample.origin.rsplit(":", 3)
        if len(parts) != 4:
            continue
        measure_index, block_index, glyph_index = int(parts[1]), int(parts[2]), int(parts[3])
        masks_by_block[(measure_index, block_index, glyph_index)] = sample.raw
    collected: dict[str, list[tuple[np.ndarray, str]]] = defaultdict(list)
    stats = Counter()
    for bar, pair in mapping.items():
        if len(pair) != 1:
            continue
        expected = truth_order.get(pair[0])
        blocks = tab.blocks_by_measure.get(bar) or []
        if expected is None or len(blocks) != len(expected):
            continue
        for block_index, block in enumerate(blocks):
            truth_fret = expected[block_index]
            text = str(truth_fret)
            if len(text) != block["glyphs"]:
                continue
            for glyph_index, char in enumerate(text):
                mask = masks_by_block.get((bar, block_index, glyph_index))
                if mask is None:
                    continue
                label = char
                if block["glyphs"] == 1 and sim(normalize(mask), X_PRIOR) >= 0.94:
                    label = "X"
                collected[label].append(
                    (mask, f"{run_name}:m{bar}:b{block_index}:g{glyph_index}")
                )
                stats[label] += 1
    print(run_name, "truth-labeled:", dict(sorted(stats.items())))
    return collected


def collect_parens(run_dir: Path) -> tuple[list[np.ndarray], list[np.ndarray]]:
    """返回 (左括号, 右括号) 的原始掩码。"""
    cfg = load_config("deepseek_flash")
    run = tool.load_run(run_dir)
    tasks, systems, images = tool.build_inputs(run, cfg)
    lefts, rights = [], []
    for task in tasks:
        image = images.get(task.callId)
        if image is None:
            continue
        system = systems.get((int(task.hints.get("page", 1)), int(task.hints.get("system", task.system))))
        if system is None:
            continue
        layout = crop_layout(system, task.crop.box, image_width=int(image.shape[1]),
                             has_strip=bool(task.hints.get("hasStrip")),
                             strip_px=float(task.hints.get("stripPx", 0)))
        blocks = scan_blocks_in_crop(image, layout, len(system.tabLines))
        spacing = layout.spacing(int(image.shape[0]))
        if spacing <= 1.0:
            continue
        ink = ink_mask(image).astype(np.uint8)
        for block in blocks:
            if not block.tied:
                continue
            top = max(0, int(block.top - 0.2 * spacing))
            bottom = min(image.shape[0], int(block.bottom + 0.2 * spacing))
            left = max(0, int(block.left - 1.6 * spacing))
            right = min(image.shape[1], int(block.right + 1.6 * spacing))
            region = ink[top:bottom, left:right]
            count, labels, stats, _c = cv2.connectedComponentsWithStats(region, connectivity=8)
            for index in range(1, count):
                width = int(stats[index, cv2.CC_STAT_WIDTH])
                height = int(stats[index, cv2.CC_STAT_HEIGHT])
                if width > 0.35 * spacing or not (0.8 * spacing <= height <= 1.7 * spacing):
                    continue
                x = int(stats[index, cv2.CC_STAT_LEFT])
                y = int(stats[index, cv2.CC_STAT_TOP])
                mask = (labels[y:y + height, x:x + width] == index).astype(np.uint8)
                if mask.sum() < 0.02 * spacing * spacing:
                    continue
                ys, xs = np.nonzero(mask)
                centroid = float(xs.mean() / max(1, mask.shape[1]))
                (lefts if centroid < 0.5 else rights).append(mask)
    return lefts, rights


def main() -> int:
    gp: dict[str, list[tuple[np.ndarray, str]]] = defaultdict(list)
    for name, (run_dir, truth_path) in RUNS.items():
        if truth_path is None or name == "Клетка":
            continue
        for label, samples in collect_gp(name, run_dir, truth_path).items():
            gp[label].extend(samples)
    # 括号
    lefts, rights = [], []
    for run_dir in PAREN_RUNS:
        if (run_dir / "pageset.json").exists():
            l, r = collect_parens(run_dir)
            lefts.extend(l)
            rights.extend(r)
    print("parens left/right", len(lefts), len(rights))

    # GP 套
    OUT.mkdir(parents=True, exist_ok=True)
    clean_report = {}
    for label in sorted(gp):
        samples = gp[label]
        masks = [mask for mask, _origin in samples]
        write_svg(ASSETS / f"{label}.svg", contours_to_svg(medoid(masks)))
        folder = OUT / "gp" / label
        folder.mkdir(parents=True, exist_ok=True)
        for index, (mask, origin) in enumerate(samples):
            cv2.imwrite(str(folder / f"{index:04d}.png"),
                        ((1 - mask) * 255).astype(np.uint8))
        clean_report[label] = {"count": len(samples),
                               "samples": [origin for _mask, origin in samples]}
    write_svg(ASSETS / "paren-left.svg", contours_to_svg(medoid(lefts)))
    write_svg(ASSETS / "paren-right.svg", contours_to_svg(medoid(rights)))
    print("GP classes", {label: len(samples) for label, samples in sorted(gp.items())})

    # Клетка 套：按模型 digit 标签取类 medoid（字体不同）
    kletka_dir = ROOT / "out" / "p1" / "Клетка"
    kletka = tool.collect_tab_facts(kletka_dir)
    kletka_by_class: dict[str, list[np.ndarray]] = defaultdict(list)
    for sample in kletka.samples:
        kletka_by_class[sample.label].append(sample.raw)
    for label, masks in sorted(kletka_by_class.items()):
        write_svg(ASSETS / "kletka" / f"{label}.svg", contours_to_svg(medoid(masks)))
    print("Клетка classes", {label: len(masks) for label, masks in sorted(kletka_by_class.items())})

    # 预览
    rows = []
    for label in [str(d) for d in range(10)] + ["paren-left", "paren-right", "X"]:
        path = ASSETS / f"{label}.svg"
        if not path.exists():
            continue
        from aiaomr.score.locate.tab.glyph_svg import render

        template = render(path.read_text(encoding="utf-8"))
        cell = cv2.resize(((1 - template) * 255).astype(np.uint8), (56, 72), interpolation=cv2.INTER_NEAREST)
        rows.append(np.hstack([np.full((72, 70), 225, np.uint8), cell]))
    cv2.imwrite(str(ROOT / "out" / "tmp" / "clean_assets_preview.png"), np.vstack(rows))
    print("preview", ROOT / "out" / "tmp" / "clean_assets_preview.png")
    (OUT / "report.json").write_text(
        json.dumps({"gp": {label: data["count"] for label, data in clean_report.items()},
                    "gp_samples": clean_report,
                    "kletka": {label: len(masks) for label, masks in sorted(kletka_by_class.items())},
                    "parens": {"left": len(lefts), "right": len(rights)}},
                   ensure_ascii=False, indent=1), encoding="utf-8")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
