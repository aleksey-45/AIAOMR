"""kernel 共享数据结构的测试。

依据：规格 §3.2（中间结构）、§3.3（错误码）、§2.0 LAY 规则。
contracts.py 与 errors.py 只放数据：不许有 IO，不许有业务判断。
"""

import pytest
from pydantic import ValidationError

from aiaomr.kernel.contracts import (
    Crop,
)
from aiaomr.kernel.errors import (
    ERROR_EXIT_CODE,
    ERROR_SEVERITY,
    ErrorCode,
    ErrorSeverity,
)

SPEC_ERROR_CODES = {
    "E_INPUT_UNREADABLE",
    "E_NO_SYSTEM",
    "E_TAB_STAFF_MISSING",
    "E_SKELETON_UNREAD",
    "E_VLM_HTTP",
    "E_VLM_EMPTY",
    "E_VLM_SCHEMA",
    "E_BUDGET_EXCEEDED",
    "E_BUILD_VALIDATE",
    "E_BUILD_ROUNDTRIP",
    "E_AUDIT",
}


def crop_payload(**overrides):
    data = {
        "path": "out/song/crops/c0001.png",
        "box": [0, 0, 100, 100],
        "kind": "system",
        "px": 1_000_000,
        "deg": 12.0,
        "has_clef": True,
    }
    data.update(overrides)
    return data


def test_crop_has_clef_is_a_strict_bool():
    crop = Crop.model_validate(crop_payload(has_clef=False))
    assert crop.has_clef is False
    assert crop.model_dump()["has_clef"] is False
    # 真值字符串不能绕过 RD-04 的谱号区检查。
    with pytest.raises(ValidationError):
        Crop.model_validate(crop_payload(has_clef="yes"))


def test_error_codes_match_the_spec_table():
    assert {code.value for code in ErrorCode} == SPEC_ERROR_CODES


def test_error_severity_mapping_covers_every_code():
    assert set(ERROR_SEVERITY) == set(ErrorCode)
    assert ERROR_SEVERITY[ErrorCode.E_TAB_STAFF_MISSING] is ErrorSeverity.SYSTEM
    assert ERROR_SEVERITY[ErrorCode.E_VLM_EMPTY] is ErrorSeverity.SYSTEM
    assert ERROR_SEVERITY[ErrorCode.E_VLM_SCHEMA] is ErrorSeverity.SYSTEM
    assert ERROR_SEVERITY[ErrorCode.E_VLM_HTTP] is ErrorSeverity.GLOBAL
    assert ERROR_SEVERITY[ErrorCode.E_BUDGET_EXCEEDED] is ErrorSeverity.GLOBAL
    assert ERROR_SEVERITY[ErrorCode.E_NO_SYSTEM] is ErrorSeverity.STAGE


def test_only_stage_and_global_codes_carry_an_exit_code():
    assert ERROR_EXIT_CODE[ErrorCode.E_INPUT_UNREADABLE] == 1
    assert ERROR_EXIT_CODE[ErrorCode.E_NO_SYSTEM] == 1
    assert ERROR_EXIT_CODE[ErrorCode.E_SKELETON_UNREAD] == 1
    assert ERROR_EXIT_CODE[ErrorCode.E_VLM_HTTP] == 2
    assert ERROR_EXIT_CODE[ErrorCode.E_BUILD_VALIDATE] == 2
    assert ERROR_EXIT_CODE[ErrorCode.E_BUILD_ROUNDTRIP] == 2
    assert ERROR_EXIT_CODE[ErrorCode.E_AUDIT] == 2
    assert ERROR_EXIT_CODE[ErrorCode.E_BUDGET_EXCEEDED] == 3
    for system_level in (
        ErrorCode.E_TAB_STAFF_MISSING,
        ErrorCode.E_VLM_EMPTY,
        ErrorCode.E_VLM_SCHEMA,
    ):
        assert system_level not in ERROR_EXIT_CODE
