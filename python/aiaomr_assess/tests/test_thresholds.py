"""阈值文件缺失/损坏/缺键/坏类型必须 fail-loud，不能静默回退默认值。"""
from __future__ import annotations

from pathlib import Path

import pytest
from aiaomr_assess.measure import measure as measure_mod
from aiaomr_assess.measure.measure_common import ThresholdError
from aiaomr_assess.staff import rests as rests_mod

VALID_THRESHOLDS = """[measure]
tab_note_f1 = 0.90
fabrication = 1
measure_coverage = 0.99
rest_glyph_f1 = 0.90
rest_cell_exact = 0.85
rest_fabrication = 1
whole_half_confusion = 1
rest_tab_clear = 1
rest_coverage = 0.99
rest_abstain_rate = 0.10
"""


def _write(root: Path, text: str) -> None:
    (root / "thresholds.toml").write_text(text, encoding="utf-8")


def test_missing_or_bad_thresholds_file_raises(tmp_path: Path) -> None:
    with pytest.raises(ThresholdError, match="不可读"):
        measure_mod.load_measure_thresholds(tmp_path)
    with pytest.raises(ThresholdError, match="不可读"):
        rests_mod.load_rest_thresholds(tmp_path)

    _write(tmp_path, "[measure\ntab_note_f1 = 0.9\n")
    with pytest.raises(ThresholdError, match="TOML 解析失败"):
        measure_mod.load_measure_thresholds(tmp_path)
    with pytest.raises(ThresholdError, match="TOML 解析失败"):
        rests_mod.load_rest_thresholds(tmp_path)


def test_missing_or_mistyped_threshold_key_raises(tmp_path: Path) -> None:
    _write(tmp_path, "[measure]\ntab_note_f1 = 0.9\nfabrication = 0\n")
    with pytest.raises(ThresholdError, match="缺少键: measure_coverage"):
        measure_mod.load_measure_thresholds(tmp_path)
    with pytest.raises(ThresholdError, match="缺少键: rest_glyph_f1"):
        rests_mod.load_rest_thresholds(tmp_path)

    _write(tmp_path, VALID_THRESHOLDS.replace("tab_note_f1 = 0.90", 'tab_note_f1 = "high"'))
    with pytest.raises(ThresholdError, match=r"\[measure\]\.tab_note_f1 必须是数值"):
        measure_mod.load_measure_thresholds(tmp_path)
    _write(tmp_path, VALID_THRESHOLDS.replace("fabrication = 1", "fabrication = 0.5"))
    with pytest.raises(ThresholdError, match=r"\[measure\]\.fabrication 必须是整数"):
        measure_mod.load_measure_thresholds(tmp_path)
