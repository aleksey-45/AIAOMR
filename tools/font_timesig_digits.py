#!/usr/bin/env python3
"""Generate BLSME time-signature digit prototypes (timeSig0..timeSig9).

Dev-only tool: reads the five BLSME fonts from a local directory (never from the
repository), renders SMuFL ``timeSig0``..``timeSig9``, and writes exactly two mean
prototypes per digit (K=2).  The two clusters are chosen by exhaustive search over
the 15 bipartitions of the five fonts, maximizing worst-case in-set NCC; ties use
mean NCC and then canonical group order.  Closed-set top-1 accuracy over all
5 fonts x 10 digits is reported as a diagnostic.

The font files, rendered source glyphs, and the target's production templates are
not modified here.  This is a glyph-level, clean, closed-set BLSME study only; no
real-page crops, degradation, or thresholds are involved.

Outputs (default build/tmp/font_study/timesig_digits_templates/):
  manifest.json, prototypes/digit_<d>_<0|1>.png,
  blsme_timesig_digits_contact_sheet.png
"""

from __future__ import annotations

import argparse
import hashlib
import json
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

import numpy as np
from font_templates import (
    ABBREVIATIONS,
    CANONICAL_PX,
    FONT_FILES,
    INNER_PX,
    RENDER_PX,
    Glyph,
    alpha_to_image,
    make_glyph,
    ncc,
    render_glyph,
    select_mean_partition,
    set_partitions,
    silhouette,
)
from PIL import Image, ImageDraw, ImageFont

DIGIT_CLASSES = tuple((f"digit{d}", f"timeSig{d}", 0xE080 + d) for d in range(10))
K = 2
FONT_SOURCES = {
    "Bravura.otf": "https://github.com/steinbergmedia/bravura (redist/otf)",
    "Leland.otf": "https://github.com/musescore/MuseScore (fonts/leland)",
    "Sebastian.otf": "https://github.com/fkretlow/sebastian (fonts)",
    "FinaleMaestro.otf": "https://github.com/dbenjaminmiller/finale-fonts",
    "FinaleEngraver.otf": "https://github.com/dbenjaminmiller/finale-fonts",
}


