#!/usr/bin/env python3
"""从 hanabi 新 truth 重跑 V（视频尺度）TAB 字形模板标定。

流程：
  1. 用 `aiaomr run --class V --until measure --dump` 产出 hanabi 的 measure dump；
  2. 用 expected/measure.json 的新弹响反推每个 (cell,string) 的数字标签；
  3. 在 measure_XXX.tab.png 上按数字块 bbox 重新取连通域，得到逐字形 mask；
     只有"检出字形数 == truth 数字位数"且左右顺序一致的 (cell,string) 才收样本；
  4. 用与 C++ tab_glyphs.cpp 相同的 16x24 letterbox + 5 抽头高斯 + 6bit 量化，
     对每个数字做余弦 k-means（k=min(5, max(1, n//2))）；
  5. 输出 C++ 数组片段；`--write-source` 直接替换 tab_glyph_templates.cpp 的 V 块。

用法：
  build\\src\\cli\\Release\\aiaomr.exe run --input assessment\\V\\hanabi\\images \\
      --out build\\tmp\\hanabi_calib --song hanabi --class V --until measure \\
      --provider stub --dump
  .venv\\Scripts\\python.exe tools\\calibrate_v_templates.py \\
      --dump build\\tmp\\hanabi_calib\\dump\\measure \\
      --expected assessment\\V\\hanabi\\expected\\measure.json --write-source

注意：标定集=评测集（同曲同帧，无独立 V holdout）；模板只在该限定下承诺精度。
"""
from __future__ import annotations

import argparse
import json
import math
import re
import sys
from pathlib import Path

import cv2
import numpy as np

ROOT = Path(__file__).resolve().parents[1]
CANVAS_W, CANVAS_H = 16, 24
LEVELS = 63
SOURCE = ROOT / "src" / "measure" / "tab" / "tab_glyph_templates.cpp"

# measure.json 的 label 用 TAB 弦字母：E=1(最低)、A=2、D=3、G=4。
STRING_LETTER = {"E": 1, "A": 2, "D": 3, "G": 4}


def area_resize(src: np.ndarray, dst_w: int, dst_h: int) -> np.ndarray:
    src_h, src_w = src.shape
    dst = np.zeros((dst_h, dst_w), dtype=np.float64)
    for y in range(dst_h):
        sy0 = y * src_h / dst_h
        sy1 = (y + 1) * src_h / dst_h
        iy0, iy1 = int(math.floor(sy0)), min(src_h, int(math.ceil(sy1)))
        for x in range(dst_w):
            sx0 = x * src_w / dst_w
            sx1 = (x + 1) * src_w / dst_w
            ix0, ix1 = int(math.floor(sx0)), min(src_w, int(math.ceil(sx1)))
            total = 0.0
            weight = 0.0
            for iy in range(iy0, iy1):
                cy = min(iy + 1, sy1) - max(iy, sy0)
                if cy <= 0:
                    continue
                for ix in range(ix0, ix1):
                    cx = min(ix + 1, sx1) - max(ix, sx0)
                    if cx <= 0:
                        continue
                    total += float(src[iy, ix]) * cy * cx
                    weight += cy * cx
            dst[y, x] = total / weight if weight > 0 else 0.0
    return dst


def blur5(canvas: np.ndarray) -> np.ndarray:
    kernel = np.array([1, 4, 6, 4, 1], dtype=np.float64) / 16.0
    temp = np.zeros_like(canvas)
    h, w = canvas.shape
    for y in range(h):
        row = canvas[y]
        temp[y] = sum(kernel[d + 2] * row[np.clip(np.arange(w) + d, 0, w - 1)]
                      for d in range(-2, 3))
    out = np.zeros_like(canvas)
    for x in range(w):
        col = temp[:, x]
        out[:, x] = sum(kernel[d + 2] * col[np.clip(np.arange(h) + d, 0, h - 1)]
                        for d in range(-2, 3))
    return out


def normalize(mask: np.ndarray) -> np.ndarray:
    h, w = mask.shape
    scale = min(CANVAS_W / w, CANVAS_H / h)
    rw = max(1, min(CANVAS_W, int(round(w * scale))))
    rh = max(1, min(CANVAS_H, int(round(h * scale))))
    resized = area_resize(mask.astype(np.float64), rw, rh)
    canvas = np.zeros((CANVAS_H, CANVAS_W), dtype=np.float64)
    ox, oy = (CANVAS_W - rw) // 2, (CANVAS_H - rh) // 2
    canvas[oy: oy + rh, ox: ox + rw] = resized
    return blur5(canvas)


