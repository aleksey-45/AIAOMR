"""`locate/staff/beams.py`：横梁段/层候选（规格 §2.1 R-16、§2.11 SP-10）。

合成图：五条 1 px 谱线 + 若干 2 px 宽竖符干 + 7 px 厚横梁（本页梁厚/符干厚 ≈3.5 倍）。
重点测三件事：一条长梁只算一次入射、叠层按层分开、只接一根符干的短段是 beam hook。
"""

from __future__ import annotations

import json
from pathlib import Path

import numpy as np
import pytest

from aiaomr.score.locate.staff import beams as beams_module
from aiaomr.score.locate.staff.beams import find_beams, incident_counts

DEG = 12.0
LINES = [100.0, 112.0, 124.0, 136.0, 148.0]
BOXES = ((80.0, 220.0), (220.0, 360.0), (360.0, 500.0))
BEAM_THICKNESS = 7
STEM_TOP = 60
STEM_BOTTOM = 160


BEAM_FIXTURES = Path(__file__).resolve().parents[3] / "fixtures" / "staff" / "beams"
BEAM_MANIFEST = BEAM_FIXTURES / "manifest.json"


def _beam_fixtures() -> list[dict]:
    return json.loads(BEAM_MANIFEST.read_text(encoding="utf-8"))["manifest"]


def _load_beam_fixture(fixture: dict):
    from PIL import Image

    from aiaomr.kernel.contracts import MeasureBox, System
    from aiaomr.score.locate.staff.stems import Stem

    arr = np.asarray(Image.open(BEAM_FIXTURES / fixture["file"]).convert("L"), dtype=np.float32)
    width = float(arr.shape[1])
    system = System(
        id=1, page=0, y0=fixture["staffLines"][0], y1=fixture["staffLines"][-1],
        staffLines=list(fixture["staffLines"]), tabY0=0.0, tabY1=0.0, tabLines=[],
        measures=[MeasureBox(index=1, printed=None, x0=0.0, x1=width, width=width)],
        headerX0=0.0, headerX1=0.0,
    )
    stems = [
        Stem(x=sample["x"], top=sample["top"], bottom=sample["bottom"],
             thickness=sample["thickness"], direction=sample["direction"], head_index=None)
        for sample in fixture["stems"]
    ]
    return arr, system, stems


@pytest.mark.parametrize("fixture", _beam_fixtures(), ids=lambda fixture: fixture["name"])
def test_real_gallery_beam_systems_count_layers(fixture: dict) -> None:
    """gallery 真图裁片：每根带梁符干的入射层数与 task-13 交付时一致（标定/留出分组）。

    这批裁片锁的是"长段+子段同层重复不多算"（over 例）与回归面；个别已知少算样本也在
    `wrong` 里记录，防止修复过程中悄悄变差或数量漂移。
    """
    arr, system, stems = _load_beam_fixture(fixture)
    beams = find_beams(arr, system, fixture["deg"], stems)
    counts = incident_counts(stems, beams)
    wrong = [
        (sample["x"], sample["expected"], got)
        for sample, got in zip(fixture["stems"], counts)
        if sample["expected"] is not None and sample["expected"] != got
    ]
    assert wrong == [tuple(item) for item in fixture["after"]["wrong"]], wrong


@pytest.mark.parametrize(
    ("name", "value"),
    [
        ("_BEAM_GAP_DEG", (0.8, 12.0)),
        ("_BEAM_ROW_GAP_DEG", 0.12),
        ("_BEAM_THICKNESS_RATIO", (2.0, 4.5)),
        ("_BEAM_EXPECTED_THICKNESS_RATIO", 3.5),
        ("_BEAM_ATTACH_TOL_DEG", 0.30),
        ("_BEAM_BAND_DEG", 2.0),
        ("_BEAM_MAX_LAYERS", 3),
        ("_BEAM_STEM_ERASE_DEG", 0.12),
        ("_BEAM_SMOOTH_KERNEL_PX", 3),
        ("_BEAM_MERGE_GAP_DEG", 0.40),
        ("_BEAM_MERGE_OVERLAP", 0.50),
        ("_BEAM_SAME_LAYER_RATIO", 0.6),
        ("_BEAM_WHITE_SUPPORT", 0.30),
        ("_BEAM_MIN_ASPECT_RATIO", 2.0),
        ("_BEAM_EDGE_SLOPE_TOL", 0.30),
        ("_BEAM_SINGLE_SLOPE_MAX", 0.50),
    ],
)
def test_constants_are_locked_to_spec_5_2(name: str, value: object) -> None:
    """§5.2 登记的固定常量必须逐字锁住，改阈值先改规格。"""
    assert getattr(beams_module, name) == value