def _sha256(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def _font_version(path: Path) -> str | None:
    from fontTools.ttLib import TTFont

    font = TTFont(path)
    for record in font["name"].names:
        if record.nameID == 5:
            return record.toUnicode()
    return None


def _medoid_source(group: tuple[str, ...], glyphs: dict[str, Glyph]) -> str:
    costs = {
        member: sum(1.0 - ncc(glyphs[member].vec, glyphs[other].vec) for other in group)
        for member in group
    }
    return min(group, key=lambda member: (costs[member], member))


def _classify(glyphs: dict[str, dict[str, Glyph]], banks: dict[str, list[np.ndarray]]) -> dict:
    """Closed-set nearest-prototype classification over all glyphs."""
    per_font = {
        font: {"correct": 0, "total": 0, "min_margin": 1.0}
        for font in FONT_FILES
    }
    per_class = {
        class_name: {"correct": 0, "total": 0, "min_margin": 1.0}
        for class_name, _, _ in DIGIT_CLASSES
    }
    for class_name, _, _ in DIGIT_CLASSES:
        for font in FONT_FILES:
            glyph = glyphs[class_name][font]
            scores = {
                name: max(ncc(glyph.vec, vec) for vec in banks[name])
                for name, _, _ in DIGIT_CLASSES
            }
            ranked = sorted(scores.values(), reverse=True)
            margin = ranked[0] - ranked[1]
            correct = max(scores, key=scores.get) == class_name
            for bucket in (per_font[font], per_class[class_name]):
                bucket["correct"] += int(correct)
                bucket["total"] += 1
                bucket["min_margin"] = min(bucket["min_margin"], margin)
    for bucket in list(per_font.values()) + list(per_class.values()):
        bucket["accuracy"] = round(bucket["correct"] / bucket["total"], 6)
        bucket["min_margin"] = round(bucket["min_margin"], 6)
    overall_correct = sum(bucket["correct"] for bucket in per_font.values())
    overall_total = sum(bucket["total"] for bucket in per_font.values())
    return {
        "definition": (
            "closed-set nearest-prototype top-1 over 10 digits x 5 BLSME fonts; "
            "margin = best score - second-best class score"
        ),
        "overall_correct": overall_correct,
        "overall_total": overall_total,
        "overall_accuracy": round(overall_correct / overall_total, 6),
        "worst_font_accuracy": round(min(b["accuracy"] for b in per_font.values()), 6),
        "per_font": per_font,
        "per_class": per_class,
    }


def write_contact_sheet(
    out_dir: Path,
    font_glyphs: dict[str, dict[str, Glyph]],
    chosen: dict[str, list[dict]],
    manifest: dict,
) -> None:
    cell = 155
    label_w = 172
    sheet = Image.new(
        "RGB", (label_w + 7 * cell, 96 + len(DIGIT_CLASSES) * (cell + 24)), "white"
    )
    draw = ImageDraw.Draw(sheet)
    label_font = ImageFont.truetype("C:/Windows/Fonts/arial.ttf", 18)
    small_font = ImageFont.truetype("C:/Windows/Fonts/arial.ttf", 12)
    draw.text((label_w, 6), "BLSME time-signature digits (timeSig0-9), K=2 mean prototypes",
              fill="black", font=small_font)
    draw.text(
        (label_w, 54),
        "B=Bravura  L=Leland  S=Sebastian  M=Finale Maestro  E=Finale Engraver",
        fill="black",
        font=small_font,
    )
    for col, font in enumerate(FONT_FILES):
        draw.text((label_w + col * cell + 8, 26), font, fill="black", font=label_font)
    for offset in range(K):
        draw.text(
            (label_w + (len(FONT_FILES) + offset) * cell + 8, 26),
            f"prototype {offset + 1}",
            fill="black",
            font=label_font,
        )
    for row, (class_name, _, codepoint) in enumerate(DIGIT_CLASSES):
        y = 96 + row * (cell + 24)
        info = manifest["classes"][class_name]
        draw.text((8, y + 38), class_name.replace("digit", "digit "), fill="black",
                  font=label_font)
        draw.text(
            (8, y + 68),
            f"min NCC {info['in_set_min']:.3f}\nacc {info['accuracy']['correct']}/"
            f"{info['accuracy']['total']}\nU+{codepoint:04X}",
            fill="black",
            font=small_font,
        )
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
    sheet.save(out_dir / "blsme_timesig_digits_contact_sheet.png")


def generate(fonts_dir: Path, out_dir: Path) -> dict:
    missing = [name for name, file in FONT_FILES.items() if not (fonts_dir / file).exists()]
    if missing:
        raise SystemExit(f"missing fonts in {fonts_dir}: {', '.join(missing)}")
    out_dir.mkdir(parents=True, exist_ok=True)
    prototypes_dir = out_dir / "prototypes"
    prototypes_dir.mkdir(exist_ok=True)
    for old_file in prototypes_dir.glob("*.png"):
        old_file.unlink()

    font_glyphs: dict[str, dict[str, Glyph]] = {}
    for class_name, _, codepoint in DIGIT_CLASSES:
        font_glyphs[class_name] = {
            font: make_glyph(font, render_glyph(fonts_dir / file, codepoint))
            for font, file in FONT_FILES.items()
        }

    font_files = {}
    for font, file in FONT_FILES.items():
        path = fonts_dir / file
        font_files[file] = {
            "font": font,
            "version": _font_version(path),
            "sha256": _sha256(path),
        }

    manifest: dict = {
        "schema": "aiaomr/blsme-timesig-digits-templates@1",
        "suite": "timesig-digits",
        "fonts": list(FONT_FILES),
        "font_files": font_files,
        "font_sources": FONT_SOURCES,
        "canonical_px": CANONICAL_PX,
        "inner_px": INNER_PX,
        "render_px": RENDER_PX,
        "polarity": "black ink on white in preview files; matching uses alpha (ink=1)",
        "k": K,
        "selection_rule": (
            "K=2 fixed per digit; mean prototypes; exhaustive over the 15 bipartitions of "
            "the five BLSME fonts; maximize worst-case in-set NCC, tie-break mean NCC then "
            "canonical group order; closed-set accuracy is reported, not used to pick K"
        ),
        "coverage_target": 0.95,
        "classes": {},
    }
    chosen: dict[str, list[dict]] = {}
    banks_for_accuracy: dict[str, list[np.ndarray]] = {}
    for class_name, glyph_name, codepoint in DIGIT_CLASSES:
        glyphs = font_glyphs[class_name]
        chosen_partition = select_mean_partition(glyphs, K)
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
                    "medoid_source": _medoid_source(group, glyphs),
                }
            )
        chosen[class_name] = [
            {"alpha": chosen_partition["prototypes"][index][0], "group": group}
            for index, group in enumerate(groups)
        ]
        banks_for_accuracy[class_name] = [vec for _, vec in chosen_partition["prototypes"]]
        in_set = {name: round(value, 6) for name, value in chosen_partition["scores"].items()}
        k_candidates = []
        for candidate_k in range(1, 4):
            candidate = select_mean_partition(glyphs, candidate_k)
            k_candidates.append(
                {
                    "k": candidate_k,
                    "in_set_min": round(candidate["worst"], 6),
                    "in_set_mean": round(candidate["mean_score"], 6),
                    "clusters": candidate["groups"],
                }
            )
        manifest["classes"][class_name] = {
            "glyph": glyph_name,
            "codepoint": f"U+{codepoint:04X}",
            "k": K,
            "k_source": "fixed by request: two candidates per digit (K=2)",
            "clusters": groups,
            "prototypes": prototypes,
            "partitions_evaluated": sum(1 for _ in set_partitions(list(FONT_FILES), K)),
            "in_set_ncc": in_set,
            "in_set_min": round(min(in_set.values()), 6),
            "in_set_mean": round(sum(in_set.values()) / len(in_set), 6),
            "in_set_max": round(max(in_set.values()), 6),
            "k_candidates": k_candidates,
            "silhouette": round(silhouette(glyphs, groups), 6),
            "pairwise_ncc": {
                a: {b: round(ncc(glyphs[a].vec, glyphs[b].vec), 6) for b in FONT_FILES}
                for a in FONT_FILES
            },
            "source_bbox_px_at_512": {
                font: list(glyphs[font].bbox) for font in FONT_FILES
            },
        }

    accuracy = _classify(font_glyphs, banks_for_accuracy)
    loo_class, loo_per_font = _loo_all(font_glyphs, K)
    for class_name, _, _ in DIGIT_CLASSES:
        info = manifest["classes"][class_name]
        info["accuracy"] = accuracy["per_class"][class_name]
        info["loo_ncc"] = loo_class[class_name]["ncc"]
        info["loo_min"] = loo_class[class_name]["min"]
        info["loo_mean"] = loo_class[class_name]["mean"]
    manifest["accuracy"] = accuracy
    manifest["loo"] = {"per_font": loo_per_font, "ncc_per_class": loo_class}
    (out_dir / "manifest.json").write_text(json.dumps(manifest, indent=1), encoding="utf-8")
    write_contact_sheet(out_dir, font_glyphs, chosen, manifest)
    return manifest


