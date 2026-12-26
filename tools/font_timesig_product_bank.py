#!/usr/bin/env python3
"""Generate the product-space BLSME time-signature digit bank (dev-only).

Product candidates are binary InkBand bits (gray < cut, staff-line erased) normalized by
``normalize_mask``: tight ink bbox -> uniform 16x24 INTER_AREA resize -> centered ->
Gaussian sigma 0.8 -> GlyphCanvas float space.  This tool renders the five BLSME fonts'
``timeSig0``..``timeSig9`` (SMuFL U+E080..U+E089), binarizes them, runs the same product
normalization in Python/OpenCV, and selects per-digit mean prototypes:

  * K in {2, 3}; exhaustive over all unlabeled partitions of the five fonts;
  * prototype = mean of the member product-space canvases (stored as uint16 soft values
    v/65535, decoded to float);
  * in-set coverage = cosine(canvas, prototype), min over the five fonts (worst), ties by
    mean coverage then canonical group order;
  * choose K=2 if its worst coverage >= --coverage-target (0.95), else K=3.

The first candidate of each digit slice (candidate 0) is the PROPOSAL prototype; the
remaining candidates are verifier-only.  Outputs (default under build/tmp .../p0):

  timesig_digit_template_data.inc   compact C++ include (begin/count + hex prototypes)
  manifest.json                     fonts/versions, clusters, coverage, K comparison,
                                    closed-set full-scan and proposal-only diagnostics
  summary.txt                       human-readable selection report
  contact_sheet.png                 16x24 prototypes (upscaled) + per-font source glyphs

No product code reads this output yet; the font binaries are not shipped in the repo.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import math
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))

import cv2
import numpy as np
from PIL import Image, ImageDraw, ImageFont

from font_templates import (
    ABBREVIATIONS,
    FONT_FILES,
    render_glyph,
    set_partitions,
)

CANVAS_W = 16
CANVAS_H = 24
BLUR_SIGMA = 0.8
VALUE_SCALE = 65535.0
DIGIT_CODEPOINT = 0xE080
COVERAGE_TARGET = 0.95


def lround(value: float) -> int:
    # C++ std::lround: halfway away from zero (all call sites are non-negative).
    return int(math.floor(value + 0.5)) if value >= 0.0 else -int(math.floor(-value + 0.5))


def product_normalize(binary: np.ndarray) -> np.ndarray:
    """Mimic skeleton ``normalize_mask``: binary bits -> 16x24 float canvas."""
    bits = np.asarray(binary, dtype=np.uint8)
    height, width = bits.shape
    mask = bits.astype(np.float32)
    scale = min(CANVAS_W / float(width), CANVAS_H / float(height))
    new_width = max(1, lround(width * scale))
    new_height = max(1, lround(height * scale))
    resized = cv2.resize(mask, (new_width, new_height), interpolation=cv2.INTER_AREA)
    full = np.zeros((CANVAS_H, CANVAS_W), dtype=np.float32)
    offset_x = (CANVAS_W - new_width) // 2
    offset_y = (CANVAS_H - new_height) // 2
    full[offset_y:offset_y + new_height, offset_x:offset_x + new_width] = resized
    blurred = cv2.GaussianBlur(full, (0, 0), BLUR_SIGMA)
    return np.asarray(blurred, dtype=np.float32)


def font_digit_binary(fonts_dir: Path, font: str, digit: int, threshold: float) -> np.ndarray:
    image = render_glyph(fonts_dir / FONT_FILES[font], DIGIT_CODEPOINT + digit)
    alpha = np.asarray(image, dtype=np.uint8).astype(np.float32) / 255.0
    binary = (alpha >= threshold).astype(np.uint8)
    ys, xs = np.nonzero(binary)
    if len(ys) == 0:
        raise ValueError(f"empty binarized glyph {font} digit {digit}")
    return binary[ys.min():ys.max() + 1, xs.min():xs.max() + 1]


def quantize_canvas(canvas: np.ndarray) -> np.ndarray:
    scaled = np.asarray(canvas, dtype=np.float64) * VALUE_SCALE
    return np.clip(np.floor(scaled + 0.5), 0, 65535).astype(np.uint16)


def decode_canvas(quantized: np.ndarray) -> np.ndarray:
    return (quantized.astype(np.float32) / np.float32(VALUE_SCALE)).reshape(CANVAS_H, CANVAS_W)


def cosine(a: np.ndarray, b: np.ndarray) -> float:
    av = np.asarray(a, dtype=np.float64).ravel()
    bv = np.asarray(b, dtype=np.float64).ravel()
    denominator = math.sqrt(float(np.dot(av, av))) * math.sqrt(float(np.dot(bv, bv)))
    if denominator <= 0.0:
        return 0.0
    return float(np.dot(av, bv)) / denominator


def canonical_groups(groups, fonts):
    ordered = [tuple(sorted(group, key=fonts.index)) for group in groups]
    return sorted(ordered, key=lambda group: fonts.index(group[0]))


def evaluate_partition(glyphs: dict[str, np.ndarray], groups, fonts) -> dict:
    prototypes = []
    for group in groups:
        mean = np.mean([glyphs[font].astype(np.float64) for font in group], axis=0)
        quant = quantize_canvas(mean)
        prototypes.append(decode_canvas(quant).astype(np.float64))
    scores = {
        font: max(cosine(glyphs[font], proto) for proto in prototypes) for font in fonts
    }
    worst = min(scores.values())
    mean_score = sum(scores.values()) / len(scores)
    return {
        "groups": [list(group) for group in groups],
        "prototypes_float": [np.asarray(p, dtype=np.float32) for p in prototypes],
        "scores": scores,
        "worst": worst,
        "mean": mean_score,
    }


def select_partition(glyphs: dict[str, np.ndarray], k: int, fonts) -> dict:
    best = None
    for groups in set_partitions(list(fonts), k):
        ordered = canonical_groups(groups, fonts)
        candidate = evaluate_partition(glyphs, ordered, fonts)
        canonical = tuple(sorted(tuple(sorted(group)) for group in ordered))
        if best is not None:
            if candidate["worst"] > best["worst"] + 1e-12:
                pass
            elif abs(candidate["worst"] - best["worst"]) <= 1e-12:
                if candidate["mean"] > best["mean"] + 1e-12:
                    pass
                elif abs(candidate["mean"] - best["mean"]) <= 1e-12 and canonical < best["canonical"]:
                    pass
                else:
                    continue
            else:
                continue
        candidate["canonical"] = canonical
        best = candidate
    assert best is not None
    return best


def classify(glyphs: dict[int, dict[str, np.ndarray]], banks: dict[int, list[np.ndarray]]):
    """Closed-set top-1 over the 50 BLSME font glyphs using full-scan / proposal-only."""
    result = {"full": {"correct": 0, "total": 0, "min_margin": 1.0, "margins": []},
              "proposal": {"correct": 0, "total": 0, "min_margin": 1.0, "margins": []}}
    for digit in range(10):
        for font in FONT_FILES:
            canvas = glyphs[digit][font]
            for mode in ("full", "proposal"):
                scores = {}
                for other in range(10):
                    candidates = banks[other] if mode == "full" else banks[other][:1]
                    scores[other] = max(cosine(canvas, proto) for proto in candidates)
                ranked = sorted(scores.values(), reverse=True)
                margin = ranked[0] - ranked[1]
                bucket = result[mode]
                bucket["total"] += 1
                bucket["correct"] += int(max(scores, key=scores.get) == digit)
                bucket["min_margin"] = min(bucket["min_margin"], margin)
                bucket["margins"].append(round(margin, 6))
    for mode in ("full", "proposal"):
        bucket = result[mode]
        bucket["accuracy"] = round(bucket["correct"] / bucket["total"], 6)
        bucket["min_margin"] = round(bucket["min_margin"], 6)
        bucket["margins"] = sorted(bucket["margins"])
    return result


def write_inc(path: Path, begin: list[int], count: list[int], prototypes: list[np.ndarray]) -> None:
    lines = [
        "// Generated by tools/font_timesig_product_bank.py; DO NOT EDIT.",
        "// schema: aiaomr/blsme-timesig-product@1 (16x24 product-space BLSME digit bank).",
        "// Values: uint16 soft nibble -> 4 hex digits per pixel, row-major 16x24;",
        "//   float canvas value = uint16 / 65535.0 (same cosine semantics as normalize_mask).",
        "// Layout: digit d candidates = [kTimesigDigitBegin[d], +kTimesigDigitCount[d]);",
        "//   candidate 0 (kTimesigProposalCandidate in timesig_digits.hpp) in each slice is",
        "//   the PROPOSAL prototype; remaining candidates are verifier-only. K=2 per digit.",
        "// Counts (kTimesigDigitKinds=10, kTimesigPrototypeCount=20) live in timesig_digits.hpp.",
        "// clang-format off",
        "constexpr std::array<int, kTimesigDigitKinds> kTimesigDigitBegin = {"
        + ", ".join(str(v) for v in begin) + "};",
        "constexpr std::array<int, kTimesigDigitKinds> kTimesigDigitCount = {"
        + ", ".join(str(v) for v in count) + "};",
        "constexpr std::array<const char*, kTimesigPrototypeCount> kTimesigPrototypeHex = {{",
    ]
    for digit, canvas in enumerate(prototypes):
        hex_data = "".join(f"{int(v):04x}" for v in quantize_canvas(canvas).ravel())
        lines.append(f'    "{hex_data}",')
    lines += ["}};", "// clang-format on", ""]
    path.write_text("\n".join(lines), encoding="utf-8")


def write_contact_sheet(
    path: Path,
    glyphs: dict[int, dict[str, np.ndarray]],
    prototypes: dict[int, list[np.ndarray]],
) -> None:
    cell = 56
    label_w = 230
    fonts = list(FONT_FILES)
    cols = len(fonts) + 3
    sheet = Image.new("RGB", (label_w + cols * cell, 70 + 10 * (cell + 16)), "white")
    draw = ImageDraw.Draw(sheet)
    font_small = ImageFont.truetype("C:/Windows/Fonts/arial.ttf", 11)
    font_big = ImageFont.truetype("C:/Windows/Fonts/arial.ttf", 13)

    def paste(canvas: np.ndarray, x: int, y: int) -> None:
        image = Image.fromarray(
            np.clip((1.0 - canvas) * 255.0, 0, 255).astype(np.uint8), mode="L"
        ).resize((48, 72), Image.Resampling.NEAREST).convert("RGB")
        sheet.paste(image, (x, y))

    title = "BLSME timesig product bank (16x24 binary-bbox -> INTER_AREA -> blur 0.8)"
    draw.text((label_w, 8), title, fill="black", font=font_big)
    for col, font in enumerate(fonts):
        draw.text((label_w + col * cell + 4, 34), ABBREVIATIONS[font], fill="black",
                  font=font_small)
    draw.text((label_w + len(fonts) * cell + 4, 34), "cand0 (proposal)", fill="black",
              font=font_small)
    draw.text((label_w + (len(fonts) + 1) * cell + 4, 34), "cand1", fill="black",
              font=font_small)
    draw.text((label_w + (len(fonts) + 2) * cell + 4, 34), "cand2", fill="black",
              font=font_small)
    for digit in range(10):
        y = 70 + digit * (cell + 16)
        draw.text((8, y + 22), f"digit {digit}", fill="black", font=font_big)
        for col, font in enumerate(fonts):
            paste(glyphs[digit][font], label_w + col * cell + 4, y)
        for k, canvas in enumerate(prototypes[digit]):
            paste(canvas, label_w + (len(fonts) + k) * cell + 4, y)
    sheet.save(path)


def sha256_file(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--fonts-dir", type=Path, default=ROOT / "build/tmp/font_study/fonts")
    parser.add_argument(
        "--out",
        type=Path,
        default=ROOT / "build/tmp/perf_opt/timesig_bank/p0/bank_export",
    )
    parser.add_argument("--binary-threshold", type=float, default=0.5)
    parser.add_argument("--coverage-target", type=float, default=COVERAGE_TARGET)
    args = parser.parse_args()
    fonts = list(FONT_FILES)
    missing = [name for name in fonts if not (args.fonts_dir / FONT_FILES[name]).is_file()]
    if missing:
        raise SystemExit(f"missing fonts: {missing}")
    args.out.mkdir(parents=True, exist_ok=True)

    raw_binary: dict[int, dict[str, np.ndarray]] = {}
    glyphs: dict[int, dict[str, np.ndarray]] = {}
    for digit in range(10):
        raw_binary[digit] = {}
        glyphs[digit] = {}
        for font in fonts:
            bits = font_digit_binary(args.fonts_dir, font, digit, args.binary_threshold)
            raw_binary[digit][font] = bits
            glyphs[digit][font] = product_normalize(bits)

    chosen: dict[int, dict] = {}
    k_reports: dict[int, list[dict]] = {}
    begin: list[int] = []
    count: list[int] = []
    flat_prototypes: list[np.ndarray] = []
    classes: dict[str, dict] = {}
    for digit in range(10):
        candidates = {}
        for k in (2, 3):
            candidates[k] = select_partition(glyphs[digit], k, fonts)
        k2 = candidates[2]
        k = 2 if k2["worst"] >= args.coverage_target - 1e-12 else 3
        picked = candidates[k]
        chosen[digit] = picked
        prototypes = [np.asarray(p, dtype=np.float32) for p in picked["prototypes_float"]]
        begin.append(len(flat_prototypes))
        count.append(k)
        flat_prototypes.extend(prototypes)
        k_reports[digit] = [
            {
                "k": kk,
                "in_set_min": round(candidates[kk]["worst"], 6),
                "in_set_mean": round(candidates[kk]["mean"], 6),
                "clusters": candidates[kk]["groups"],
            }
            for kk in (2, 3)
        ]
        classes[f"digit{digit}"] = {
            "digit": digit,
            "glyph": f"timeSig{digit}",
            "codepoint": f"U+{DIGIT_CODEPOINT + digit:04X}",
            "k": k,
            "selection_rule": (
                "K=2 if K2 worst in-set coverage >= coverage_target else K=3; "
                "partition maximises in-set worst cosine (mean, canonical tie-break)"
            ),
            "begin": begin[digit],
            "count": count[digit],
            "proposal_index": begin[digit],
            "clusters": picked["groups"],
            "in_set_ncc": {font: round(score, 6) for font, score in picked["scores"].items()},
            "in_set_min": round(picked["worst"], 6),
            "in_set_mean": round(picked["mean"], 6),
            "k_candidates": k_reports[digit],
            "source_binary_shape_px": {
                font: list(raw_binary[digit][font].shape) for font in fonts
            },
        }

    banks = {digit: chosen[digit]["prototypes_float"] for digit in range(10)}
    accuracy = classify(glyphs, banks)

    inc_path = args.out / "timesig_digit_template_data.inc"
    write_inc(inc_path, begin, count, flat_prototypes)
    write_contact_sheet(args.out / "contact_sheet.png", glyphs, {
        d: [np.asarray(p, dtype=np.float32) for p in chosen[d]["prototypes_float"]]
        for d in range(10)
    })

    # Quantization error report (float prototype vs uint16 decoded).
    max_abs = 0.0
    max_cos = 0.0
    for digit in range(10):
        for proto in banks[digit]:
            quant = quantize_canvas(proto)
            decoded = decode_canvas(quant).astype(np.float64)
            max_abs = max(max_abs, float(np.max(np.abs(np.asarray(proto, dtype=np.float64) - decoded))))
            max_cos = max(max_cos, abs(1.0 - cosine(proto, decoded)))

    manifest = {
        "schema": "aiaomr/blsme-timesig-product-bank@1",
        "suite": "timesig-digits-product",
        "purpose": "P0 product-space BLSME timesig digit bank; not wired into product yet",
        "fonts": fonts,
        "font_files": {
            FONT_FILES[font]: {
                "font": font,
                "sha256": sha256_file(args.fonts_dir / FONT_FILES[font]),
            }
            for font in fonts
        },
        "binary_threshold": args.binary_threshold,
        "normalization": {
            "source": "binary ink bits -> tight bbox -> uniform 16x24 INTER_AREA -> centered -> "
                      "GaussianBlur sigma 0.8 -> GlyphCanvas float space (normalize_mask)",
            "canvas": [CANVAS_W, CANVAS_H],
            "gaussian_sigma": BLUR_SIGMA,
            "value_encoding": "uint16 v; float = v/65535.0 (4 hex digits/pixel, row-major)",
            "opencv_version": cv2.__version__,
        },
        "coverage_target": args.coverage_target,
        "k_policy": "K=2 if K2 worst>=coverage_target else K=3",
        "prototype_roles": (
            "candidate 0 in each digit slice is the PROPOSAL prototype; candidates 1..K-1 are "
            "verifier-only"
        ),
        "k": {str(d): count[d] for d in range(10)},
        "begin": begin,
        "count": count,
        "prototype_count": len(flat_prototypes),
        "quantization": {
            "max_abs_value_error": round(max_abs, 9),
            "max_cosine_error_self": round(max_cos, 9),
        },
        "classes": classes,
        "closed_set_50_glyphs": accuracy,
        "inc": {
            "path": str(inc_path.resolve().relative_to(ROOT))
            if inc_path.resolve().is_relative_to(ROOT) else str(inc_path),
            "bytes": inc_path.stat().st_size,
            "sha256": sha256_file(inc_path),
        },
        "contact_sheet": {
            "path": str((args.out / "contact_sheet.png").resolve().relative_to(ROOT))
            if (args.out / "contact_sheet.png").resolve().is_relative_to(ROOT)
            else str(args.out / "contact_sheet.png"),
            "sha256": sha256_file(args.out / "contact_sheet.png"),
        },
    }
    (args.out / "manifest.json").write_text(
        json.dumps(manifest, ensure_ascii=False, indent=1), encoding="utf-8"
    )

    summary = [
        "BLSME timesig product-space bank (16x24; binary glyph -> INTER_AREA -> Gaussian 0.8)",
        f"binary_threshold={args.binary_threshold} coverage_target={args.coverage_target} "
        f"prototypes={len(flat_prototypes)}",
        "digit  K  in_set_min(K2)  K2  K3  clusters",
    ]
    for digit in range(10):
        info = classes[f"digit{digit}"]
        k2min = info["k_candidates"][0]["in_set_min"]
        k3min = info["k_candidates"][1]["in_set_min"]
        summary.append(
            f"{digit:5d}  {count[digit]}  {k2min:.6f}  {k2min:.6f}  {k3min:.6f}  "
            f"{[''.join(ABBREVIATIONS[f] for f in g) for g in info['clusters']]}"
        )
    summary += [
        f"full-scan closed-set: {accuracy['full']['correct']}/{accuracy['full']['total']} "
        f"min_margin={accuracy['full']['min_margin']:.4f}",
        f"proposal-only closed-set: {accuracy['proposal']['correct']}/"
        f"{accuracy['proposal']['total']} min_margin={accuracy['proposal']['min_margin']:.4f}",
        f"quantization max_abs={max_abs:.2e} max_cos={max_cos:.2e}",
        f"inc={inc_path} ({inc_path.stat().st_size} bytes)",
    ]
    (args.out / "summary.txt").write_text("\n".join(summary) + "\n", encoding="utf-8")
    print("\n".join(summary))


if __name__ == "__main__":
    main()
