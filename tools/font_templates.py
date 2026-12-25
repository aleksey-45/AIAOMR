#!/usr/bin/env python3
"""Generate BLSME staff-symbol templates and synthetic validation data from OFL glyphs.

The generator is a dev-only tool: it reads fonts from a local directory (never
from the repository), renders canonical glyph masks, clusters them per symbol
class with k-medoids, and writes 2-3 prototypes per class plus a manifest.

Suites:
  --suite head-rest (default): 17 head/rest prototypes (original B1 generator).
  --suite clef-acc: 9 clef/accidental prototypes (K fixed 2/2/1/2/2) plus a synthetic
  validation set (held-out fonts, scales, noise, blur, degradation, eighth-rest hard
  negatives) for T20/T22/T24 threshold evidence. No real page crops or templates.

No product code imports this module.  See docs/archive/reports/20261223_t01_blsme_assets.md.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import math
import shutil
from dataclasses import dataclass
from pathlib import Path

import cv2
import numpy as np
from PIL import Image, ImageDraw, ImageFont

FONT_FILES = {
    "Bravura": "Bravura.otf",
    "Leland": "Leland.otf",
    "Sebastian": "Sebastian.otf",
    "Finale Maestro": "FinaleMaestro.otf",
    "Finale Engraver": "FinaleEngraver.otf",
}
# SMuFL codepoints.  whole/half rests are structural geometry, not templates.
CLASSES = [
    ("solid", "noteheadBlack", 0xE0A4),
    ("half", "noteheadHalf", 0xE0A3),
    ("whole", "noteheadWhole", 0xE0A2),
    ("quarter_rest", "restQuarter", 0xE4E5),
    ("eighth_rest", "rest8th", 0xE4E6),
    ("16th_rest", "rest16th", 0xE4E7),
    ("32nd_rest", "rest32nd", 0xE4E8),
]
CANONICAL_PX = 128
INNER_PX = 112
RENDER_PX = 512
MAX_K = 3
MIN_K = 2
COVERAGE_TARGET = 0.95
ABBREVIATIONS = {
    "Bravura": "B",
    "Leland": "L",
    "Sebastian": "S",
    "Finale Maestro": "M",
    "Finale Engraver": "E",
}

# T01 (2026-12-23): clef / accidental prototypes for T20/T22. K is fixed per class
# (treble 2, bass 2, sharp 1, flat 2, natural 2); mean prototypes; the partition is
# chosen to maximize worst-case in-set NCC.  The same fonts and normalization as the
# head/rest generator are used, so there are no real-crop templates here.
CLEF_ACC_CLASSES = (
    ("treble_clef", "gClef", 0xE050, 2),
    ("bass_clef", "fClef", 0xE062, 2),
    ("sharp", "accidentalSharp", 0xE262, 1),
    ("flat", "accidentalFlat", 0xE260, 2),
    ("natural", "accidentalNatural", 0xE261, 2),
)
CLEF_ACC_REF_DEG = 17.0
SMUFL_STAFF_SPACES_PER_EM = 4.0
CLEF_ACC_SCALES = (0.70, 0.82, 1.00, 1.24, 1.50)
VALIDATION_PAD_PX = 8
# (family, condition, params).  "degrade" covers thinning/thickening, low contrast,
# pixelation, JPEG and small rotation; noise/blur are the other two stress families.
VALIDATION_CONDITIONS = (
    ("clean", "clean", {}),
    ("noise", "noise_005", {"sigma": 0.05}),
    ("noise", "noise_012", {"sigma": 0.12}),
    ("blur", "blur_08", {"radius_px": 0.8}),
    ("blur", "blur_15", {"radius_px": 1.5}),
    ("degrade", "low_contrast", {"ink_scale": 0.60}),
    ("degrade", "erode", {"morph": "erode"}),
    ("degrade", "dilate", {"morph": "dilate"}),
    ("degrade", "pixelate_x2", {"factor": 2}),
    ("degrade", "jpeg_q50", {"quality": 50}),
    ("degrade", "rotate_p2", {"angle_deg": 2.0}),
    ("degrade", "rotate_m2", {"angle_deg": -2.0}),
)
# Hard negatives for the flat-vs-eighth-rest recheck (T22): eighth-rest glyphs are
# rendered from the same fonts/scales/degradations but are never template sources.
HARD_NEGATIVE_CLASS = ("eighth_rest", "rest8th", 0xE4E6)
HARD_NEGATIVE_SCALES = (0.82, 1.00, 1.24)
HARD_NEGATIVE_CONDITIONS = (
    "clean",
    "noise_012",
    "blur_08",
    "low_contrast",
    "jpeg_q50",
    "rotate_m2",
)


@dataclass(frozen=True)
class Glyph:
    font: str
    alpha: np.ndarray  # [0, 1], ink high, canonical square
    vec: np.ndarray  # zero-mean, unit-std
    bbox: tuple[int, int]


def render_glyph(font_path: Path, codepoint: int, render_px: int = RENDER_PX) -> Image.Image:
    font = ImageFont.truetype(str(font_path), render_px)
    mask = font.getmask(chr(codepoint), mode="L")
    image = Image.frombytes("L", mask.size, bytes(mask))
    bbox = image.getbbox()
    if bbox is None:
        raise ValueError(f"empty glyph at U+{codepoint:04X} in {font_path.name}")
    return image.crop(bbox)


def canonicalize(image: Image.Image) -> tuple[np.ndarray, tuple[int, int]]:
    """Fit bbox into INNER_PX, preserve aspect ratio, center in 128x128."""
    width, height = image.size
    scale = INNER_PX / max(width, height)
    resized = image.resize(
        (max(1, round(width * scale)), max(1, round(height * scale))),
        Image.Resampling.LANCZOS,
    )
    canvas = Image.new("L", (CANONICAL_PX, CANONICAL_PX), 0)
    left = (CANONICAL_PX - resized.width) // 2
    top = (CANONICAL_PX - resized.height) // 2
    canvas.paste(resized, (left, top))
    alpha = np.asarray(canvas, dtype=np.float64) / 255.0
    return alpha, (width, height)


def make_glyph(font: str, image: Image.Image) -> Glyph:
    alpha, bbox = canonicalize(image)
    vec = alpha - alpha.mean()
    std = vec.std()
    if std <= 1e-12:
        raise ValueError(f"degenerate glyph for {font}")
    vec = vec / std
    return Glyph(font=font, alpha=alpha, vec=vec, bbox=bbox)


def ncc(a: np.ndarray, b: np.ndarray) -> float:
    return float(np.mean(a * b))


def pairwise_ncc(glyphs: dict[str, Glyph]) -> dict[str, dict[str, float]]:
    names = list(glyphs)
    return {
        a: {b: round(ncc(glyphs[a].vec, glyphs[b].vec), 6) for b in names} for a in names
    }


def set_partitions(items: list[str], k: int):
    """Generate each unlabeled partition of items into exactly k nonempty groups once."""
    if k <= 0 or k > len(items):
        return

    def rec(index: int, groups: list[list[str]]):
        if index == len(items):
            if len(groups) == k:
                yield [tuple(group) for group in groups]
            return
        item = items[index]
        for group in groups:
            group.append(item)
            yield from rec(index + 1, groups)
            group.pop()
        if len(groups) < k:
            groups.append([item])
            yield from rec(index + 1, groups)
            groups.pop()

    yield from rec(0, [])


def medoid(group: tuple[str, ...], dist: dict[str, dict[str, float]]) -> tuple[str, float]:
    costs = {item: sum(dist[item][other] for other in group) for item in group}
    representative = min(group, key=lambda item: (costs[item], item))
    return representative, costs[representative]


def best_partition(
    names: list[str], k: int, dist: dict[str, dict[str, float]]
) -> tuple[list[tuple[str, ...]], float]:
    best_groups: list[tuple[str, ...]] | None = None
    best_cost = math.inf
    for groups in set_partitions(names, k):
        cost = 0.0
        for group in groups:
            _, group_cost = medoid(group, dist)
            cost += group_cost
        if cost < best_cost - 1e-12:
            best_cost = cost
            best_groups = groups
    assert best_groups is not None
    return best_groups, best_cost


def build_prototypes(
    glyphs: dict[str, Glyph], k: int, kind: str
) -> tuple[list[dict], list[tuple[str, ...]], float]:
    names = list(glyphs)
    dist = {
        a: {b: 1.0 - ncc(glyphs[a].vec, glyphs[b].vec) for b in names} for a in names
    }
    groups, cost = best_partition(names, k, dist)
    groups = sorted(groups, key=lambda group: tuple(names.index(name) for name in group))
    prototypes = []
    for group in groups:
        if kind == "medoid":
            representative, _ = medoid(group, dist)
            alpha = glyphs[representative].alpha
            vec = glyphs[representative].vec
            source = representative
        elif kind == "mean":
            alpha = np.mean([glyphs[member].alpha for member in group], axis=0)
            vec = alpha - alpha.mean()
            std = vec.std()
            if std <= 1e-12:
                raise ValueError(f"degenerate mean prototype for {group}")
            vec = vec / std
            source = None
        else:
            raise ValueError(f"unknown prototype kind: {kind}")
        prototypes.append(
            {
                "kind": kind,
                "group": list(group),
                "source": source,
                "alpha": alpha,
                "vec": vec,
                "cost": cost,
            }
        )
    return prototypes, groups, cost


def loo_scores(glyphs: dict[str, Glyph], k: int, kind: str) -> dict[str, float]:
    names = list(glyphs)
    scores = {}
    for held in names:
        train = {name: glyphs[name] for name in names if name != held}
        prototypes, _, _ = build_prototypes(train, min(k, len(train)), kind)
        scores[held] = round(
            max(ncc(glyphs[held].vec, prototype["vec"]) for prototype in prototypes), 6
        )
    return scores


def silhouette(glyphs: dict[str, Glyph], groups: list[tuple[str, ...]]) -> float:
    names = list(glyphs)
    labels = {name: index for index, group in enumerate(groups) for name in group}
    if len(groups) < 2 or len(groups) >= len(names):
        return 0.0
    dist = {
        a: {b: 1.0 - ncc(glyphs[a].vec, glyphs[b].vec) for b in names} for a in names
    }
    values = []
    for name in names:
        own = [other for other in names if other != name and labels[other] == labels[name]]
        others = [other for other in names if labels[other] != labels[name]]
        if not own or not others:
            continue
        a = float(np.mean([dist[name][other] for other in own]))
        b = min(
            float(np.mean([dist[name][other] for other in others if labels[other] == cluster]))
            for cluster in {labels[other] for other in others}
        )
        values.append((b - a) / max(a, b))
    return round(float(np.mean(values)) if values else 0.0, 6)


def candidate_summary(glyphs: dict[str, Glyph]) -> list[dict]:
    rows = []
    for k in range(MIN_K, MAX_K + 1):
        for kind in ("medoid", "mean"):
            prototypes, groups, _ = build_prototypes(glyphs, k, kind)
            in_set = {
                name: round(
                    max(ncc(glyphs[name].vec, prototype["vec"]) for prototype in prototypes), 6
                )
                for name in glyphs
            }
            scores = loo_scores(glyphs, k, kind)
            rows.append(
                {
                    "k": k,
                    "kind": kind,
                    "groups": groups,
                    "in_set_scores": in_set,
                    "in_set_min": round(min(in_set.values()), 6),
                    "in_set_mean": round(sum(in_set.values()) / len(in_set), 6),
                    "loo_scores": scores,
                    "loo_min": round(min(scores.values()), 6),
                    "loo_mean": round(sum(scores.values()) / len(scores), 6),
                    "silhouette": silhouette(glyphs, groups),
                }
            )
    return rows


def choose(rows: list[dict]) -> dict:
    """Mean prototypes: smallest k in 2..3 reaching the coverage target; cap at MAX_K."""
    mean_rows = [row for row in rows if row["kind"] == "mean"]
    for row in mean_rows:
        if row["in_set_min"] >= COVERAGE_TARGET:
            return row
    return mean_rows[-1]


def alpha_to_image(alpha: np.ndarray) -> Image.Image:
    # Human-facing preview and prototype file: black ink on white.
    pixels = np.clip(255.0 * (1.0 - alpha), 0, 255).astype(np.uint8)
    return Image.fromarray(pixels, mode="L").convert("RGB")


def write_contact_sheet(
    out_dir: Path,
    font_glyphs: dict[str, dict[str, Glyph]],
    chosen: dict[str, list[dict]],
) -> None:
    cell = 155
    label_w = 140
    cols = len(FONT_FILES) + MAX_K
    sheet = Image.new(
        "RGB", (label_w + cols * cell, 80 + len(CLASSES) * (cell + 24)), "white"
    )
    draw = ImageDraw.Draw(sheet)
    label_font = ImageFont.truetype("C:/Windows/Fonts/arial.ttf", 18)
    small_font = ImageFont.truetype("C:/Windows/Fonts/arial.ttf", 12)
    draw.text(
        (label_w, 44),
        "B=Bravura  L=Leland  S=Sebastian  M=Finale Maestro  E=Finale Engraver",
        fill="black",
        font=small_font,
    )
    for col, font in enumerate(FONT_FILES):
        draw.text((label_w + col * cell + 8, 18), font, fill="black", font=label_font)
    for offset in range(MAX_K):
        draw.text(
            (label_w + (len(FONT_FILES) + offset) * cell + 8, 18),
            f"prototype {offset + 1}",
            fill="black",
            font=label_font,
        )
    for row, (class_name, _, _) in enumerate(CLASSES):
        y = 80 + row * (cell + 24)
        draw.text((8, y + cell // 2), class_name, fill="black", font=label_font)
        for col, font in enumerate(FONT_FILES):
            image = alpha_to_image(font_glyphs[class_name][font].alpha).resize((120, 120))
            sheet.paste(image, (label_w + col * cell + 17, y + 10))
        for offset, prototype in enumerate(chosen[class_name]):
            image = alpha_to_image(prototype["alpha"]).resize((120, 120))
            sheet.paste(image, (label_w + (len(FONT_FILES) + offset) * cell + 17, y + 10))
            draw.text(
                (label_w + (len(FONT_FILES) + offset) * cell + 17, y + 134),
                "".join(ABBREVIATIONS[name] for name in prototype["group"]),
                fill="black",
                font=small_font,
            )
    sheet.save(out_dir / "blsme_templates_contact_sheet.png")


def _ordered_groups(groups: list[tuple[str, ...]], names: list[str]) -> list[tuple[str, ...]]:
    ordered = [tuple(sorted(group, key=names.index)) for group in groups]
    return sorted(ordered, key=lambda group: names.index(group[0]))


def _mean_variant(alpha: np.ndarray) -> np.ndarray:
    vec = alpha - alpha.mean()
    std = vec.std()
    if std <= 1e-12:
        raise ValueError("degenerate mean glyph")
    return vec / std


def select_mean_partition(glyphs: dict[str, Glyph], k: int) -> dict:
    """Fixed K: mean prototypes; choose the partition maximizing worst-case in-set NCC."""
    names = list(glyphs)
    best: dict | None = None
    for groups in set_partitions(names, k):
        canonical = tuple(sorted(tuple(sorted(group)) for group in groups))
        prototypes = []
        for group in groups:
            alpha = np.mean([glyphs[member].alpha for member in group], axis=0)
            prototypes.append((alpha, _mean_variant(alpha)))
        scores = {
            name: max(ncc(glyphs[name].vec, vec) for _, vec in prototypes) for name in names
        }
        worst = min(scores.values())
        mean_score = sum(scores.values()) / len(scores)
        if best is not None:
            clearly_better = worst > best["worst"] + 1e-12
            tied_better = abs(worst - best["worst"]) <= 1e-12 and (
                mean_score > best["mean_score"] + 1e-12
                or (
                    abs(mean_score - best["mean_score"]) <= 1e-12
                    and canonical < best["canonical"]
                )
            )
            if not (clearly_better or tied_better):
                continue
        best = {
            "groups": _ordered_groups(list(groups), names),
            "scores": scores,
            "worst": worst,
            "mean_score": mean_score,
            "canonical": canonical,
        }
    if best is None:
        raise ValueError(f"cannot partition {len(names)} glyphs into k={k}")
    best["prototypes"] = [
        (alpha, _mean_variant(alpha))
        for group in best["groups"]
        for alpha in (np.mean([glyphs[member].alpha for member in group], axis=0),)
    ]
    return best


def loo_with_fixed_k(
    glyphs: dict[str, Glyph], k: int
) -> tuple[dict[str, float], dict[str, dict]]:
    """Leave-one-font-out mean prototypes (medoid-cost partition on the four fonts).

    Kept identical to the 2026-12-22 clef/acc manifest (and ``loo_scores`` above) so the
    LOO diagnostic remains comparable with the plan's quoted numbers; the closed-set
    selection uses the fixed-K worst-case NCC rule.
    """
    names = list(glyphs)
    scores: dict[str, float] = {}
    banks: dict[str, dict] = {}
    for held in names:
        train = {name: glyphs[name] for name in names if name != held}
        train_k = min(k, len(train))
        prototypes, groups, _ = build_prototypes(train, train_k, "mean")
        scores[held] = round(
            max(ncc(glyphs[held].vec, prototype["vec"]) for prototype in prototypes), 6
        )
        banks[held] = {
            "k": train_k,
            "clusters": groups,
            "alphas": [prototype["alpha"] for prototype in prototypes],
            "sources": [list(prototype["group"]) for prototype in prototypes],
        }
    return scores, banks


def clef_acc_k_candidates(glyphs: dict[str, Glyph]) -> list[dict]:
    rows = []
    for k in range(1, min(MAX_K, len(glyphs)) + 1):
        chosen = select_mean_partition(glyphs, k)
        loo, _ = loo_with_fixed_k(glyphs, k)
        rows.append(
            {
                "k": k,
                "clusters": chosen["groups"],
                "in_set_scores": {name: round(value, 6) for name, value in chosen["scores"].items()},
                "in_set_min": round(min(chosen["scores"].values()), 6),
                "in_set_mean": round(sum(chosen["scores"].values()) / len(chosen["scores"]), 6),
                "loo_scores": loo,
                "loo_min": round(min(loo.values()), 6),
                "loo_mean": round(sum(loo.values()) / len(loo), 6),
                "silhouette": silhouette(glyphs, chosen["groups"]),
            }
        )
    return rows


def write_clef_acc_contact_sheet(
    out_dir: Path,
    font_glyphs: dict[str, dict[str, Glyph]],
    chosen: dict[str, list[dict]],
) -> None:
    cell = 155
    label_w = 150
    max_k = max(k for _, _, _, k in CLEF_ACC_CLASSES)
    cols = len(FONT_FILES) + max_k
    sheet = Image.new("RGB", (label_w + cols * cell, 80 + len(CLEF_ACC_CLASSES) * (cell + 24)), "white")
    draw = ImageDraw.Draw(sheet)
    label_font = ImageFont.truetype("C:/Windows/Fonts/arial.ttf", 18)
    small_font = ImageFont.truetype("C:/Windows/Fonts/arial.ttf", 12)
    draw.text(
        (label_w, 44),
        "B=Bravura  L=Leland  S=Sebastian  M=Finale Maestro  E=Finale Engraver",
        fill="black",
        font=small_font,
    )
    for col, font in enumerate(FONT_FILES):
        draw.text((label_w + col * cell + 8, 18), font, fill="black", font=label_font)
    for offset in range(max_k):
        draw.text(
            (label_w + (len(FONT_FILES) + offset) * cell + 8, 18),
            f"prototype {offset + 1}",
            fill="black",
            font=label_font,
        )
    for row, (class_name, _, _, _) in enumerate(CLEF_ACC_CLASSES):
        y = 80 + row * (cell + 24)
        draw.text((8, y + cell // 2), class_name, fill="black", font=label_font)
        for col, font in enumerate(FONT_FILES):
            image = alpha_to_image(font_glyphs[class_name][font].alpha).resize((120, 120))
            sheet.paste(image, (label_w + col * cell + 17, y + 10))
        for offset, prototype in enumerate(chosen[class_name]):
            image = alpha_to_image(prototype["alpha"]).resize((120, 120))
            sheet.paste(image, (label_w + (len(FONT_FILES) + offset) * cell + 17, y + 10))
            draw.text(
                (label_w + (len(FONT_FILES) + offset) * cell + 17, y + 134),
                "".join(ABBREVIATIONS[name] for name in prototype["group"]),
                fill="black",
                font=small_font,
            )
    sheet.save(out_dir / "blsme_clef_acc_contact_sheet.png")


def generate_clef_acc_manifest(fonts_dir: Path, out_dir: Path) -> dict:
    missing = [name for name, file in FONT_FILES.items() if not (fonts_dir / file).exists()]
    if missing:
        raise SystemExit(f"missing fonts in {fonts_dir}: {', '.join(missing)}")
    out_dir.mkdir(parents=True, exist_ok=True)
    prototypes_dir = out_dir / "prototypes"
    prototypes_dir.mkdir(exist_ok=True)
    for old_file in prototypes_dir.glob("*.png"):
        old_file.unlink()

    font_glyphs: dict[str, dict[str, Glyph]] = {}
    for class_name, _, codepoint, _ in CLEF_ACC_CLASSES:
        font_glyphs[class_name] = {}
        for font_name, font_file in FONT_FILES.items():
            image = render_glyph(fonts_dir / font_file, codepoint)
            font_glyphs[class_name][font_name] = make_glyph(font_name, image)

    manifest: dict = {
        "schema": "aiaomr/blsme-clef-acc-templates@2",
        "fonts": list(FONT_FILES),
        "canonical_px": CANONICAL_PX,
        "inner_px": INNER_PX,
        "render_px": RENDER_PX,
        "polarity": "black ink on white in preview files; matching uses alpha (ink=1)",
        "selection_rule": (
            "K fixed per class (treble_clef 2, bass_clef 2, sharp 1, flat 2, natural 2); "
            "mean prototypes; closed-set partition chosen to maximize worst-case in-set NCC; "
            "LOO builds mean prototypes on the remaining four fonts (k=min(K,4), medoid-cost "
            "partition, same as the 2026-12-22 manifest) as a held-out-font stress diagnostic"
        ),
        "coverage_target": 0.95,
        "classes": {},
    }
    chosen: dict[str, list[dict]] = {}
    for class_name, glyph_name, codepoint, k in CLEF_ACC_CLASSES:
        glyphs = font_glyphs[class_name]
        chosen_partition = select_mean_partition(glyphs, k)
        groups = chosen_partition["groups"]
        prototypes = []
        for index, group in enumerate(groups):
            alpha = chosen_partition["prototypes"][index][0]
            file_name = f"prototypes/{class_name}_{index}.png"
            alpha_to_image(alpha).save(out_dir / file_name)
            prototypes.append(
                {
                    "index": index,
                    "file": file_name,
                    "kind": "mean",
                    "sources": list(group),
                    "medoid_source": medoid(group, _pairwise_dist(glyphs)),
                }
            )
        chosen[class_name] = [
            {"alpha": chosen_partition["prototypes"][index][0], "group": group}
            for index, group in enumerate(groups)
        ]
        in_set = {name: round(value, 6) for name, value in chosen_partition["scores"].items()}
        loo, loo_banks = loo_with_fixed_k(glyphs, k)
        manifest["classes"][class_name] = {
            "glyph": glyph_name,
            "codepoint": f"U+{codepoint:04X}",
            "k": k,
            "k_source": "fixed by plan/T01 (not selected by coverage target)",
            "clusters": groups,
            "prototypes": prototypes,
            "in_set_ncc": in_set,
            "in_set_min": round(min(in_set.values()), 6),
            "in_set_mean": round(sum(in_set.values()) / len(in_set), 6),
            "in_set_max": round(max(in_set.values()), 6),
            "loo_ncc": loo,
            "loo_min": round(min(loo.values()), 6),
            "loo_mean": round(sum(loo.values()) / len(loo), 6),
            "loo_max": round(max(loo.values()), 6),
            "loo_bank_k": {held: bank["k"] for held, bank in loo_banks.items()},
            "loo_bank_clusters": {held: [list(g) for g in bank["clusters"]] for held, bank in loo_banks.items()},
            "silhouette": silhouette(glyphs, groups),
            "pairwise_ncc": pairwise_ncc(glyphs),
            "k_candidates": clef_acc_k_candidates(glyphs),
            "source_bbox_px_at_512": {font: list(glyphs[font].bbox) for font in FONT_FILES},
        }
    (out_dir / "manifest.json").write_text(json.dumps(manifest, indent=1), encoding="utf-8")
    write_clef_acc_contact_sheet(out_dir, font_glyphs, chosen)
    return manifest


def _pairwise_dist(glyphs: dict[str, Glyph]) -> dict[str, dict[str, float]]:
    names = list(glyphs)
    return {a: {b: 1.0 - ncc(glyphs[a].vec, glyphs[b].vec) for b in names} for a in names}


# --- Synthetic validation set (T01, 2026-12-23) -----------------------------
#
# The validation set is generated only from the same five BLSME fonts: no real page
# crops, no book-derived templates, no production thresholds.  Every sample is an
# isolated glyph patch (clean or degraded) at a target staff-space size; the reference
# scorer below is a Python model of the planned 1px-tolerance binary F1 and soft NCC
# kernels, so T02/T24 can re-score the same PNGs with the C++ kernel and calibrate gates.


def _sha_seed(text: str) -> int:
    return int(hashlib.sha256(text.encode("utf-8")).hexdigest()[:8], 16)


def _render_source_alpha(fonts_dir: Path, font_file: str, codepoint: int) -> np.ndarray:
    image = render_glyph(fonts_dir / font_file, codepoint)
    return np.asarray(image, dtype=np.float32) / 255.0


def _target_alpha(source_alpha: np.ndarray, deg: float) -> tuple[np.ndarray, tuple[int, int]]:
    src_h, src_w = source_alpha.shape
    px_per_deg = RENDER_PX / SMUFL_STAFF_SPACES_PER_EM
    width = max(2, round(src_w * deg / px_per_deg))
    height = max(2, round(src_h * deg / px_per_deg))
    interpolation = cv2.INTER_AREA if width * height < src_w * src_h else cv2.INTER_LINEAR
    resized = cv2.resize(source_alpha, (width, height), interpolation=interpolation)
    return np.clip(resized, 0.0, 1.0), (width, height)


def _apply_condition(
    alpha: np.ndarray, condition: str, params: dict, seed: int
) -> np.ndarray:
    alpha = alpha.astype(np.float32)
    if condition == "clean":
        return alpha.copy()
    if condition in ("noise_005", "noise_012"):
        support = cv2.dilate((alpha > 0.02).astype(np.uint8), np.ones((5, 5), np.uint8)) > 0
        rng = np.random.default_rng(seed)
        noise = rng.normal(0.0, float(params["sigma"]), size=alpha.shape).astype(np.float32)
        return np.clip(alpha + noise * support, 0.0, 1.0)
    if condition in ("blur_08", "blur_15"):
        radius = float(params["radius_px"])
        blurred = cv2.GaussianBlur(alpha, (0, 0), sigmaX=radius, sigmaY=radius)
        return np.clip(blurred, 0.0, 1.0)
    if condition == "low_contrast":
        return np.clip(alpha * float(params["ink_scale"]), 0.0, 1.0)
    if condition in ("erode", "dilate"):
        binary = (alpha >= 0.5).astype(np.uint8)
        kernel = np.ones((3, 3), np.uint8)
        binary = cv2.erode(binary, kernel) if condition == "erode" else cv2.dilate(binary, kernel)
        return binary.astype(np.float32)
    if condition == "pixelate_x2":
        factor = int(params["factor"])
        height, width = alpha.shape
        small = cv2.resize(
            alpha, (max(1, width // factor), max(1, height // factor)), interpolation=cv2.INTER_AREA
        )
        upscaled = cv2.resize(small, (width, height), interpolation=cv2.INTER_NEAREST)
        return np.clip(upscaled, 0.0, 1.0)
    if condition == "jpeg_q50":
        gray = np.clip(255.0 * (1.0 - alpha), 0.0, 255.0).astype(np.uint8)
        ok, encoded = cv2.imencode(
            ".jpg", gray, [cv2.IMWRITE_JPEG_QUALITY, int(params["quality"])]
        )
        if not ok:
            raise RuntimeError("JPEG encode failed for validation sample")
        decoded = cv2.imdecode(encoded, cv2.IMREAD_GRAYSCALE)
        return np.clip(1.0 - decoded.astype(np.float32) / 255.0, 0.0, 1.0)
    if condition in ("rotate_p2", "rotate_m2"):
        angle = float(params["angle_deg"])
        height, width = alpha.shape
        matrix = cv2.getRotationMatrix2D(((width - 1) / 2.0, (height - 1) / 2.0), angle, 1.0)
        rotated = cv2.warpAffine(
            alpha, matrix, (width, height), flags=cv2.INTER_LINEAR,
            borderMode=cv2.BORDER_CONSTANT, borderValue=0,
        )
        return np.clip(rotated, 0.0, 1.0)
    raise ValueError(f"unknown validation condition: {condition}")


def _make_patch(
    source_alpha: np.ndarray, deg: float, condition: str, params: dict, sample_id: str
) -> tuple[np.ndarray, tuple[int, int, int, int], tuple[int, int]]:
    target, (width, height) = _target_alpha(source_alpha, deg)
    pad = VALIDATION_PAD_PX
    canvas = np.zeros((height + 2 * pad, width + 2 * pad), dtype=np.float32)
    canvas[pad : pad + height, pad : pad + width] = target
    alpha = _apply_condition(canvas, condition, params, _sha_seed(sample_id))
    return alpha, (pad, pad, pad + width, pad + height), (width, height)


def _save_gray(path: Path, alpha: np.ndarray) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    gray = np.clip(255.0 * (1.0 - alpha), 0.0, 255.0).astype(np.uint8)
    Image.fromarray(gray, mode="L").save(path)


def _load_alpha(path: Path) -> np.ndarray:
    return 1.0 - np.asarray(Image.open(path).convert("L"), dtype=np.float32) / 255.0


def _tight_observation(
    alpha: np.ndarray,
) -> tuple[np.ndarray, np.ndarray, tuple[int, int, int, int]]:
    binary = (alpha >= 0.5).astype(np.uint8)
    ys, xs = np.where(binary)
    if xs.size == 0:
        raise ValueError("validation sample has no ink at alpha>=0.5")
    x0, x1 = int(xs.min()), int(xs.max()) + 1
    y0, y1 = int(ys.min()), int(ys.max()) + 1
    return alpha[y0:y1, x0:x1].copy(), binary[y0:y1, x0:x1].copy(), (x0, y0, x1, y1)


def _load_proto(path: Path) -> dict:
    alpha = _load_alpha(path)
    ys, xs = np.where(alpha > 1.0 / 255.0)
    tight = alpha[int(ys.min()) : int(ys.max()) + 1, int(xs.min()) : int(xs.max()) + 1]
    return {"alpha": tight.copy(), "binary": (tight >= 0.5).astype(np.uint8)}


def _resample_binary_nearest(binary: np.ndarray, width: int, height: int) -> np.ndarray:
    base_h, base_w = binary.shape
    ys = np.minimum(base_h - 1, np.arange(height) * base_h // max(1, height))
    xs = np.minimum(base_w - 1, np.arange(width) * base_w // max(1, width))
    return binary[ys[:, None], xs[None, :]].astype(np.uint8)


def _score_prototype(prototype: dict, obs_alpha: np.ndarray, obs_binary: np.ndarray) -> dict:
    height, width = obs_binary.shape
    template = _resample_binary_nearest(prototype["binary"], width, height)
    kernel = np.ones((3, 3), np.uint8)
    template_dilated = cv2.dilate(template, kernel)
    target_dilated = cv2.dilate(obs_binary, kernel)
    template_ink = int(template.sum())
    target_ink = int(obs_binary.sum())
    coverage = (
        float(np.count_nonzero(template & target_dilated)) / template_ink if template_ink else 0.0
    )
    precision = (
        float(np.count_nonzero(obs_binary & template_dilated)) / target_ink if target_ink else 0.0
    )
    score = (
        2.0 * coverage * precision / (coverage + precision) if coverage + precision > 0.0 else 0.0
    )
    soft = prototype["alpha"]
    soft_h, soft_w = soft.shape
    interpolation = cv2.INTER_AREA if width * height < soft_w * soft_h else cv2.INTER_LINEAR
    resized = cv2.resize(soft, (width, height), interpolation=interpolation)
    a = resized - resized.mean()
    b = obs_alpha - obs_alpha.mean()
    denominator = float(np.sqrt(float((a * a).sum()) * float((b * b).sum())))
    soft_ncc = float((a * b).sum()) / denominator if denominator > 1e-12 else 0.0
    return {
        "binary_f1": score,
        "coverage": coverage,
        "precision": precision,
        "soft_ncc": soft_ncc,
    }


def _bank_scores(
    bank: dict[str, list[dict]], obs_alpha: np.ndarray, obs_binary: np.ndarray
) -> dict[str, dict[str, float]]:
    scores: dict[str, dict[str, float]] = {}
    for class_name, prototypes in bank.items():
        hits = [_score_prototype(prototype, obs_alpha, obs_binary) for prototype in prototypes]
        best = max(
            hits,
            key=lambda hit: (
                hit["binary_f1"],
                hit["coverage"],
                hit["precision"],
                hit["soft_ncc"],
            ),
        )
        soft_best = max(hits, key=lambda hit: hit["soft_ncc"])
        scores[class_name] = {
            "binary_f1": round(best["binary_f1"], 6),
            "coverage": round(best["coverage"], 6),
            "precision": round(best["precision"], 6),
            "soft_ncc": round(soft_best["soft_ncc"], 6),
        }
    return scores


def _classify(scores: dict[str, dict[str, float]]) -> dict:
    ranked_f1 = sorted(scores, key=lambda name: (-scores[name]["binary_f1"], name))
    ranked_soft = sorted(scores, key=lambda name: (-scores[name]["soft_ncc"], name))
    top1, second = ranked_f1[0], ranked_f1[1]
    top_soft, second_soft = ranked_soft[0], ranked_soft[1]
    return {
        "scores": scores,
        "top1": top1,
        "top1_soft": top_soft,
        "margin_f1": round(scores[top1]["binary_f1"] - scores[second]["binary_f1"], 6),
        "margin_soft_ncc": round(
            scores[top_soft]["soft_ncc"] - scores[second_soft]["soft_ncc"], 6
        ),
    }


def _stats(values: list[float]) -> dict:
    values = [float(value) for value in values]
    if not values:
        return {"n": 0}
    array = np.asarray(values, dtype=np.float64)

    def quantile(percent: float) -> float:
        return round(float(np.percentile(array, percent)), 6)

    return {
        "n": int(array.size),
        "min": round(float(array.min()), 6),
        "p05": quantile(5),
        "p10": quantile(10),
        "p25": quantile(25),
        "median": quantile(50),
        "mean": round(float(array.mean()), 6),
        "p75": quantile(75),
        "p90": quantile(90),
        "p95": quantile(95),
        "max": round(float(array.max()), 6),
    }


def _group_summary(
    samples: list[dict], hard_samples: list[dict], bank_key: str, class_names: list[str]
) -> dict:
    classes: dict = {}
    for class_name in class_names:
        positives = [sample for sample in samples if sample["class"] == class_name]
        negatives = [sample for sample in samples if sample["class"] != class_name]
        entry: dict = {}
        for metric in ("binary_f1", "coverage", "precision", "soft_ncc"):
            entry[metric] = {
                "positive": _stats(
                    [sample["banks"][bank_key]["scores"][class_name][metric] for sample in positives]
                ),
                "negative": _stats(
                    [sample["banks"][bank_key]["scores"][class_name][metric] for sample in negatives]
                ),
            }
        entry["positive_margin_f1"] = _stats(
            [sample["banks"][bank_key]["margin_f1"] for sample in positives]
        )
        entry["positive_margin_soft_ncc"] = _stats(
            [sample["banks"][bank_key]["margin_soft_ncc"] for sample in positives]
        )
        classes[class_name] = entry

    confusion = {name: {other: 0 for other in class_names} for name in class_names}
    soft_confusion = {name: {other: 0 for other in class_names} for name in class_names}
    for sample in samples:
        bank = sample["banks"][bank_key]
        confusion[sample["class"]][bank["top1"]] += 1
        soft_confusion[sample["class"]][bank["top1_soft"]] += 1
    total = len(samples)
    hard: dict = {"n": len(hard_samples)}
    if hard_samples:
        metrics = ("binary_f1", "coverage", "precision", "soft_ncc")
        hard["flat_bank_scores"] = {
            metric: _stats([sample["hard_flat"][bank_key][metric] for sample in hard_samples])
            for metric in metrics
        }
    return {
        "n": total,
        "classes": classes,
        "top1_accuracy": round(
            sum(sample["banks"][bank_key]["top1"] == sample["class"] for sample in samples)
            / total,
            6,
        )
        if total
        else 0.0,
        "top1_soft_accuracy": round(
            sum(sample["banks"][bank_key]["top1_soft"] == sample["class"] for sample in samples)
            / total,
            6,
        )
        if total
        else 0.0,
        "confusion_binary_f1": confusion,
        "confusion_soft_ncc": soft_confusion,
        "hard_negative_eighth_rest_vs_flat": hard,
    }


def _bank_summary(
    main_samples: list[dict], hard_samples: list[dict], bank_key: str, class_names: list[str]
) -> dict:
    summary: dict = {"by_condition": {}, "by_family": {}, "overall": {}}
    for family, condition, _ in VALIDATION_CONDITIONS:
        condition_samples = [
            sample for sample in main_samples if sample["condition"] == condition
        ]
        condition_hard = [sample for sample in hard_samples if sample["condition"] == condition]
        summary["by_condition"][condition] = _group_summary(
            condition_samples, condition_hard, bank_key, class_names
        )
    for family in ("clean", "noise", "blur", "degrade"):
        family_samples = [sample for sample in main_samples if sample["family"] == family]
        family_hard = [sample for sample in hard_samples if sample["family"] == family]
        summary["by_family"][family] = _group_summary(
            family_samples, family_hard, bank_key, class_names
        )
    summary["overall"] = _group_summary(main_samples, hard_samples, bank_key, class_names)
    return summary


def _subset(stats: dict, keys: tuple[str, ...]) -> dict:
    return {key: stats[key] for key in keys if key in stats} if stats.get("n") else {"n": 0}


def _compact_group(group: dict, include_confusion: bool) -> dict:
    compact: dict = {
        "n": group["n"],
        "top1_accuracy": group["top1_accuracy"],
        "top1_soft_accuracy": group["top1_soft_accuracy"],
        "classes": {},
    }
    keys_pos = ("min", "p05", "p10", "median", "mean", "max")
    keys_neg = ("median", "p95", "max")
    keys_low = ("min", "p05", "median")
    for class_name, entry in group["classes"].items():
        compact["classes"][class_name] = {
            "positive_binary_f1": _subset(entry["binary_f1"]["positive"], keys_pos),
            "negative_binary_f1": _subset(entry["binary_f1"]["negative"], keys_neg),
            "positive_coverage": _subset(entry["coverage"]["positive"], keys_low),
            "positive_precision": _subset(entry["precision"]["positive"], keys_low),
            "positive_soft_ncc": _subset(entry["soft_ncc"]["positive"], keys_low),
            "negative_soft_ncc": _subset(entry["soft_ncc"]["negative"], keys_neg),
            "positive_margin_f1": _subset(entry["positive_margin_f1"], keys_low),
            "positive_margin_soft_ncc": _subset(entry["positive_margin_soft_ncc"], keys_low),
        }
    hard = group["hard_negative_eighth_rest_vs_flat"]
    if hard["n"]:
        flat = hard["flat_bank_scores"]["binary_f1"]
        compact["hard_negative_eighth_rest_vs_flat"] = {
            "n": hard["n"],
            "flat_binary_f1": {key: flat[key] for key in ("min", "median", "max")},
        }
    if include_confusion:
        compact["confusion_binary_f1"] = group["confusion_binary_f1"]
        compact["confusion_soft_ncc"] = group["confusion_soft_ncc"]
    return compact


def _validation_digest(summary: dict) -> dict:
    banks: dict = {}
    for bank_name in ("closed_set", "loo"):
        source = summary["banks"][bank_name]
        banks[bank_name] = {
            "by_family": {
                family: _compact_group(group, True)
                for family, group in source["by_family"].items()
            },
            "by_condition": {
                condition: _compact_group(group, False)
                for condition, group in source["by_condition"].items()
            },
            "overall": _compact_group(source["overall"], True),
        }
    return {
        "schema": "aiaomr/blsme-clef-acc-validation-digest@1",
        "source": "build/tmp/font_study/clef_acc_validation/validation_summary.json",
        "generator": summary["generator"],
        "fonts": summary["fonts"],
        "classes": summary["classes"],
        "scales": summary["scales"],
        "reference_deg": summary["reference_deg"],
        "pad_px": summary["pad_px"],
        "conditions": summary["conditions"],
        "hard_negative": summary["hard_negative"],
        "counts": summary["counts"],
        "reference_scorer": summary["reference_scorer"],
        "banks": banks,
    }


def generate_clef_acc_validation(
    fonts_dir: Path, out_dir: Path, templates_dir: Path, manifest: dict
) -> dict:
    out_dir.mkdir(parents=True, exist_ok=True)
    for sub in ("images", "loo_prototypes"):
        target = out_dir / sub
        if target.exists():
            shutil.rmtree(target)
    class_names = [class_name for class_name, _, _, _ in CLEF_ACC_CLASSES]

    font_glyphs: dict[str, dict[str, Glyph]] = {}
    for class_name, _, codepoint, _ in CLEF_ACC_CLASSES:
        font_glyphs[class_name] = {
            font_name: make_glyph(font_name, render_glyph(fonts_dir / font_file, codepoint))
            for font_name, font_file in FONT_FILES.items()
        }

    closed_banks: dict[str, list[dict]] = {}
    for class_name, _, _, _ in CLEF_ACC_CLASSES:
        prototypes = sorted(
            manifest["classes"][class_name]["prototypes"], key=lambda item: item["index"]
        )
        closed_banks[class_name] = [_load_proto(templates_dir / item["file"]) for item in prototypes]

    loo_banks: dict[str, dict[str, list[dict]]] = {}
    loo_meta: dict = {}
    for class_name, _, _, k in CLEF_ACC_CLASSES:
        _, banks = loo_with_fixed_k(font_glyphs[class_name], k)
        class_meta = {}
        for held in FONT_FILES:
            bank = banks[held]
            files = []
            for index, alpha in enumerate(bank["alphas"]):
                path = out_dir / "loo_prototypes" / held / f"{class_name}_{index}.png"
                path.parent.mkdir(parents=True, exist_ok=True)
                alpha_to_image(alpha).save(path)
                files.append(path.relative_to(out_dir).as_posix())
            class_meta[held] = {
                "k": bank["k"],
                "clusters": [list(group) for group in bank["clusters"]],
                "prototype_files": files,
            }
            loo_banks.setdefault(held, {})[class_name] = [
                _load_proto(out_dir / relative) for relative in files
            ]
        loo_meta[class_name] = class_meta

    sources: dict[tuple[str, str], np.ndarray] = {}
    for class_name, _, codepoint, _ in CLEF_ACC_CLASSES:
        for font_name, font_file in FONT_FILES.items():
            sources[(class_name, font_name)] = _render_source_alpha(
                fonts_dir, font_file, codepoint
            )
    hard_class, _, hard_codepoint = HARD_NEGATIVE_CLASS
    for font_name, font_file in FONT_FILES.items():
        sources[(hard_class, font_name)] = _render_source_alpha(
            fonts_dir, font_file, hard_codepoint
        )

    condition_meta = {name: (family, params) for family, name, params in VALIDATION_CONDITIONS}
    main_samples: list[dict] = []
    for class_name in class_names:
        for font_name in FONT_FILES:
            for scale in CLEF_ACC_SCALES:
                deg = CLEF_ACC_REF_DEG * scale
                for condition, (family, params) in condition_meta.items():
                    sample_id = f"{class_name}/{ABBREVIATIONS[font_name]}/scale_{scale:.2f}/{condition}"
                    alpha, target_bbox, target_wh = _make_patch(
                        sources[(class_name, font_name)], deg, condition, params, sample_id
                    )
                    relative = (
                        f"images/{class_name}/{ABBREVIATIONS[font_name]}/"
                        f"scale_{scale:.2f}/{condition}.png"
                    )
                    _save_gray(out_dir / relative, alpha)
                    main_samples.append(
                        {
                            "id": sample_id,
                            "class": class_name,
                            "font": font_name,
                            "font_abbreviation": ABBREVIATIONS[font_name],
                            "is_hard_negative": False,
                            "scale": scale,
                            "deg": deg,
                            "family": family,
                            "condition": condition,
                            "params": params,
                            "target_bbox": list(target_bbox),
                            "target_width_px": target_wh[0],
                            "target_height_px": target_wh[1],
                            "file": relative,
                        }
                    )

    hard_samples: list[dict] = []
    for font_name in FONT_FILES:
        for scale in HARD_NEGATIVE_SCALES:
            deg = CLEF_ACC_REF_DEG * scale
            for condition in HARD_NEGATIVE_CONDITIONS:
                family, params = condition_meta[condition]
                sample_id = f"eighth_rest/{ABBREVIATIONS[font_name]}/scale_{scale:.2f}/{condition}"
                alpha, target_bbox, target_wh = _make_patch(
                    sources[(hard_class, font_name)], deg, condition, params, sample_id
                )
                relative = (
                    f"images/hard_negative_eighth_rest/{ABBREVIATIONS[font_name]}/"
                    f"scale_{scale:.2f}/{condition}.png"
                )
                _save_gray(out_dir / relative, alpha)
                hard_samples.append(
                    {
                        "id": sample_id,
                        "class": hard_class,
                        "font": font_name,
                        "font_abbreviation": ABBREVIATIONS[font_name],
                        "is_hard_negative": True,
                        "scale": scale,
                        "deg": deg,
                        "family": family,
                        "condition": condition,
                        "params": params,
                        "target_bbox": list(target_bbox),
                        "target_width_px": target_wh[0],
                        "target_height_px": target_wh[1],
                        "file": relative,
                    }
                )

    for sample in main_samples:
        alpha = _load_alpha(out_dir / sample["file"])
        obs_alpha, obs_binary, obs_bbox = _tight_observation(alpha)
        sample["observed_bbox"] = list(obs_bbox)
        sample["observed_width_px"] = int(obs_binary.shape[1])
        sample["observed_height_px"] = int(obs_binary.shape[0])
        sample["banks"] = {
            "closed_set": _classify(_bank_scores(closed_banks, obs_alpha, obs_binary)),
            "loo": _classify(
                _bank_scores(loo_banks[sample["font"]], obs_alpha, obs_binary)
            ),
        }
    for sample in hard_samples:
        alpha = _load_alpha(out_dir / sample["file"])
        obs_alpha, obs_binary, obs_bbox = _tight_observation(alpha)
        sample["observed_bbox"] = list(obs_bbox)
        sample["observed_width_px"] = int(obs_binary.shape[1])
        sample["observed_height_px"] = int(obs_binary.shape[0])
        sample["hard_flat"] = {
            "closed_set": _bank_scores(
                {"flat": closed_banks["flat"]}, obs_alpha, obs_binary
            )["flat"],
            "loo": _bank_scores(
                {"flat": loo_banks[sample["font"]]["flat"]}, obs_alpha, obs_binary
            )["flat"],
        }

    with (out_dir / "scores.jsonl").open("w", encoding="utf-8", newline="\n") as handle:
        for sample in main_samples + hard_samples:
            handle.write(json.dumps(sample, ensure_ascii=False) + "\n")

    summary = {
        "schema": "aiaomr/blsme-clef-acc-validation@1",
        "generator": "tools/font_templates.py --suite clef-acc",
        "fonts": list(FONT_FILES),
        "classes": [
            {"class": class_name, "glyph": glyph_name, "codepoint": f"U+{codepoint:04X}", "k": k}
            for class_name, glyph_name, codepoint, k in CLEF_ACC_CLASSES
        ],
        "scales": list(CLEF_ACC_SCALES),
        "reference_deg": CLEF_ACC_REF_DEG,
        "pad_px": VALIDATION_PAD_PX,
        "conditions": [
            {"family": family, "name": name, "params": params}
            for family, name, params in VALIDATION_CONDITIONS
        ],
        "hard_negative": {
            "class": HARD_NEGATIVE_CLASS[0],
            "glyph": HARD_NEGATIVE_CLASS[1],
            "codepoint": f"U+{HARD_NEGATIVE_CLASS[2]:04X}",
            "scales": list(HARD_NEGATIVE_SCALES),
            "conditions": list(HARD_NEGATIVE_CONDITIONS),
            "purpose": "flat vs eighth-rest recheck (T22); never used as a template source",
        },
        "counts": {
            "main_samples": len(main_samples),
            "hard_negative_samples": len(hard_samples),
            "total_samples": len(main_samples) + len(hard_samples),
            "main_pngs": len(main_samples),
            "hard_negative_pngs": len(hard_samples),
            "loo_prototype_pngs": sum(
                len(class_meta[held]["prototype_files"])
                for class_meta in loo_meta.values()
                for held in FONT_FILES
            ),
        },
        "reference_scorer": {
            "status": "python reference model for threshold evidence; T02 C++ kernel is authoritative",
            "binary_f1": (
                "tight template binary resampled nearest-neighbour to the observed alpha>=0.5 "
                "tight bbox; template and observed 3x3 dilated (Chebyshev 1px tolerance); "
                "coverage=covered/template ink, precision=explained/observed ink, "
                "score=2*coverage*precision/(coverage+precision)"
            ),
            "soft_ncc": (
                "tight prototype alpha resampled (area down / linear up) to the observed bbox; "
                "zero-mean unit-std NCC; per class take max over prototypes"
            ),
            "class_bank_score": (
                "per class: prototype with max binary F1 gives coverage/precision/score; "
                "soft_ncc is the max over prototypes; top1 = argmax binary F1 across the 5 classes"
            ),
            "banks": {
                "closed_set": "nine closed-set BLSME prototypes from clef_acc_templates/",
                "loo": "per held-out font: mean prototypes built from the remaining four fonts "
                "(k=min(K,4), medoid-cost partition); every sample is scored only by its "
                "held-out-font bank",
            },
            "no_thresholds": "no gate/margin constants are introduced here; T24 owns threshold selection",
        },
        "banks": {},
    }
    summary["banks"]["closed_set"] = _bank_summary(
        main_samples, hard_samples, "closed_set", class_names
    )
    summary["banks"]["loo"] = _bank_summary(main_samples, hard_samples, "loo", class_names)
    (out_dir / "validation_summary.json").write_text(
        json.dumps(summary, indent=1), encoding="utf-8"
    )
    validation_manifest = {
        "schema": "aiaomr/blsme-clef-acc-validation-manifest@1",
        "dataset": "build/tmp/font_study/clef_acc_validation",
        "source_templates": templates_dir.as_posix(),
        "source_manifest_schema": manifest["schema"],
        "fonts": list(FONT_FILES),
        "classes": summary["classes"],
        "scales": list(CLEF_ACC_SCALES),
        "reference_deg": CLEF_ACC_REF_DEG,
        "pad_px": VALIDATION_PAD_PX,
        "conditions": summary["conditions"],
        "hard_negative": summary["hard_negative"],
        "loo_banks": loo_meta,
        "counts": summary["counts"],
        "samples": main_samples + hard_samples,
    }
    (out_dir / "validation_manifest.json").write_text(
        json.dumps(validation_manifest, indent=1), encoding="utf-8"
    )
    (out_dir / "validation_digest.json").write_text(
        json.dumps(_validation_digest(summary), indent=1), encoding="utf-8"
    )
    return summary


def generate_head_rest(args: argparse.Namespace) -> None:
    fonts_dir: Path = args.fonts_dir
    out_dir: Path = args.out
    missing = [name for name, file in FONT_FILES.items() if not (fonts_dir / file).exists()]
    if missing:
        raise SystemExit(f"missing fonts in {fonts_dir}: {', '.join(missing)}")

    out_dir.mkdir(parents=True, exist_ok=True)
    for old_file in out_dir.glob("*.png"):
        old_file.unlink()
    font_glyphs: dict[str, dict[str, Glyph]] = {}
    for class_name, glyph_name, codepoint in CLASSES:
        font_glyphs[class_name] = {}
        for font_name, font_file in FONT_FILES.items():
            image = render_glyph(fonts_dir / font_file, codepoint)
            glyph = make_glyph(font_name, image)
            font_glyphs[class_name][font_name] = glyph

    manifest: dict = {
        "schema": "aiaomr/blsme-font-templates@1",
        "fonts": list(FONT_FILES),
        "canonical_px": CANONICAL_PX,
        "inner_px": INNER_PX,
        "render_px": RENDER_PX,
        "polarity": "black ink on white in preview files; matching uses alpha (ink=1)",
        "selection_rule": (
            "mean prototype (medoid reported for comparison); choose smallest k in 2..3 "
            "whose worst-case in-set NCC reaches the coverage target; cap at 3"
        ),
        "coverage_target": COVERAGE_TARGET,
        "classes": {},
    }
    chosen: dict[str, list[dict]] = {}
    for class_name, glyph_name, codepoint in CLASSES:
        glyphs = font_glyphs[class_name]
        rows = candidate_summary(glyphs)
        selected = choose(rows)
        prototypes, groups, cost = build_prototypes(glyphs, selected["k"], selected["kind"])
        chosen[class_name] = prototypes
        files = []
        for index, prototype in enumerate(prototypes):
            file_name = f"{class_name}_{selected['kind']}_{index}.png"
            alpha_to_image(prototype["alpha"]).save(out_dir / file_name)
            files.append(
                {
                    "index": index,
                    "file": file_name,
                    "kind": prototype["kind"],
                    "sources": prototype["group"],
                    "medoid_source": prototype["source"],
                }
            )
        manifest["classes"][class_name] = {
            "glyph": glyph_name,
            "codepoint": f"U+{codepoint:04X}",
            "selected": selected,
            "candidates": rows,
            "clusters": groups,
            "within_cluster_medoid_cost": round(cost, 6),
            "prototypes": files,
            "pairwise_ncc": pairwise_ncc(glyphs),
            "source_bbox_px_at_512": {
                font: list(glyphs[font].bbox) for font in FONT_FILES
            },
        }
    (out_dir / "manifest.json").write_text(json.dumps(manifest, indent=1), encoding="utf-8")
    write_contact_sheet(out_dir, font_glyphs, chosen)
    print(f"wrote templates to {out_dir}")
    for class_name, _, _ in CLASSES:
        selected = manifest["classes"][class_name]["selected"]
        groups = manifest["classes"][class_name]["clusters"]
        print(
            f"{class_name:13s} k={selected['k']} kind={selected['kind']:6s} "
            f"in_set_min={selected['in_set_min']:.3f} loo_min={selected['loo_min']:.3f} "
            f"groups={groups}"
        )


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--fonts-dir", type=Path, default=Path("build/tmp/font_study/fonts"))
    parser.add_argument(
        "--suite",
        choices=("head-rest", "clef-acc"),
        default="head-rest",
        help="BLSME suite to generate (head-rest keeps the original 17 head/rest prototypes)",
    )
    parser.add_argument(
        "--out",
        type=Path,
        default=None,
        help="output directory (default: build/tmp/font_study/{templates,clef_acc_templates})",
    )
    parser.add_argument(
        "--validation-out",
        type=Path,
        default=None,
        help="clef-acc only: synthetic validation output (default build/tmp/font_study/clef_acc_validation)",
    )
    parser.add_argument(
        "--skip-validation",
        action="store_true",
        help="clef-acc only: write prototypes/manifest but skip the synthetic validation set",
    )
    args = parser.parse_args()

    if args.suite == "head-rest":
        args.out = args.out or Path("build/tmp/font_study/templates")
        generate_head_rest(args)
        return
    args.out = args.out or Path("build/tmp/font_study/clef_acc_templates")
    manifest = generate_clef_acc_manifest(args.fonts_dir, args.out)
    print(f"wrote clef/acc prototypes to {args.out}")
    for class_name, _, _, k in CLEF_ACC_CLASSES:
        cls = manifest["classes"][class_name]
        print(
            f"{class_name:11s} k={k} in_set_min={cls['in_set_min']:.3f} "
            f"loo_min={cls['loo_min']:.3f} clusters={cls['clusters']}"
        )
    if args.skip_validation:
        return
    validation_out = args.validation_out or Path("build/tmp/font_study/clef_acc_validation")
    summary = generate_clef_acc_validation(args.fonts_dir, validation_out, args.out, manifest)
    counts = summary["counts"]
    print(
        f"wrote synthetic validation to {validation_out}: {counts['total_samples']} samples "
        f"({counts['main_samples']} main + {counts['hard_negative_samples']} hard negatives), "
        f"{counts['loo_prototype_pngs']} LOO prototype PNGs"
    )
    for bank_name in ("closed_set", "loo"):
        overall = summary["banks"][bank_name]["overall"]
        print(
            f"  {bank_name:10s} top1_f1={overall['top1_accuracy']:.4f} "
            f"top1_soft={overall['top1_soft_accuracy']:.4f}"
        )
        for family in ("clean", "noise", "blur", "degrade"):
            group = summary["banks"][bank_name]["by_family"][family]
            print(
                f"    {family:7s} n={group['n']:4d} top1_f1={group['top1_accuracy']:.4f} "
                f"top1_soft={group['top1_soft_accuracy']:.4f}"
            )


if __name__ == "__main__":
    main()