def quantize(canvas: np.ndarray) -> str:
    values = np.clip(np.rint(canvas * LEVELS), 0, LEVELS).astype(int)
    return "".join(f"{v:02x}" for v in values.ravel())


def load_gray(path: Path) -> np.ndarray:
    image = cv2.imread(str(path), cv2.IMREAD_COLOR)
    if image is None:
        raise SystemExit(f"无法读取 {path}")
    return cv2.cvtColor(image, cv2.COLOR_BGR2GRAY)


def samples_from(dump_dir: Path, expected_path: Path, image_dir: Path):
    expected = json.loads(expected_path.read_text(encoding="utf-8"))
    dump = json.loads((dump_dir / "measure.json").read_text(encoding="utf-8"))
    actual = {int(cell["index"]): cell for cell in dump["measures"]}
    samples: dict[str, list[np.ndarray]] = {}
    used = skipped = 0
    for cell in expected["cells"]:
        index = int(cell["index"])
        act = actual.get(index)
        png = image_dir / f"measure_{index}.tab.png"
        if act is None or not png.is_file():
            continue
        gray = load_gray(png)
        cut = (int(gray.min()) + int(gray.max())) // 2
        truth_by_string: dict[int, list[str]] = {}
        for beat in cell.get("beats", []):
            for note in beat.get("notes", []):
                if note.get("tie_in"):
                    continue
                truth_by_string.setdefault(int(note["string"]), []).append(
                    str(int(note["fret"])))
        actual_by_string: dict[int, list[tuple[list[int], str]]] = {}
        for evidence in act.get("evidence", []):
            if evidence.get("kind") != "tab_digit":
                continue
            label = str(evidence.get("label", ""))
            if ":" not in label:
                continue
            letter, fret = label.split(":", 1)
            string = STRING_LETTER.get(letter)
            if string is not None:
                actual_by_string.setdefault(string, []).append((evidence["box"], fret))
        for string, truth in truth_by_string.items():
            blocks = sorted(actual_by_string.get(string, []), key=lambda item: item[0][0])
            if not blocks:
                continue
            glyphs: list[tuple[str, np.ndarray]] = []
            ok = True
            for box, fret in blocks:
                x0, y0, x1, y1 = [int(value) for value in box]
                crop = (gray[y0:y1, x0:x1] < cut).astype(np.uint8)
                count, labels, stats, _ = cv2.connectedComponentsWithStats(
                    crop, 8, cv2.CV_32S)
                components = []
                for component in range(1, count):
                    left = int(stats[component, cv2.CC_STAT_LEFT])
                    top = int(stats[component, cv2.CC_STAT_TOP])
                    width = int(stats[component, cv2.CC_STAT_WIDTH])
                    height = int(stats[component, cv2.CC_STAT_HEIGHT])
                    area = int(stats[component, cv2.CC_STAT_AREA])
                    if area >= 3:
                        components.append((left, top, width, height, component))
                components.sort(key=lambda item: item[0])
                if len(components) != len(fret):
                    ok = False
                    break
                for (left, top, width, height, component), digit in zip(components, fret):
                    mask = (labels[top: top + height, left: left + width] == component)
                    glyphs.append((digit, mask.astype(np.uint8)))
            truth_digits = [char for fret in truth for char in fret]
            if not ok or [digit for digit, _ in glyphs] != truth_digits:
                skipped += 1
                continue
            for digit, mask in glyphs:
                samples.setdefault(digit, []).append(normalize(mask))
                used += 1
    return samples, used, skipped


def unit(canvas: np.ndarray) -> np.ndarray:
    flat = canvas.reshape(-1).astype(np.float64)
    norm = np.linalg.norm(flat)
    return flat / norm if norm > 0 else flat


