"""`tools/review/check_glyphs.py` 的纯函数测试（合成字形，不依赖 out/ 产物）。"""

from __future__ import annotations

import importlib.util
from pathlib import Path

import cv2
import numpy as np

from aiaomr.score.locate.tab.glyphs import normalize
from aiaomr.score.tab.read import GlyphSample

SCRIPT = Path(__file__).resolve().parents[2] / "tools" / "review" / "check_glyphs.py"


def _tool():
    spec = importlib.util.spec_from_file_location("check_glyphs_tool", SCRIPT)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def _mask(char: str, variant: int = 0) -> np.ndarray:
    image = np.full((60, 60), 255, dtype=np.uint8)
    scale = 0.8 + 0.03 * variant
    cv2.putText(image, char, (12, 45), cv2.FONT_HERSHEY_SIMPLEX, scale, 0, 2, cv2.LINE_AA)
    ink = image < 128
    ys, xs = np.nonzero(ink)
    glyph = ink[ys.min() : ys.max() + 1, xs.min() : xs.max() + 1].astype(np.uint8)
    return normalize(glyph)


def _samples() -> list[GlyphSample]:
    samples = []
    for char in "3567X":
        for variant in range(4):
            samples.append(
                GlyphSample(mask=_mask(char, variant), label=char,
                            origin=f"{char}#{variant}", measure=variant + 1)
            )
    return samples


def test_loo_classifies_synthetic_glyphs() -> None:
    tool = _tool()

    metrics = tool.loo(_samples(), strict=True)

    assert metrics["accuracy"] == 1.0
    assert metrics["confusion"] == {}
    assert metrics["classes"] == {"3": 4, "5": 4, "6": 4, "7": 4, "X": 4}


def test_loo_raw_reports_no_abstain() -> None:
    tool = _tool()

    metrics = tool.loo(_samples(), strict=False)

    assert metrics["abstain"] == 0
    assert metrics["accuracy"] == 1.0


def test_low_confidence_is_capped_and_sorted() -> None:
    tool = _tool()

    metrics = tool.loo(_samples(), strict=True)

    scores = [item["score"] for item in metrics["low_confidence"]]
    assert len(metrics["low_confidence"]) <= 20
    assert scores == sorted(scores)


def test_contact_sheet_writes_png(tmp_path: Path) -> None:
    tool = _tool()

    target = tmp_path / "samples.png"
    tool.write_contact_sheet(_samples(), target)

    assert target.exists() and target.stat().st_size > 0
