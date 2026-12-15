"""C5：阈值文件缺失/损坏/缺键不得静默回退默认值。"""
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


def _write(root: Path, text: str) -> Path:
    root.mkdir(parents=True, exist_ok=True)
    path = root / "thresholds.toml"
    path.write_text(text, encoding="utf-8")
    return path


def test_valid_thresholds_file_is_loaded_with_types(tmp_path: Path) -> None:
    _write(tmp_path, VALID_THRESHOLDS)
    measure = measure_mod.load_measure_thresholds(tmp_path)
    assert measure == {"tab_note_f1": 0.90, "fabrication": 1, "measure_coverage": 0.99}
    assert isinstance(measure["fabrication"], int)
    rest = rests_mod.load_rest_thresholds(tmp_path)
    assert rest["rest_glyph_f1"] == 0.90
    assert rest["rest_fabrication"] == 1
    assert rest["rest_abstain_rate"] == 0.10


def test_missing_thresholds_file_raises_not_silent_default(tmp_path: Path) -> None:
    with pytest.raises(ThresholdError, match="不可读"):
        measure_mod.load_measure_thresholds(tmp_path)
    with pytest.raises(ThresholdError, match="不可读"):
        rests_mod.load_rest_thresholds(tmp_path)


def test_bad_toml_raises(tmp_path: Path) -> None:
    _write(tmp_path, "[measure\ntab_note_f1 = 0.9\n")
    with pytest.raises(ThresholdError, match="TOML 解析失败"):
        measure_mod.load_measure_thresholds(tmp_path)
    with pytest.raises(ThresholdError, match="TOML 解析失败"):
        rests_mod.load_rest_thresholds(tmp_path)


def test_missing_section_or_key_raises(tmp_path: Path) -> None:
    _write(tmp_path, "[recognition]\nclass_accuracy = 1.0\n")
    with pytest.raises(ThresholdError, match=r"缺少 \[measure\] 段"):
        measure_mod.load_measure_thresholds(tmp_path)
    _write(tmp_path, "[measure]\ntab_note_f1 = 0.9\nfabrication = 0\n")
    with pytest.raises(ThresholdError, match="缺少键: measure_coverage"):
        measure_mod.load_measure_thresholds(tmp_path)
    with pytest.raises(ThresholdError, match="缺少键: rest_glyph_f1"):
        rests_mod.load_rest_thresholds(tmp_path)


def test_bad_threshold_value_type_raises(tmp_path: Path) -> None:
    bad = VALID_THRESHOLDS.replace("tab_note_f1 = 0.90", 'tab_note_f1 = "high"')
    _write(tmp_path, bad)
    with pytest.raises(ThresholdError, match=r"\[measure\]\.tab_note_f1 必须是数值"):
        measure_mod.load_measure_thresholds(tmp_path)
    bad_int = VALID_THRESHOLDS.replace("fabrication = 1", "fabrication = 0.5")
    _write(tmp_path, bad_int)
    with pytest.raises(ThresholdError, match=r"\[measure\]\.fabrication 必须是整数"):
        measure_mod.load_measure_thresholds(tmp_path)
