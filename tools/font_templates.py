#!/usr/bin/env python3
"""Generate BLSME staff-symbol templates from OFL font glyphs.

The generator is a dev-only tool: it reads fonts from a local directory (never
from the repository), renders canonical glyph masks, clusters them per symbol
class with k-medoids, and writes 2-3 prototypes per class plus a manifest.

No product code imports this module.  See docs/research/font_template_pilot.md.
"""

from __future__ import annotations

import argparse
import json
import math
from dataclasses import dataclass
from pathlib import Path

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


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--fonts-dir", type=Path, default=Path("build/tmp/font_study/fonts"))
    parser.add_argument(
        "--out", type=Path, default=Path("build/tmp/font_study/templates")
    )
    args = parser.parse_args()

    missing = [name for name, file in FONT_FILES.items() if not (args.fonts_dir / file).exists()]
    if missing:
        raise SystemExit(f"missing fonts in {args.fonts_dir}: {', '.join(missing)}")

    args.out.mkdir(parents=True, exist_ok=True)
    for old_file in args.out.glob("*.png"):
        old_file.unlink()
    font_glyphs: dict[str, dict[str, Glyph]] = {}
    for class_name, glyph_name, codepoint in CLASSES:
        font_glyphs[class_name] = {}
        for font_name, font_file in FONT_FILES.items():
            image = render_glyph(args.fonts_dir / font_file, codepoint)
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
            alpha_to_image(prototype["alpha"]).save(args.out / file_name)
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
    (args.out / "manifest.json").write_text(json.dumps(manifest, indent=1), encoding="utf-8")
    write_contact_sheet(args.out, font_glyphs, chosen)
    print(f"wrote templates to {args.out}")
    for class_name, _, _ in CLASSES:
        selected = manifest["classes"][class_name]["selected"]
        groups = manifest["classes"][class_name]["clusters"]
        print(
            f"{class_name:13s} k={selected['k']} kind={selected['kind']:6s} "
            f"in_set_min={selected['in_set_min']:.3f} loo_min={selected['loo_min']:.3f} "
            f"groups={groups}"
        )


if __name__ == "__main__":
    main()