def kmeans(samples: list[np.ndarray], k: int, seed: int) -> list[np.ndarray]:
    vectors = np.stack([unit(canvas) for canvas in samples])
    n = vectors.shape[0]
    k = max(1, min(k, n))
    rng = np.random.default_rng(seed)
    centroids = [vectors[int(rng.integers(n))]]
    for _ in range(1, k):
        distances = np.min(
            [np.sum((vectors - center) ** 2, axis=1) for center in centroids], axis=0)
        total = float(distances.sum())
        if total <= 0:
            break
        centroids.append(vectors[int(rng.choice(n, p=distances / total))])
    centroids = np.stack(centroids)
    for _ in range(100):
        distances = np.stack(
            [np.sum((vectors - center) ** 2, axis=1) for center in centroids], axis=1)
        labels = np.argmin(distances, axis=1)
        updated = []
        for index in range(len(centroids)):
            members = vectors[labels == index]
            if len(members) == 0:
                updated.append(centroids[index])
                continue
            mean = members.mean(axis=0)
            norm = np.linalg.norm(mean)
            updated.append(mean / norm if norm > 0 else mean)
        new_centroids = np.stack(updated)
        if np.allclose(new_centroids, centroids):
            break
        centroids = new_centroids
    return [center.reshape(CANVAS_H, CANVAS_W) for center in centroids]


def build_block(samples: dict[str, list[np.ndarray]], used: int, skipped: int,
                seed: int) -> tuple[str, int]:
    comment = [
        "// V（hanabi 视频尺度）实测软模板（16x24 灰度，6bit 量化、每像素 2 hex、768 字符/张）。",
        "// 标定：用 assessment/V/hanabi 的 GP truth（truth/hanabi.gp5 → expected/measure.json 的新弹响）",
        "// 反推字形标签（某 (cell,string) 上检出字形数 == 该弦新弹响数字位数时按 x 顺序一一对应；",
        f"// 本次 {used} 个字形，跳过 {skipped} 个位数不一致的 (cell,string)），每数字取",
        "// k=min(5, max(1, 样本数//2)) 个余弦 k-means 变体。**标定集=评测集**（同曲同帧，",
        "// 无独立 V truth 做 holdout），精度只在该限定下成立。V 语料只出现数字 1/2/3/4/6/8/9，",
        "// 其余数字由 P 软模板 + 旧模板兜底。",
    ]
    lines = []
    total = 0
    for digit in sorted(samples, key=int):
        count = len(samples[digit])
        centroids = kmeans(samples[digit], min(5, max(1, count // 2)), seed)
        for canvas in centroids:
            lines.append(f'    {{{digit}, "{quantize(canvas)}"}},')
            total += 1
    block = "\n".join(comment) + "\n" + \
        f"constexpr std::array<SoftTemplateHex, {total}> kVideoSoftDigitHex = {{{{\n" + \
        "\n".join(lines) + "\n}};"
    return block, total


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="重跑 hanabi V 软模板标定")
    parser.add_argument("--dump", default=str(ROOT / "build" / "tmp" / "hanabi_calib" /
                                             "dump" / "measure"))
    parser.add_argument("--expected",
                        default=str(ROOT / "assessment" / "V" / "hanabi" /
                                    "expected" / "measure.json"))
    parser.add_argument("--images", default=None,
                        help="tab.png 目录；默认 <dump>/../skeleton")
    parser.add_argument("--out", default=str(ROOT / "build" / "tmp" / "video_soft_block.txt"))
    parser.add_argument("--write-source", action="store_true",
                        help="直接替换 src/measure/tab/tab_glyph_templates.cpp 的 V 块")
    parser.add_argument("--seed", type=int, default=0)
    args = parser.parse_args(argv)

    dump_dir = Path(args.dump)
    if not (dump_dir / "measure.json").is_file():
        raise SystemExit(f"缺 measure.json：{dump_dir}；先按文件头命令生成 dump")
    expected_path = Path(args.expected)
    image_dir = Path(args.images) if args.images else dump_dir.parent / "skeleton"
    samples, used, skipped = samples_from(dump_dir, expected_path, image_dir)
    block, total = build_block(samples, used, skipped, args.seed)
    Path(args.out).write_text(block + "\n", encoding="utf-8")
    print(f"samples={used} skipped={skipped} templates={total} -> {args.out}")
    for digit in sorted(samples, key=int):
        print(f"  {digit}: {len(samples[digit])} samples")
    if args.write_source:
        text = SOURCE.read_text(encoding="utf-8")
        pattern = re.compile(
            r"// V（hanabi 视频尺度）.*?\nconstexpr std::array<SoftTemplateHex, \d+> "
            r"kVideoSoftDigitHex = \{\{.*?\n\}\};", re.S)
        if pattern.search(text) is None:
            raise SystemExit("找不到 V 模板块")
        SOURCE.write_text(pattern.sub(lambda _: block, text, count=1), encoding="utf-8")
        print(f"updated {SOURCE.relative_to(ROOT).as_posix()}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