def _loo_all(glyphs, k):
    """One leave-one-font-out pass; returns per-class NCC and per-font accuracy."""
    fonts = list(FONT_FILES)
    per_class_ncc = {name: {} for name, _, _ in DIGIT_CLASSES}
    per_font = {}
    for held in fonts:
        train = {
            class_name: {font: glyph for font, glyph in by_font.items() if font != held}
            for class_name, by_font in glyphs.items()
        }
        banks = {}
        for class_name, _, _ in DIGIT_CLASSES:
            chosen = select_mean_partition(train[class_name], min(k, len(train[class_name])))
            banks[class_name] = [vec for _, vec in chosen["prototypes"]]
        correct = 0
        min_margin = 1.0
        for class_name, _, _ in DIGIT_CLASSES:
            glyph = glyphs[class_name][held]
            scores = {
                name: max(ncc(glyph.vec, vec) for vec in banks[name])
                for name, _, _ in DIGIT_CLASSES
            }
            ranked = sorted(scores.values(), reverse=True)
            min_margin = min(min_margin, ranked[0] - ranked[1])
            correct += int(max(scores, key=scores.get) == class_name)
            per_class_ncc[class_name][held] = round(scores[class_name], 6)
        per_font[held] = {
            "correct": correct,
            "total": len(DIGIT_CLASSES),
            "accuracy": round(correct / len(DIGIT_CLASSES), 6),
            "min_margin": round(min_margin, 6),
        }
    per_class = {
        name: {
            "ncc": per_class_ncc[name],
            "min": round(min(per_class_ncc[name].values()), 6),
            "mean": round(sum(per_class_ncc[name].values()) / 5, 6),
        }
        for name, _, _ in DIGIT_CLASSES
    }
    return per_class, per_font


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--fonts-dir", type=Path, default=Path("build/tmp/font_study/fonts")
    )
    parser.add_argument(
        "--out", type=Path, default=Path("build/tmp/font_study/timesig_digits_templates")
    )
    args = parser.parse_args()
    manifest = generate(args.fonts_dir, args.out)
    print(f"wrote time-signature digits to {args.out}")
    for class_name, _, _ in DIGIT_CLASSES:
        cls = manifest["classes"][class_name]
        print(
            f"{class_name:6s} k=2 in_set_min={cls['in_set_min']:.3f} "
            f"in_set_mean={cls['in_set_mean']:.3f} acc={cls['accuracy']['correct']}/"
            f"{cls['accuracy']['total']} loo_min={cls['loo_min']:.3f} "
            f"clusters={cls['clusters']}"
        )
    print(
        f"overall closed-set accuracy={manifest['accuracy']['overall_correct']}/"
        f"{manifest['accuracy']['overall_total']} "
        f"worst_font={manifest['accuracy']['worst_font_accuracy']:.3f}"
    )
    for font, info in manifest["loo"]["per_font"].items():
        print(f"  LOO {font:16s} acc={info['correct']}/10 min_margin={info['min_margin']:.3f}")


if __name__ == "__main__":
    main()
