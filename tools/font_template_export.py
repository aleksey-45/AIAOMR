#!/usr/bin/env python3
"""Export BLSME mean prototypes as product-facing template data (dev-only).

Reads the manifest and 128x128 mean prototype PNGs written by tools/font_templates.py and
writes two variants: <templates-dir>/export (readable rows) and
<templates-dir>/export_compact (same values, fewer source lines):

  head_template_data.inc  6 head prototypes as tight 4-bit soft-nibble hex
                          (common::GlyphTemplate kSoftNibble, max 48 px + 1 px zero border),
                          tight physical size, per-prototype fitEllipse diagnostics and
                          class-shared measurement frames.
  rest_template_data.inc  11 rest prototypes as deg=17 ASCII '#'/'.' rows, natural
                          per-prototype base size, 4 proposal-first per-kind banks.
  export_manifest.json    selection, dimensions, frames, hashes and file sizes.

The compact variant writes head_prototype_data.inc (one adjacent hex string literal per
glyph) and rest_template_data.inc (flat row-major data string per prototype:
RestPrototypeRecord{id, kind, proposal, width, height, const char* data}).
Pass --compact to write only the compact variant; --out writes a single selected variant.

No fonts or Python are needed at product runtime; the emitted .inc files embed all data.
The original head/rest suite writes only under the export directory (never src/ or include/).
``--suite clef-acc`` exports the 9 BLSME clef/accidental prototypes
(``clef_acc_template_data.inc``) and installs the same text to
``include/aiaomr/common/glyph_templates/clef_acc_template_data.inc`` by default (override with
``--install-inc``); ``--check`` verifies both the build export and the committed header.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import math
from dataclasses import dataclass, field
from pathlib import Path

import cv2
import numpy as np
from PIL import Image

HEAD_CANONICAL_PX = 48
HEAD_PAD_PX = 1
HEAD_TIGHT_ALPHA_MIN = 1.0 / 255.0  # ignore the minimum 8-bit antialias level
HEAD_FIT_ALPHA_MIN = 0.5
REST_BASE_DEG = 17.0
REST_INK_THRESHOLD = 0.35
REST_ALPHA_MIN = 0.5
SMUFL_STAFF_SPACES_PER_EM = 4.0

# manifest class name -> (label, group, hollow_family)
HEAD_CLASSES = (
    ("solid", 0, "solid", False),
    ("half", 1, "hollow_small", True),
    ("whole", 2, "hollow_large", True),
)

# Product final class-shared measurement frames (lead task-23, 2026-12-22): proposal and
# verifiers in one class share the frame so geometry does not follow the winning prototype.
# These match the final head_templates.cpp product values:
#   solid 1.32x0.84@-35, half 1.32x0.96@-35, whole 1.624x1.072@0.
# They are emitted as kHeadClassFrames and manifest head.frame.product_frame.
HEAD_CLASS_FRAMES = {
    "solid": {
        "width_deg": 1.32,
        "height_deg": 0.84,
        "angle_deg": -35.0,
        "source": "product final class frame (head_templates.cpp, lead task-23)",
    },
    "half": {
        "width_deg": 1.32,
        "height_deg": 0.96,
        "angle_deg": -35.0,
        "source": "product final class frame (head_templates.cpp, lead task-23)",
    },
    "whole": {
        "width_deg": 1.624,
        "height_deg": 1.072,
        "angle_deg": 0.0,
        "source": "product final class frame (head_templates.cpp, lead task-23)",
    },
}
# Deprecated head-design suggested class frames (task-13), kept in the manifest only for
# reference; superseded by HEAD_CLASS_FRAMES (product_frame) in task-23.
HEAD_DEPRECATED_SUGGESTED_FRAMES = {
    "solid": {"width_deg": 1.336, "height_deg": 0.917, "angle_deg": -35.0},
    "half": {"width_deg": 1.419, "height_deg": 0.985, "angle_deg": -35.0},
    "whole": {"width_deg": 1.624, "height_deg": 1.072, "angle_deg": 0.0},
}
# Lead's earlier approximate rounded class frames, kept for reference in the manifest only.
HEAD_LEAD_APPROX_FRAMES = {
    "solid": {"width_deg": 1.35, "height_deg": 0.93, "angle_deg": -35.0},
    "half": {"width_deg": 1.32, "height_deg": 1.04, "angle_deg": -35.0},
    "whole": {"width_deg": 1.62, "height_deg": 1.08, "angle_deg": 0.0},
}

# manifest class name -> (kind, C array prefix, proposal prototype index)
# Proposal order follows rest-design (task-14): Q=mean_0, E=mean_0 (alt mean_2),
# 16th=mean_0 (B; alt mean_1 LME), 32nd=mean_0 (BLE). Proposal entries are placed
# first per kind. 16th switched from mean_1 to mean_0 on task-14 measurements:
# staff_gallery 16th 22/22 vs 12/22, seiza 99/98, eternal_flame 13/13.
REST_KINDS = (
    ("quarter_rest", "quarter_rest", "QuarterRest", 0),
    ("eighth_rest", "eighth_rest", "EighthRest", 0),
    ("16th_rest", "16th_rest", "SixteenthRest", 0),
    ("32nd_rest", "32nd_rest", "ThirtySecondRest", 0),
)
REST_PROPOSAL_ALTERNATIVES = {
    "eighth_rest": {
        "prototype_indices": [2],
        "prototype_ids": ["eighth_rest_mean_2"],
        "note": "ME cluster; A/B candidate vs BS mean_0 (not switched).",
    },
    "16th_rest": {
        "prototype_indices": [1],
        "prototype_ids": ["16th_rest_mean_1"],
        "note": (
            "LME cluster; previous default. rest-design task-14: staff_gallery 16th "
            "12/22 with mean_1 vs 22/22 with mean_0, so proposal is mean_0 (B)."
        ),
    },
}
REST_PROPOSAL_EVIDENCE = {
    "16th_rest": (
        "mean_0 (B) selected over mean_1 (LME) by rest-design task-14: staff_gallery 16th "
        "22/22 vs 12/22; seiza 99/98 (rest_f1 0.9847->0.9924); eternal_flame 13/13 "
        "(rest_f1 0.9245 unchanged); 32nd 9/9."
    ),
}

# T01 (2026-12-23): BLSME clef / accidental prototypes, exported to
# include/aiaomr/common/glyph_templates/clef_acc_template_data.inc.
# (class name, fixed K, kind label).  Order defines the bank: kind 0..4.
CLEF_ACC_CLASSES = (
    ("treble_clef", 2, "treble_clef"),
    ("bass_clef", 2, "bass_clef"),
    ("sharp", 1, "sharp"),
    ("flat", 2, "flat"),
    ("natural", 2, "natural"),
)
CLEF_ACC_TIGHT_ALPHA_MIN = 1.0 / 255.0
CLEF_ACC_REF_DEG = 17.0
CLEF_ACC_PROPOSAL_INDEX = 0


def _lround(value: float) -> int:
    return math.floor(value + 0.5)


def _sha256(text: str) -> str:
    return hashlib.sha256(text.encode("utf-8")).hexdigest()


def _f(value: float) -> str:
    return f"{value:.3f}f"


def _bool(value: bool) -> str:
    return "true" if value else "false"


def _write_lf(path: Path, text: str) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    with path.open("w", encoding="utf-8", newline="\n") as handle:
        handle.write(text)


def load_alpha(path: Path) -> np.ndarray:
    """Return ink alpha in [0, 1] (PNG is black ink on white; ink=1)."""
    gray = np.asarray(Image.open(path).convert("L"), dtype=np.float64)
    return 1.0 - gray / 255.0


def ink_bbox(alpha: np.ndarray, threshold: float) -> tuple[int, int, int, int]:
    ys, xs = np.where(alpha > threshold)
    if xs.size == 0:
        raise ValueError("prototype has no ink")
    return int(xs.min()), int(ys.min()), int(xs.max()) + 1, int(ys.max()) + 1


def mean_source_bbox_deg(
    manifest: dict, class_name: str, sources: list[str], px_per_deg: float
) -> tuple[float, float]:
    boxes = manifest["classes"][class_name]["source_bbox_px_at_512"]
    widths = [boxes[name][0] / px_per_deg for name in sources]
    heights = [boxes[name][1] / px_per_deg for name in sources]
    return float(np.mean(widths)), float(np.mean(heights))


def mean_max_bbox_deg(
    manifest: dict, class_name: str, sources: list[str], px_per_deg: float
) -> float:
    boxes = manifest["classes"][class_name]["source_bbox_px_at_512"]
    return float(np.mean([max(boxes[name]) / px_per_deg for name in sources]))


def rotated_bbox(width: float, height: float, angle_deg: float) -> tuple[float, float]:
    theta = math.radians(angle_deg)
    c, s = abs(math.cos(theta)), abs(math.sin(theta))
    a, b = 0.5 * width, 0.5 * height
    return (
        2.0 * math.sqrt((a * c) ** 2 + (b * s) ** 2),
        2.0 * math.sqrt((a * s) ** 2 + (b * c) ** 2),
    )


def fit_ellipse_frame(alpha: np.ndarray, deg_per_px: float) -> tuple[float, float, float]:
    """Fit the outer alpha>=0.5 contour; return (major, minor, angle) in deg."""
    mask = (alpha >= HEAD_FIT_ALPHA_MIN).astype(np.uint8) * 255
    contours, _ = cv2.findContours(mask, cv2.RETR_EXTERNAL, cv2.CHAIN_APPROX_NONE)
    if not contours:
        raise ValueError("prototype has no alpha>=0.5 contour")
    contour = max(contours, key=cv2.contourArea)
    _, (d1, d2), angle = cv2.fitEllipse(contour)
    if d1 >= d2:
        major, minor, major_angle = d1, d2, angle
    else:
        major, minor, major_angle = d2, d1, angle - 90.0
    major_angle = (major_angle + 90.0) % 180.0 - 90.0
    if major_angle <= -90.0 + 1e-9:
        major_angle += 180.0
    return (
        round(major * deg_per_px, 3),
        round(minor * deg_per_px, 3),
        round(major_angle, 3),
    )


@dataclass
class HeadRecord:
    class_name: str
    index: int
    id: str
    file: str
    sources: list[str]
    label: int
    group: str
    hollow_family: bool
    proposal: bool
    tight_width_px: int
    tight_height_px: int
    width_deg: float
    height_deg: float
    canvas_width_deg: float
    canvas_height_deg: float
    fit_frame_width_deg: float
    fit_frame_height_deg: float
    fit_frame_angle_deg: float
    rows: list[str] = field(repr=False)
    ink_fraction: float = 0.0
    class_frame_fits_image_at_17: bool = True
    class_frame_overflow_px_at_17: float = 0.0

    @property
    def canvas_width(self) -> int:
        return len(self.rows[0])

    @property
    def canvas_height(self) -> int:
        return len(self.rows)

    @property
    def hex(self) -> str:
        return "".join(self.rows)


@dataclass
class RestRecord:
    class_name: str
    index: int
    id: str
    file: str
    sources: list[str]
    kind: str
    prefix: str
    proposal: bool
    width: int
    height: int
    source_width_deg: float
    source_height_deg: float
    rows: list[str] = field(repr=False)
    ink_fraction: float = 0.0

    @property
    def array_name(self) -> str:
        return f"k{self.prefix}Mean{self.index}Rows"


def build_head(manifest: dict, templates_dir: Path) -> list[HeadRecord]:
    px_per_deg = float(manifest["render_px"]) / SMUFL_STAFF_SPACES_PER_EM
    records: list[HeadRecord] = []
    for class_name, label, group, hollow_family in HEAD_CLASSES:
        cls = manifest["classes"][class_name]
        class_frame = HEAD_CLASS_FRAMES[class_name]
        frame_bbox_w, frame_bbox_h = rotated_bbox(
            class_frame["width_deg"], class_frame["height_deg"], class_frame["angle_deg"]
        )
        prototypes = sorted(cls["prototypes"], key=lambda item: item["index"])
        for prototype in prototypes:
            alpha = load_alpha(templates_dir / prototype["file"])
            x0, y0, x1, y1 = ink_bbox(alpha, HEAD_TIGHT_ALPHA_MIN)
            tight_width, tight_height = x1 - x0, y1 - y0
            tight = alpha[y0:y1, x0:x1]
            sources = list(prototype["sources"])
            width_deg_raw, height_deg_raw = mean_source_bbox_deg(
                manifest, class_name, sources, px_per_deg
            )
            width_deg = round(width_deg_raw, 3)
            height_deg = round(height_deg_raw, 3)
            tight_max = max(tight_width, tight_height)
            deg_per_px = mean_max_bbox_deg(manifest, class_name, sources, px_per_deg) / tight_max
            fit_w, fit_h, fit_angle = fit_ellipse_frame(alpha, deg_per_px)
            inner_scale = HEAD_CANONICAL_PX / tight_max
            inner_w = max(1, _lround(tight_width * inner_scale))
            inner_h = max(1, _lround(tight_height * inner_scale))
            canvas_w = inner_w + 2 * HEAD_PAD_PX
            canvas_h = inner_h + 2 * HEAD_PAD_PX
            resized = cv2.resize(
                tight.astype(np.float32), (inner_w, inner_h), interpolation=cv2.INTER_AREA
            )
            nibbles = np.rint(np.clip(resized, 0.0, 1.0) * 15.0).astype(np.uint8)
            canvas = np.zeros((canvas_h, canvas_w), dtype=np.uint8)
            canvas[HEAD_PAD_PX : HEAD_PAD_PX + inner_h, HEAD_PAD_PX : HEAD_PAD_PX + inner_w] = (
                nibbles
            )
            rows = ["".join(f"{int(value):x}" for value in row) for row in canvas]
            if HEAD_PAD_PX:
                if any(any(char != "0" for char in row) for row in rows[:HEAD_PAD_PX]):
                    raise ValueError("head top border is not zero")
                if any(any(char != "0" for char in row) for row in rows[-HEAD_PAD_PX:]):
                    raise ValueError("head bottom border is not zero")
                if any(row[0] != "0" or row[-1] != "0" for row in rows):
                    raise ValueError("head side border is not zero")
            proposal = prototype["index"] == 0
            image_w = max(1, _lround(width_deg * REST_BASE_DEG)) + 2 * HEAD_PAD_PX
            image_h = max(1, _lround(height_deg * REST_BASE_DEG)) + 2 * HEAD_PAD_PX
            overflow = max(
                0.0,
                round(frame_bbox_w * REST_BASE_DEG - image_w, 3),
                round(frame_bbox_h * REST_BASE_DEG - image_h, 3),
            )
            record = HeadRecord(
                class_name=class_name,
                index=int(prototype["index"]),
                id=f"{class_name}_{prototype['index']}",
                file=prototype["file"],
                sources=sources,
                label=label,
                group=group,
                hollow_family=hollow_family,
                proposal=proposal,
                tight_width_px=tight_width,
                tight_height_px=tight_height,
                width_deg=width_deg,
                height_deg=height_deg,
                canvas_width_deg=round(width_deg * canvas_w / inner_w, 3),
                canvas_height_deg=round(height_deg * canvas_h / inner_h, 3),
                fit_frame_width_deg=fit_w,
                fit_frame_height_deg=fit_h,
                fit_frame_angle_deg=fit_angle,
                rows=rows,
                ink_fraction=round(float((canvas >= 8).mean()), 4),
                class_frame_fits_image_at_17=overflow == 0.0,
                class_frame_overflow_px_at_17=overflow,
            )
            records.append(record)
    _validate_head(records)
    return records


def _validate_head(records: list[HeadRecord]) -> None:
    if len(records) != 6:
        raise ValueError(f"expected 6 head prototypes, got {len(records)}")
    if sum(record.proposal for record in records) != 3:
        raise ValueError("expected 3 head proposals")
    for record in records:
        if len(record.hex) != record.canvas_width * record.canvas_height:
            raise ValueError(f"{record.id}: bad hex length")
        if any(char not in "0123456789abcdef" for char in record.hex):
            raise ValueError(f"{record.id}: non-hex nibble")
        if record.canvas_width <= 2 * HEAD_PAD_PX or record.canvas_height <= 2 * HEAD_PAD_PX:
            raise ValueError(f"{record.id}: empty inner bitmap")
        if record.width_deg <= 0 or record.height_deg <= 0:
            raise ValueError(f"{record.id}: non-positive physical size")
        if record.fit_frame_width_deg <= 0 or record.fit_frame_height_deg <= 0:
            raise ValueError(f"{record.id}: non-positive fit frame")
    labels = sorted(record.label for record in records)
    if labels != [0, 0, 1, 1, 2, 2]:
        raise ValueError(f"unexpected head labels: {labels}")


def build_rest(manifest: dict, templates_dir: Path) -> list[RestRecord]:
    px_per_deg = float(manifest["render_px"]) / SMUFL_STAFF_SPACES_PER_EM
    records: list[RestRecord] = []
    for class_name, kind, prefix, proposal_index in REST_KINDS:
        cls = manifest["classes"][class_name]
        prototypes = sorted(cls["prototypes"], key=lambda item: item["index"])
        ordered = [item for item in prototypes if item["index"] == proposal_index]
        ordered += [item for item in prototypes if item["index"] != proposal_index]
        if len(ordered) != len(prototypes):
            raise ValueError(f"{class_name}: proposal index {proposal_index} not found")
        for prototype in ordered:
            alpha = load_alpha(templates_dir / prototype["file"])
            x0, y0, x1, y1 = ink_bbox(alpha, REST_ALPHA_MIN)
            tight = alpha[y0:y1, x0:x1]
            sources = list(prototype["sources"])
            source_w_deg, source_h_deg = mean_source_bbox_deg(
                manifest, class_name, sources, px_per_deg
            )
            width = max(3, _lround(source_w_deg * REST_BASE_DEG))
            height = max(3, _lround(source_h_deg * REST_BASE_DEG))
            resized = cv2.resize(
                tight.astype(np.float32), (width, height), interpolation=cv2.INTER_AREA
            )
            ink = resized >= REST_INK_THRESHOLD
            rows = ["".join("#" if value else "." for value in row) for row in ink]
            records.append(
                RestRecord(
                    class_name=class_name,
                    index=int(prototype["index"]),
                    id=f"{class_name}_mean_{prototype['index']}",
                    file=prototype["file"],
                    sources=sources,
                    kind=kind,
                    prefix=prefix,
                    proposal=prototype["index"] == proposal_index,
                    width=width,
                    height=height,
                    source_width_deg=round(source_w_deg, 4),
                    source_height_deg=round(source_h_deg, 4),
                    rows=rows,
                    ink_fraction=round(float(ink.mean()), 4),
                )
            )
    _validate_rest(records)
    return records


def _validate_rest(records: list[RestRecord]) -> None:
    if len(records) != 11:
        raise ValueError(f"expected 11 rest prototypes, got {len(records)}")
    by_kind: dict[str, list[RestRecord]] = {}
    for record in records:
        by_kind.setdefault(record.kind, []).append(record)
        if len(record.rows) != record.height:
            raise ValueError(f"{record.id}: row count != height")
        if any(len(row) != record.width for row in record.rows):
            raise ValueError(f"{record.id}: row width != width")
        if any(char not in "#." for row in record.rows for char in row):
            raise ValueError(f"{record.id}: non-ASCII-mask char")
        if "#" not in "".join(record.rows):
            raise ValueError(f"{record.id}: empty template")
    expected = {"quarter_rest": 2, "eighth_rest": 3, "16th_rest": 3, "32nd_rest": 3}
    if {kind: len(items) for kind, items in by_kind.items()} != expected:
        raise ValueError(f"unexpected rest kind counts: {by_kind.keys()}")
    for kind, items in by_kind.items():
        if sum(item.proposal for item in items) != 1:
            raise ValueError(f"{kind}: expected exactly one proposal")
        if not items[0].proposal:
            raise ValueError(f"{kind}: proposal must be first in the bank")


# --- BLSME clef / accidental prototypes (T01, 2026-12-23) -------------------


@dataclass
class ClefAccRecord:
    class_name: str
    kind: int
    index: int
    id: str
    file: str
    sources: list[str]
    medoid_source: str
    proposal: bool
    tight_width_px: int
    tight_height_px: int
    width_deg: float
    height_deg: float
    image_width_px_at_17: int
    image_height_px_at_17: int
    rows: list[str] = field(repr=False)
    ink_fraction: float = 0.0

    @property
    def canvas_width(self) -> int:
        return len(self.rows[0])

    @property
    def canvas_height(self) -> int:
        return len(self.rows)

    @property
    def hex(self) -> str:
        return "".join(self.rows)


def build_clef_acc(manifest: dict, templates_dir: Path) -> list[ClefAccRecord]:
    """Build the nine tight soft-nibble prototypes from the clef/acc manifest."""
    px_per_deg = float(manifest["render_px"]) / SMUFL_STAFF_SPACES_PER_EM
    records: list[ClefAccRecord] = []
    for kind, (class_name, expected_k, _label) in enumerate(CLEF_ACC_CLASSES):
        cls = manifest["classes"][class_name]
        prototypes = sorted(cls["prototypes"], key=lambda item: item["index"])
        if [prototype["index"] for prototype in prototypes] != list(range(expected_k)):
            raise ValueError(f"{class_name}: expected prototype indices 0..{expected_k - 1}")
        for prototype in prototypes:
            alpha = load_alpha(templates_dir / prototype["file"])
            x0, y0, x1, y1 = ink_bbox(alpha, CLEF_ACC_TIGHT_ALPHA_MIN)
            tight = alpha[y0:y1, x0:x1]
            nibbles = np.rint(np.clip(tight, 0.0, 1.0) * 15.0).astype(np.uint8)
            rows = ["".join(f"{int(value):x}" for value in row) for row in nibbles]
            sources = list(prototype["sources"])
            source_w_deg, source_h_deg = mean_source_bbox_deg(
                manifest, class_name, sources, px_per_deg
            )
            width_deg = round(source_w_deg, 3)
            height_deg = round(source_h_deg, 3)
            record = ClefAccRecord(
                class_name=class_name,
                kind=kind,
                index=int(prototype["index"]),
                id=f"{class_name}_{prototype['index']}",
                file=prototype["file"],
                sources=sources,
                medoid_source=prototype.get("medoid_source", ""),
                proposal=prototype["index"] == CLEF_ACC_PROPOSAL_INDEX,
                tight_width_px=x1 - x0,
                tight_height_px=y1 - y0,
                width_deg=width_deg,
                height_deg=height_deg,
                image_width_px_at_17=max(1, _lround(width_deg * CLEF_ACC_REF_DEG)),
                image_height_px_at_17=max(1, _lround(height_deg * CLEF_ACC_REF_DEG)),
                rows=rows,
                ink_fraction=round(float((nibbles >= 8).mean()), 4),
            )
            records.append(record)
    _validate_clef_acc(records)
    return records


def _validate_clef_acc(records: list[ClefAccRecord]) -> None:
    if len(records) != 9:
        raise ValueError(f"expected 9 clef/acc prototypes, got {len(records)}")
    expected = {class_name: k for class_name, k, _ in CLEF_ACC_CLASSES}
    counts: dict[str, int] = {}
    for record in records:
        counts[record.class_name] = counts.get(record.class_name, 0) + 1
        if len(record.rows) != record.tight_height_px:
            raise ValueError(f"{record.id}: row count != tight height")
        if any(len(row) != record.tight_width_px for row in record.rows):
            raise ValueError(f"{record.id}: row width != tight width")
        if any(char not in "0123456789abcdef" for row in record.rows for char in row):
            raise ValueError(f"{record.id}: non-hex nibble")
        if "".join(record.rows).strip("0") == "":
            raise ValueError(f"{record.id}: empty template")
        if record.width_deg <= 0 or record.height_deg <= 0:
            raise ValueError(f"{record.id}: non-positive physical size")
        if record.image_width_px_at_17 < 2 or record.image_height_px_at_17 < 2:
            raise ValueError(f"{record.id}: image at deg=17 is too small")
    if counts != expected:
        raise ValueError(f"unexpected clef/acc prototype counts: {counts}")
    for class_name, expected_k, _ in CLEF_ACC_CLASSES:
        items = [record for record in records if record.class_name == class_name]
        if len(items) != expected_k:
            raise ValueError(f"{class_name}: expected {expected_k} prototypes, got {len(items)}")
        if [item.index for item in items] != list(range(expected_k)):
            raise ValueError(f"{class_name}: prototype indices must be 0..{expected_k - 1}")
        if [item.proposal for item in items] != [True] + [False] * (expected_k - 1):
            raise ValueError(f"{class_name}: exactly prototype 0 must be the proposal")


def _clef_acc_bank_metadata(records: list[ClefAccRecord]) -> list[dict]:
    banks = []
    begin = 0
    for kind, (class_name, expected_k, _label) in enumerate(CLEF_ACC_CLASSES):
        items = [record for record in records if record.class_name == class_name]
        banks.append(
            {
                "kind": kind,
                "class": class_name,
                "begin": begin,
                "count": len(items),
                "proposal_id": next(record.id for record in items if record.proposal),
                "verifier_ids": [record.id for record in items if not record.proposal],
                "prototypes": [
                    {
                        "index": begin + offset,
                        "id": record.id,
                        "source_file": record.file,
                        "sources": record.sources,
                        "medoid_source": record.medoid_source,
                        "proposal": record.proposal,
                        "tight_width_px": record.tight_width_px,
                        "tight_height_px": record.tight_height_px,
                        "width_deg": record.width_deg,
                        "height_deg": record.height_deg,
                        "image_width_px_at_17": record.image_width_px_at_17,
                        "image_height_px_at_17": record.image_height_px_at_17,
                        "ink_fraction_nibble_ge_8": record.ink_fraction,
                        "hex_length": len(record.hex),
                        "hex_sha256": _sha256(record.hex),
                    }
                    for offset, record in enumerate(items)
                ],
            }
        )
        begin += len(items)
    return banks


def render_clef_acc_inc(records: list[ClefAccRecord]) -> str:
    lines = [
        "// Generated by tools/font_template_export.py --suite clef-acc; DO NOT EDIT.",
        "// schema: aiaomr/blsme-clef-acc-templates@2 (product export: clef/acc bank)",
        "// Source: BLSME mean prototypes (aiaomr/blsme-clef-acc-templates@2); no fonts embedded.",
        "// 9 prototypes, bank order by kind: treble_clef [0,2), bass_clef [2,4), sharp [4,5),",
        "//   flat [5,7), natural [7,9). Index 0 of each kind is the proposal; every prototype",
        "//   also serves as a verifier. K = 2/2/1/2/2.",
        "// Bitmap: common::GlyphTemplate kSoftNibble, alpha row-major, 1 hex/px (0=paper,",
        "//   f=ink); tight ink bbox (alpha > 1/255) of the 128x128 mean prototype, no border",
        "//   and no downscale (max tight dimension <= 112 px). Binary = nibble >= 8 (alpha>=0.5).",
        "// Render recipe: resize the tight glyph to (lround(width_deg*deg),",
        "//   lround(height_deg*deg)) px; no padding. width_deg/height_deg = mean cluster",
        "//   source bbox@512 / 128 (SMuFL 1 deg = 0.25 em; 128 px/deg at render_px=512).",
        "// proposal=true for treble_clef_0, bass_clef_0, sharp_0, flat_0, natural_0 (5 proposals).",
        "// clang-format off",
        "#include <array>",
        "",
        '#include "aiaomr/common/glyph_template.hpp"',
        "",
        "namespace aiaomr::common::glyph_templates::blsme {",
        "",
        "struct ClefAccPrototypeRecord {",
        "    common::GlyphTemplate glyph;",
        "    const char* id;",
        "    const char* kind_name;",
        "    int kind;",
        "    bool proposal;",
        "    const char* sources;  // B= Bravura, L= Leland, S= Sebastian, M= Maestro, E= Engraver",
        "    int tight_width_px;",
        "    int tight_height_px;",
        "    float width_deg;",
        "    float height_deg;",
        "    int image_width_px_at_17;",
        "    int image_height_px_at_17;",
        "};",
        "",
        f"inline constexpr std::array<ClefAccPrototypeRecord, {len(records)}> kClefAccPrototypes = {{{{",
    ]
    abbreviations = {
        "Bravura": "B",
        "Leland": "L",
        "Sebastian": "S",
        "Finale Maestro": "M",
        "Finale Engraver": "E",
    }
    for record in records:
        source_label = "".join(abbreviations[name] for name in record.sources)
        lines.append(
            f"    {{{{{record.canvas_width}, {record.canvas_height}, {record.kind}, "
            f'common::GlyphTemplateEncoding::kSoftNibble, "{record.hex}"}}, '
            f'"{record.id}", "{record.class_name}", {record.kind}, {_bool(record.proposal)}, '
            f'"{source_label}", {record.tight_width_px}, {record.tight_height_px}, '
            f"{_f(record.width_deg)}, {_f(record.height_deg)}, "
            f"{record.image_width_px_at_17}, {record.image_height_px_at_17}}},"
        )
    lines.append("}};")
    lines.append("")
    lines.append(
        f"inline constexpr int kClefAccPrototypeCount = {len(records)};"
    )
    begins = [bank["begin"] for bank in _clef_acc_bank_metadata(records)]
    counts = [bank["count"] for bank in _clef_acc_bank_metadata(records)]
    lines.append(
        "inline constexpr std::array<int, 5> kClefAccKindBegin = "
        + "{{" + ", ".join(str(value) for value in begins) + "}};"
    )
    lines.append(
        "inline constexpr std::array<int, 5> kClefAccKindCount = "
        + "{{" + ", ".join(str(value) for value in counts) + "}};"
    )
    lines.append("")
    lines.append("}  // namespace aiaomr::common::glyph_templates::blsme")
    lines.append("// clang-format on")
    return "\n".join(lines) + "\n"


def build_clef_acc_export_manifest(
    source_manifest: dict,
    source_manifest_sha: str,
    source_manifest_path: Path,
    records: list[ClefAccRecord],
    files: dict[str, dict],
) -> dict:
    px_per_deg = float(source_manifest["render_px"]) / SMUFL_STAFF_SPACES_PER_EM
    banks = _clef_acc_bank_metadata(records)
    prototypes = []
    for record in records:
        prototypes.append(
            {
                "id": record.id,
                "class": record.class_name,
                "kind": record.kind,
                "proposal": record.proposal,
                "source_file": record.file,
                "sources": record.sources,
                "medoid_source": record.medoid_source,
                "tight_width_px": record.tight_width_px,
                "tight_height_px": record.tight_height_px,
                "width_deg": record.width_deg,
                "height_deg": record.height_deg,
                "image_width_px_at_17": record.image_width_px_at_17,
                "image_height_px_at_17": record.image_height_px_at_17,
                "ink_fraction_nibble_ge_8": record.ink_fraction,
                "hex_length": len(record.hex),
                "hex_sha256": _sha256(record.hex),
            }
        )
    return {
        "schema": "aiaomr/blsme-clef-acc-product-templates@1",
        "variant": "official",
        "generator": {
            "script": "tools/font_template_export.py --suite clef-acc",
            "tight_alpha_min": CLEF_ACC_TIGHT_ALPHA_MIN,
            "reference_deg": CLEF_ACC_REF_DEG,
            "nibble_binary_min": 8,
        },
        "source": {
            "schema": source_manifest["schema"],
            "manifest": source_manifest_path.as_posix(),
            "manifest_sha256": source_manifest_sha,
            "fonts": source_manifest["fonts"],
            "render_px": source_manifest["render_px"],
            "px_per_deg": px_per_deg,
            "canonical_px": source_manifest["canonical_px"],
            "inner_px": source_manifest["inner_px"],
        },
        "selection": {
            "count": len(records),
            "proposal_count": sum(record.proposal for record in records),
            "proposal_ids": [record.id for record in records if record.proposal],
            "verifier_only_ids": [record.id for record in records if not record.proposal],
            "bank_order": [record.id for record in records],
            "banks": banks,
            "rule": (
                "K fixed per class (2/2/1/2/2); mean prototypes; closed-set partition maximizes "
                "worst-case in-set NCC; proposal is prototype 0 of each kind and also a verifier; "
                "LOO in the source manifest is a held-out-font stress diagnostic only"
            ),
        },
        "render": {
            "encoding": (
                "common::GlyphTemplate kSoftNibble, 1 hex/px row-major, tight ink bbox, "
                "no border/no downscale; binary = nibble >= 8"
            ),
            "recipe": (
                "resize tight glyph to (lround(width_deg*deg), lround(height_deg*deg)); "
                "image_*_px_at_17 is that size at deg=17; no padding"
            ),
            "polarity": "hex f = ink; preview PNGs are black ink on white",
        },
        "prototypes": prototypes,
        "files": files,
    }


def _class_frame_manifest(records: list[HeadRecord]) -> dict:
    widths: dict[str, list[float]] = {}
    heights: dict[str, list[float]] = {}
    angles: dict[str, list[float]] = {}
    for record in records:
        widths.setdefault(record.class_name, []).append(record.fit_frame_width_deg)
        heights.setdefault(record.class_name, []).append(record.fit_frame_height_deg)
        angles.setdefault(record.class_name, []).append(record.fit_frame_angle_deg)
    mean_frames = {}
    for class_name in ("solid", "half", "whole"):
        mean_frames[class_name] = {
            "width_deg": round(float(np.mean(widths[class_name])), 3),
            "height_deg": round(float(np.mean(heights[class_name])), 3),
            "mean_angle_deg": round(float(np.mean(angles[class_name])), 3),
        }

    def with_bbox(frame: dict) -> dict:
        item = dict(frame)
        bbox_w, bbox_h = rotated_bbox(item["width_deg"], item["height_deg"], item["angle_deg"])
        item["bbox_width_deg"] = round(bbox_w, 3)
        item["bbox_height_deg"] = round(bbox_h, 3)
        return item

    product = {"status": "active"}
    for class_name in ("solid", "half", "whole"):
        product[class_name] = with_bbox(HEAD_CLASS_FRAMES[class_name])
    deprecated = {"status": "deprecated"}
    for class_name in ("solid", "half", "whole"):
        frame = with_bbox(HEAD_DEPRECATED_SUGGESTED_FRAMES[class_name])
        frame["note"] = "superseded by head.frame.product_frame (task-23)"
        deprecated[class_name] = frame
    return {
        "product_frame": product,
        "fit_frame": {
            "status": "diagnostic_only",
            "note": (
                "per-prototype fitEllipse values are diagnostic only and must not drive "
                "geometry; prop/verifier share product_frame"
            ),
            "per_prototype_field": "fit_frame_*_deg on each head prototype",
            "mean": mean_frames,
        },
        "deprecated_suggested": deprecated,
        "deprecated_lead_approx": {
            "status": "deprecated_reference",
            "note": "lead's earlier approximate class frames; reference only",
            "frames": HEAD_LEAD_APPROX_FRAMES,
        },
        "policy": (
            "Use head.frame.product_frame == kHeadClassFrames (solid 1.32x0.84@-35, "
            "half 1.32x0.96@-35, whole 1.624x1.072@0) for the proposal and all verifiers "
            "of a class so geometry does not depend on which prototype wins. fit_frame_* "
            "and deprecated_suggested are diagnostics/reference only."
        ),
    }


def render_head_inc(records: list[HeadRecord]) -> str:
    lines = [
        "// Generated by tools/font_template_export.py; DO NOT EDIT.",
        "// schema: aiaomr/blsme-head-templates@1",
        "// Source: BLSME mean prototypes (aiaomr/blsme-font-templates@1); no fonts embedded.",
        "// Bitmap: common::GlyphTemplate kSoftNibble, alpha row-major, 1 hex/px (0=paper,",
        "//   f=ink); tight ink bbox (alpha > 1/255) scaled to max 48 px + 1 px zero border.",
        "// Render recipe: strip the 1 px border, resize the inner (glyph.width-2 x",
        "//   glyph.height-2) bitmap to (lround(width_deg*deg), lround(height_deg*deg)), then",
        "//   add 1 px zero border. canvas_*_deg is the border-inclusive physical size.",
        "// width_deg/height_deg: inner tight physical size = mean cluster source bbox@512 /128.",
        "// Units: deg = staff space (SMuFL 1 deg = 0.25 em; source UPEM=1000; 128 px/deg@512).",
        "// fit_frame_*: fitEllipse on this prototype's alpha>=0.5 outer contour; diagnostic.",
        "// kHeadClassFrames: product final class-shared measurement frame for proposal +",
        "//   verifiers (matches head_templates.cpp): solid 1.32x0.84@-35, half 1.32x0.96@-35,",
        "//   whole 1.624x1.072@0. Use this for geometry; per-prototype fit_frame_* is diagnostic.",
        "//   bbox_*_deg is the rotated extent of the class frame (for geometry canvas sizing;",
        "//   whole_1 overflows the tight image by ~0.6 px at deg=17 -- pad if needed).",
        "// label: 0=solid, 1=half, 2=whole; label!=0 => hollow family;",
        "//   group = kSolid / kHollowSmall / kHollowLarge. proposal=true for [0],[2],[4].",
        "// clang-format off",
        "#include <array>",
        "",
        '#include "aiaomr/common/glyph_template.hpp"',
        "",
        "namespace aiaomr::measure::detail::blsme {",
        "",
        "struct HeadPrototypeRecord {",
        "    common::GlyphTemplate glyph;",
        "    bool proposal;",
        "    float width_deg;",
        "    float height_deg;",
        "    float canvas_width_deg;",
        "    float canvas_height_deg;",
        "    float fit_frame_width_deg;",
        "    float fit_frame_height_deg;",
        "    float fit_frame_angle_deg;",
        "};",
        "",
        "struct HeadClassFrame {",
        "    int label;",
        "    float width_deg;",
        "    float height_deg;",
        "    float angle_deg;",
        "    float bbox_width_deg;",
        "    float bbox_height_deg;",
        "};",
        "",
        f"inline constexpr std::array<HeadPrototypeRecord, {len(records)}> kHeadPrototypes = {{{{",
    ]
    for record in records:
        lines.append(
            f"    {{{{{record.canvas_width}, {record.canvas_height}, {record.label}, "
            "common::GlyphTemplateEncoding::kSoftNibble,"
        )
        for row in record.rows[:-1]:
            lines.append(f'      "{row}"')
        lines.append(f'      "{record.rows[-1]}"}},')
        lines.append(
            f"     {_bool(record.proposal)}, {_f(record.width_deg)}, "
            f"{_f(record.height_deg)}, {_f(record.canvas_width_deg)}, "
            f"{_f(record.canvas_height_deg)}, {_f(record.fit_frame_width_deg)}, "
            f"{_f(record.fit_frame_height_deg)}, {_f(record.fit_frame_angle_deg)}}},"
        )
    lines.append("}};")
    lines.append("")
    lines.append("inline constexpr std::array<HeadClassFrame, 3> kHeadClassFrames = {{")
    for class_name, label, _, _ in HEAD_CLASSES:
        frame = HEAD_CLASS_FRAMES[class_name]
        bbox_w, bbox_h = rotated_bbox(frame["width_deg"], frame["height_deg"], frame["angle_deg"])
        lines.append(
            f"    {{{label}, {_f(frame['width_deg'])}, {_f(frame['height_deg'])}, "
            f"{_f(frame['angle_deg'])}, {_f(round(bbox_w, 3))}, {_f(round(bbox_h, 3))}}},"
        )
    lines.append("}};")
    lines.append("")
    lines.append("}  // namespace aiaomr::measure::detail::blsme")
    lines.append("// clang-format on")
    return "\n".join(lines) + "\n"


def render_rest_inc(records: list[RestRecord]) -> str:
    lines = [
        "// Generated by tools/font_template_export.py; DO NOT EDIT.",
        "// schema: aiaomr/blsme-rest-templates@1",
        "// 11 prototypes grouped by kind in kRestPrototypes:",
        "//   [0,2)=quarter_rest, [2,5)=eighth_rest, [5,8)=16th_rest, [8,11)=32nd_rest.",
        "//   Within each kind index 0 is the proposal (scan template); the rest are verifier",
        "//   templates. 4 proposals + 7 verifier-only prototypes; all 11 are active",
        "//   (each proposal also serves as a verifier).",
        "// Rows: ASCII '#'=ink, '.'=paper, row-major; each row width chars, height rows.",
        "// Base size: natural per-prototype source-em size at deg=17 = mean cluster font",
        "//   bbox@512 /128 *17, rounded; runtime target = max(3, lround(width*deg/17)).",
        "// Rows derived from mean prototype alpha>=0.5 tight bbox, area-downscaled to base",
        "//   size, ink threshold >= 0.35 (source PNGs from tools/font_templates.py).",
        "// Proposal ids: quarter_rest_mean_0, eighth_rest_mean_0, 16th_rest_mean_0 (B),",
        "//   32nd_rest_mean_0 (BLE); alternatives in manifest: eighth mean_2, 16th mean_1.",
        "// clang-format off",
        "#include <array>",
        "",
        "namespace aiaomr::measure::detail::blsme {",
        "",
        "struct RestPrototypeRecord {",
        "    const char* id;",
        "    const char* kind;",
        "    bool proposal;",
        "    int width;",
        "    int height;",
        "    const char* const* rows;",
        "};",
        "",
    ]
    for record in records:
        lines.append(f"static const char* const {record.array_name}[] = {{")
        for row in record.rows:
            lines.append(f'    "{row}",')
        lines.append("};")
        lines.append("")
    lines.append(
        f"inline constexpr std::array<RestPrototypeRecord, {len(records)}> kRestPrototypes = {{{{"
    )
    for record in records:
        lines.append(
            f'    {{"{record.id}", "{record.kind}", {_bool(record.proposal)}, '
            f"{record.width}, {record.height}, {record.array_name}}},"
        )
    lines.append("}};")
    lines.append("")
    lines.append(f"static constexpr int kRestPrototypeCount = {len(records)};")
    begin = 0
    for class_name, kind, prefix, _ in REST_KINDS:
        count = sum(1 for record in records if record.kind == kind)
        lines.append(f"static constexpr int k{prefix}Begin = {begin};")
        lines.append(f"static constexpr int k{prefix}Count = {count};")
        begin += count
    lines.append("")
    lines.append("}  // namespace aiaomr::measure::detail::blsme")
    lines.append("// clang-format on")
    return "\n".join(lines) + "\n"


def render_compact_head_inc(records: list[HeadRecord]) -> str:
    lines = [
        "// Generated by tools/font_template_export.py --compact; DO NOT EDIT.",
        "// schema: aiaomr/blsme-head-templates@1 (compact layout; values identical to export/)",
        "// Bitmap: common::GlyphTemplate kSoftNibble, 1 hex/px row-major (0=paper, f=ink);",
        "//   tight max 48 px + 1 px zero border; one adjacent hex string literal per glyph.",
        "// width_deg/height_deg = inner tight physical size (mean cluster source bbox@512 /128).",
        "// Render: strip 1 px border, resize inner to (lround(width_deg*deg),",
        "//   lround(height_deg*deg)), add 1 px zero border. fit_frame_* = fitEllipse (diagnostic).",
        "// kHeadClassFrames = product final class-shared geometry frame (head_templates.cpp):",
        "//   solid 1.32x0.84@-35, half 1.32x0.96@-35, whole 1.624x1.072@0; fit_frame_* is",
        "//   diagnostic only; whole_1 overflows tight image by ~0.6 px @17 (see manifest).",
        "// label: 0=solid, 1=half, 2=whole; proposal=true for [0],[2],[4].",
        "// clang-format off",
        "#include <array>",
        "",
        '#include "aiaomr/common/glyph_template.hpp"',
        "",
        "namespace aiaomr::measure::detail::blsme {",
        "",
        "struct HeadPrototypeRecord {",
        "    common::GlyphTemplate glyph;",
        "    bool proposal;",
        "    float width_deg;",
        "    float height_deg;",
        "    float canvas_width_deg;",
        "    float canvas_height_deg;",
        "    float fit_frame_width_deg;",
        "    float fit_frame_height_deg;",
        "    float fit_frame_angle_deg;",
        "};",
        "",
        "struct HeadClassFrame {",
        "    int label;",
        "    float width_deg;",
        "    float height_deg;",
        "    float angle_deg;",
        "    float bbox_width_deg;",
        "    float bbox_height_deg;",
        "};",
        "",
        f"inline constexpr std::array<HeadPrototypeRecord, {len(records)}> kHeadPrototypes = {{{{",
    ]
    for record in records:
        lines.append(
            f"    {{{{{record.canvas_width}, {record.canvas_height}, {record.label}, "
            f'common::GlyphTemplateEncoding::kSoftNibble, "{record.hex}"}}, '
            f"{_bool(record.proposal)}, {_f(record.width_deg)}, {_f(record.height_deg)}, "
            f"{_f(record.canvas_width_deg)}, {_f(record.canvas_height_deg)}, "
            f"{_f(record.fit_frame_width_deg)}, {_f(record.fit_frame_height_deg)}, "
            f"{_f(record.fit_frame_angle_deg)}}},"
        )
    lines.append("}};")
    lines.append("")
    lines.append("inline constexpr std::array<HeadClassFrame, 3> kHeadClassFrames = {{")
    for class_name, label, _, _ in HEAD_CLASSES:
        frame = HEAD_CLASS_FRAMES[class_name]
        bbox_w, bbox_h = rotated_bbox(frame["width_deg"], frame["height_deg"], frame["angle_deg"])
        lines.append(
            f"    {{{label}, {_f(frame['width_deg'])}, {_f(frame['height_deg'])}, "
            f"{_f(frame['angle_deg'])}, {_f(round(bbox_w, 3))}, {_f(round(bbox_h, 3))}}},"
        )
    lines.append("}};")
    lines.append("")
    lines.append("}  // namespace aiaomr::measure::detail::blsme")
    lines.append("// clang-format on")
    return "\n".join(lines) + "\n"


def render_compact_rest_inc(records: list[RestRecord]) -> str:
    lines = [
        "// Generated by tools/font_template_export.py --compact; DO NOT EDIT.",
        "// schema: aiaomr/blsme-rest-templates@1 (compact layout; values identical to export/)",
        "// kRestPrototypes order: [0,2)=quarter_rest, [2,5)=eighth_rest, [5,8)=16th_rest,",
        "//   [8,11)=32nd_rest; proposal is first in each kind slice; 4 proposals + 7",
        "//   verifier-only prototypes (all 11 active).",
        "// data: flat row-major ASCII, '#'=ink '.'=paper, strlen(data)==width*height, row=width.",
        "// Base size: natural per-prototype source-em size at deg=17 (mean cluster bbox@512/128*17);",
        "//   runtime target = max(3, lround(width*deg/17)); ink threshold >= 0.35.",
        "// Proposal ids: quarter_rest_mean_0, eighth_rest_mean_0, 16th_rest_mean_0 (B),",
        "//   32nd_rest_mean_0 (BLE); alternatives in export_manifest.json.",
        "// clang-format off",
        "#include <array>",
        "",
        "namespace aiaomr::measure::detail::blsme {",
        "",
        "struct RestPrototypeRecord {",
        "    const char* id;",
        "    const char* kind;",
        "    bool proposal;",
        "    int width;",
        "    int height;",
        "    const char* data;  // flat row-major, '#'=ink '.'=paper, length=width*height",
        "};",
        "",
        f"inline constexpr std::array<RestPrototypeRecord, {len(records)}> kRestPrototypes = {{{{",
    ]
    for record in records:
        data = "".join(record.rows)
        lines.append(
            f'    {{"{record.id}", "{record.kind}", {_bool(record.proposal)}, '
            f'{record.width}, {record.height}, "{data}"}},'
        )
    lines.append("}};")
    lines.append("")
    lines.append(f"static constexpr int kRestPrototypeCount = {len(records)};")
    begin = 0
    for class_name, kind, prefix, _ in REST_KINDS:
        count = sum(1 for record in records if record.kind == kind)
        lines.append(f"static constexpr int k{prefix}Begin = {begin};")
        lines.append(f"static constexpr int k{prefix}Count = {count};")
        begin += count
    lines.append("")
    lines.append("}  // namespace aiaomr::measure::detail::blsme")
    lines.append("// clang-format on")
    return "\n".join(lines) + "\n"


def build_manifest(
    source_manifest: dict,
    source_manifest_sha: str,
    source_manifest_path: Path,
    head_records: list[HeadRecord],
    rest_records: list[RestRecord],
    files: dict[str, dict],
    variant: str = "official",
) -> dict:
    px_per_deg = float(source_manifest["render_px"]) / SMUFL_STAFF_SPACES_PER_EM
    compact = variant == "compact"
    head_prototypes = []
    for record in head_records:
        head_prototypes.append(
            {
                "id": record.id,
                "class": record.class_name,
                "label": record.label,
                "group": record.group,
                "hollow_family": record.hollow_family,
                "proposal": record.proposal,
                "source_file": record.file,
                "sources": record.sources,
                "tight_width_px": record.tight_width_px,
                "tight_height_px": record.tight_height_px,
                "canvas_width_px": record.canvas_width,
                "canvas_height_px": record.canvas_height,
                "width_deg": record.width_deg,
                "height_deg": record.height_deg,
                "canvas_width_deg": record.canvas_width_deg,
                "canvas_height_deg": record.canvas_height_deg,
                "image_width_px_at_17": _lround(record.width_deg * REST_BASE_DEG) + 2 * HEAD_PAD_PX,
                "image_height_px_at_17": _lround(record.height_deg * REST_BASE_DEG)
                + 2 * HEAD_PAD_PX,
                "fit_frame_width_deg": record.fit_frame_width_deg,
                "fit_frame_height_deg": record.fit_frame_height_deg,
                "fit_frame_angle_deg": record.fit_frame_angle_deg,
                "class_frame_fits_image_at_17": record.class_frame_fits_image_at_17,
                "class_frame_overflow_px_at_17": record.class_frame_overflow_px_at_17,
                "hex_length": len(record.hex),
                "hex_sha256": _sha256(record.hex),
                "ink_fraction_nibble_ge_8": record.ink_fraction,
            }
        )
    head_proposal_ids = [record.id for record in head_records if record.proposal]
    head_verifier_ids = [record.id for record in head_records if not record.proposal]

    rest_prototypes = []
    banks = []
    begin = 0
    for class_name, kind, prefix, _ in REST_KINDS:
        items = [record for record in rest_records if record.kind == kind]
        bank_prototypes = []
        for record in items:
            entry = {
                "index": begin + len(bank_prototypes),
                "id": record.id,
                "source_file": record.file,
                "sources": record.sources,
                "proposal": record.proposal,
                "width": record.width,
                "height": record.height,
                "source_width_deg": record.source_width_deg,
                "source_height_deg": record.source_height_deg,
                "ink_fraction": record.ink_fraction,
                "rows_sha256": _sha256("\n".join(record.rows)),
                "flat_data_length": record.width * record.height,
                "flat_data_sha256": _sha256("".join(record.rows)),
            }
            bank_prototypes.append(entry)
            rest_prototypes.append(dict(entry))
        banks.append(
            {
                "class": class_name,
                "kind": kind,
                "begin": begin,
                "count": len(items),
                "proposal_id": next(item.id for item in items if item.proposal),
                "prototypes": bank_prototypes,
            }
        )
        begin += len(items)
    rest_proposal_ids = [record.id for record in rest_records if record.proposal]
    rest_verifier_ids = [record.id for record in rest_records if not record.proposal]

    return {
        "schema": "aiaomr/blsme-product-templates@1",
        "variant": variant,
        "generator": {
            "script": "tools/font_template_export.py",
            "head_canonical_tight_px": HEAD_CANONICAL_PX,
            "head_border_px": HEAD_PAD_PX,
            "rest_base_deg": REST_BASE_DEG,
            "rest_ink_threshold": REST_INK_THRESHOLD,
            "rest_alpha_bbox_min": REST_ALPHA_MIN,
        },
        "source": {
            "schema": source_manifest["schema"],
            "manifest": source_manifest_path.as_posix(),
            "manifest_sha256": source_manifest_sha,
            "fonts": source_manifest["fonts"],
            "render_px": source_manifest["render_px"],
            "px_per_deg": px_per_deg,
            "canonical_px": source_manifest["canonical_px"],
            "inner_px": source_manifest["inner_px"],
        },
        "selection": {
            "head": {
                "count": len(head_records),
                "proposal_count": len(head_proposal_ids),
                "proposal_ids": head_proposal_ids,
                "verifier_only_ids": head_verifier_ids,
                "bank_order": [record.id for record in head_records],
                "rule": "even index per class (0) is the proposal; both prototypes are verifier templates",
            },
            "rest": {
                "count": len(rest_records),
                "proposal_count": len(rest_proposal_ids),
                "proposal_ids": rest_proposal_ids,
                "verifier_only_ids": rest_verifier_ids,
                "bank_order": [record.id for record in rest_records],
                "proposal_first_per_kind": True,
                "alternatives": REST_PROPOSAL_ALTERNATIVES,
                "proposal_evidence": REST_PROPOSAL_EVIDENCE,
                "rule": (
                    "proposal is first in each kind slice: Q=mean_0, E=mean_0 (alt mean_2), "
                    "16th=mean_0 (B; alt mean_1 LME), 32nd=mean_0 (BLE); 16th mean_0 "
                    "chosen from rest-design task-14 measurements"
                ),
            },
        },
        "head": {
            "encoding": (
                "common::GlyphTemplate kSoftNibble (4-bit, 1 hex/px, 0=paper f=ink); "
                + (
                    "compact layout: one adjacent hex string literal per glyph"
                    if compact
                    else "readable layout: one string literal per bitmap row"
                )
            ),
            "render_recipe": (
                "strip 1 px border; resize inner to (lround(width_deg*deg), "
                "lround(height_deg*deg)); add 1 px zero border"
            ),
            "frame": _class_frame_manifest(head_records),
            "prototypes": head_prototypes,
        },
        "rest": {
            "encoding": (
                "flat ASCII row-major string data '#'=ink '.'=paper, strlen=width*height; "
                "compact layout RestPrototypeRecord{id,kind,proposal,width,height,data}"
                if compact
                else "ASCII rows '#'=ink '.'=paper; readable layout row string literals"
            ),
            "render_recipe": "max(3, lround(width*deg/17)) x max(3, lround(height*deg/17))",
            "ink_threshold": REST_INK_THRESHOLD,
            "banks": banks,
            "prototypes": rest_prototypes,
        },
        "files": files,
    }


def _file_info(text: str) -> dict:
    return {
        "bytes": len(text.encode("utf-8")),
        "lines": len(text.splitlines()),
        "sha256": _sha256(text),
    }


def _render_variant(
    variant: str,
    source_manifest: dict,
    source_manifest_text: str,
    manifest_path: Path,
    head_records: list[HeadRecord],
    rest_records: list[RestRecord],
) -> tuple[dict[str, dict], str, dict[str, str]]:
    if variant == "compact":
        head_name = "head_prototype_data.inc"
        head_text = render_compact_head_inc(head_records)
        rest_text = render_compact_rest_inc(rest_records)
    else:
        head_name = "head_template_data.inc"
        head_text = render_head_inc(head_records)
        rest_text = render_rest_inc(rest_records)
    rest_name = "rest_template_data.inc"
    files = {head_name: _file_info(head_text), rest_name: _file_info(rest_text)}
    export_manifest = build_manifest(
        source_manifest,
        _sha256(source_manifest_text),
        manifest_path,
        head_records,
        rest_records,
        files,
        variant=variant,
    )
    manifest_text = json.dumps(export_manifest, indent=2, ensure_ascii=False) + "\n"
    outputs = {head_name: head_text, rest_name: rest_text, "export_manifest.json": manifest_text}
    return files, manifest_text, outputs


def _run_head_rest_export(args: argparse.Namespace) -> None:
    templates_dir = args.templates_dir or Path("build/tmp/font_study/templates")
    manifest_path = templates_dir / "manifest.json"
    source_manifest_text = manifest_path.read_text(encoding="utf-8")
    source_manifest = json.loads(source_manifest_text)
    head_records = build_head(source_manifest, templates_dir)
    rest_records = build_rest(source_manifest, templates_dir)

    if args.out is not None:
        targets = [("compact" if args.compact else "official", args.out)]
    elif args.compact:
        targets = [("compact", templates_dir / "export_compact")]
    else:
        targets = [
            ("official", templates_dir / "export"),
            ("compact", templates_dir / "export_compact"),
        ]
    rendered = []
    for variant, out_dir in targets:
        files, manifest_text, outputs = _render_variant(
            variant,
            source_manifest,
            source_manifest_text,
            manifest_path,
            head_records,
            rest_records,
        )
        rendered.append((variant, out_dir, files, manifest_text, outputs))

    if args.check:
        mismatches = []
        for variant, out_dir, _, _, outputs in rendered:
            for name, text in outputs.items():
                target = out_dir / name
                if not target.is_file():
                    mismatches.append(f"{target.as_posix()}: missing")
                elif target.read_text(encoding="utf-8") != text:
                    mismatches.append(f"{target.as_posix()}: differs")
        if mismatches:
            raise SystemExit("export check failed: " + "; ".join(mismatches))
        for _, out_dir, _, _, _ in rendered:
            print(f"export check ok: {out_dir}")
        return

    for variant, out_dir, files, manifest_text, outputs in rendered:
        out_dir.mkdir(parents=True, exist_ok=True)
        for name, text in outputs.items():
            _write_lf(out_dir / name, text)
        print(f"wrote {out_dir} ({variant})")
        for name, info in files.items():
            print(f"  {name}: {info['bytes']} bytes, {info['lines']} lines")
        print(f"  export_manifest.json: {len(manifest_text.encode('utf-8'))} bytes")
    print()
    print("\nhead proposals:", ", ".join(record.id for record in head_records if record.proposal))
    for record in head_records:
        print(
            f"  {record.id:8s} label={record.label} proposal={record.proposal!s:5s} "
            f"canvas={record.canvas_width:2d}x{record.canvas_height:2d} "
            f"size={record.width_deg:.3f}x{record.height_deg:.3f}deg "
            f"image@17={_lround(record.width_deg * REST_BASE_DEG) + 2}x"
            f"{_lround(record.height_deg * REST_BASE_DEG) + 2} "
            f"fit={record.fit_frame_width_deg:.3f}x{record.fit_frame_height_deg:.3f}"
            f"@{record.fit_frame_angle_deg:.1f} "
            f"class_overflow@17={record.class_frame_overflow_px_at_17:.2f}px"
        )
    print("\nrest proposals:", ", ".join(record.id for record in rest_records if record.proposal))
    for class_name, kind, _, _ in REST_KINDS:
        items = [record for record in rest_records if record.kind == kind]
        for record in items:
            print(
                f"  {record.id:24s} propose={record.proposal!s:5s} "
                f"base={record.width:2d}x{record.height:2d} ink={record.ink_fraction:.3f}"
            )


def _run_clef_acc_export(args: argparse.Namespace) -> None:
    templates_dir = args.templates_dir or Path("build/tmp/font_study/clef_acc_templates")
    manifest_path = templates_dir / "manifest.json"
    source_manifest_text = manifest_path.read_text(encoding="utf-8")
    source_manifest = json.loads(source_manifest_text)
    records = build_clef_acc(source_manifest, templates_dir)
    inc_text = render_clef_acc_inc(records)
    files = {"clef_acc_template_data.inc": _file_info(inc_text)}
    export_manifest = build_clef_acc_export_manifest(
        source_manifest,
        _sha256(source_manifest_text),
        manifest_path,
        records,
        files,
    )
    manifest_text = json.dumps(export_manifest, indent=2, ensure_ascii=False) + "\n"
    outputs = {"clef_acc_template_data.inc": inc_text, "export_manifest.json": manifest_text}
    out_dir = args.out or (templates_dir / "export")
    install_inc = args.install_inc or Path(
        "include/aiaomr/common/glyph_templates/clef_acc_template_data.inc"
    )

    if args.check:
        mismatches = []
        for name, text in outputs.items():
            target = out_dir / name
            if not target.is_file():
                mismatches.append(f"{target.as_posix()}: missing")
            elif target.read_text(encoding="utf-8") != text:
                mismatches.append(f"{target.as_posix()}: differs")
        if not install_inc.is_file():
            mismatches.append(f"{install_inc.as_posix()}: missing")
        elif install_inc.read_text(encoding="utf-8") != inc_text:
            mismatches.append(f"{install_inc.as_posix()}: differs")
        if mismatches:
            raise SystemExit("export check failed: " + "; ".join(mismatches))
        print(f"export check ok: {out_dir}")
        print(f"export check ok: {install_inc}")
        return

    out_dir.mkdir(parents=True, exist_ok=True)
    for name, text in outputs.items():
        _write_lf(out_dir / name, text)
    _write_lf(install_inc, inc_text)
    print(f"wrote {out_dir}")
    for name, info in files.items():
        print(f"  {name}: {info['bytes']} bytes, {info['lines']} lines")
    print(f"  export_manifest.json: {len(manifest_text.encode('utf-8'))} bytes")
    print(f"installed {install_inc}")
    print("proposals:", ", ".join(record.id for record in records if record.proposal))
    for record in records:
        print(
            f"  {record.id:14s} kind={record.kind} proposal={record.proposal!s:5s} "
            f"tight={record.tight_width_px:3d}x{record.tight_height_px:3d} "
            f"size={record.width_deg:.3f}x{record.height_deg:.3f}deg "
            f"image@17={record.image_width_px_at_17}x{record.image_height_px_at_17} "
            f"sources={''.join(record.sources)}"
        )


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--suite",
        choices=("head-rest", "clef-acc"),
        default="head-rest",
        help="BLSME suite to export (default: original head/rest templates)",
    )
    parser.add_argument(
        "--templates-dir",
        type=Path,
        default=None,
        help=(
            "directory with the generator manifest.json and mean prototype PNGs "
            "(default: build/tmp/font_study/templates for head-rest, "
            "build/tmp/font_study/clef_acc_templates for clef-acc)"
        ),
    )
    parser.add_argument(
        "--out",
        type=Path,
        default=None,
        help="output directory for one variant (default: write both export/ and export_compact/)",
    )
    parser.add_argument(
        "--compact",
        action="store_true",
        help="write the compact layout only (head_prototype_data.inc + flat rest data)",
    )
    parser.add_argument(
        "--check",
        action="store_true",
        help="verify existing export files match current inputs; do not write",
    )
    parser.add_argument(
        "--install-inc",
        type=Path,
        default=None,
        help=(
            "clef-acc only: committed header path (default "
            "include/aiaomr/common/glyph_templates/clef_acc_template_data.inc)"
        ),
    )
    args = parser.parse_args()
    if args.suite == "head-rest":
        _run_head_rest_export(args)
        return
    _run_clef_acc_export(args)


if __name__ == "__main__":
    main()
