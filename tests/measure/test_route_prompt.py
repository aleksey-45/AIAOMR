"""路由 prompt 与 L2 路由调用点（规格 §4.2、计划 T5）：稳定前缀、权威闭集、严格 json、缓存、重试。

本文件覆盖两件事：
1. `measure/prompts/route.md` 的 prompt 契约（稳定前缀 + 变量后缀、json 示例、禁止真值/IR）；
2. `measure/route.py` 的 L2 行为（严格 `json.loads`、`allowed_ops` 闭集、重试 ≤1、
   按输入 SHA+routeVersion 缓存、失败抛带错误码的 `RouteError`）。
"""

from __future__ import annotations

import json
from pathlib import Path

import pytest

from aiaomr.kernel.errors import ErrorCode
from aiaomr.measure.route import (
    RouteError,
    RouteSchemaError,
    build_suffix,
    load_prompt,
    parse_route,
    route,
)
from aiaomr.score.route import OperationRegistry
from tests.fixtures.text_call import (
    RecordingProvider,
)

#: 权威 opId 闭集（单一来源：T1 的 OperationRegistry）。
ALLOWED = tuple(spec.op_id for spec in OperationRegistry.all())
DEFAULT_OPS = ("read.rhythm_geometry", "read.tab_geometry")

PROFILE = {
    "inputClass": 3,
    "pages": [{
        "page": 1,
        "megapixels": 34.794,
        "skewDeg": 2.6,
        "colorRatio": 0.0208,
        "blur": 1713.44,
        "noise": 0.0001,
        "staffLineConfidence": 0.9962,
        "tabLineConfidence": 0.9502,
    }],
}


def _payload(pages: list[dict] | None = None) -> dict:
    return {
        "inputClass": 3,
        "pages": pages if pages is not None else [{
            "page": 1,
            "ops": list(DEFAULT_OPS),
            "params": {},
            "confidence": 0.93,
            "reasons": ["profile clean"],
        }],
    }


def _out(tmp_path: Path) -> Path:
    return tmp_path / "out"


def _sha(char: str = "a") -> str:
    return char * 64


def _call(provider, tmp_path: Path, *, force: bool = False, sha: str = "a"):
    return route(PROFILE, provider, _out(tmp_path), _sha(sha), allowed_ops=ALLOWED,
                 input_class=3, force=force)


# --- prompt 契约（通用前缀/禁令/版本注入由 test_prompts.py 的 LOADERS 覆盖） ---

def test_route_prompt_forbids_ir_and_files_and_requires_conservative_default() -> None:
    text = load_prompt()
    assert "IR" in text
    assert "写文件" in text
    assert "默认" in text
    assert "opId" in text


def test_route_suffix_is_deterministic_and_order_insensitive() -> None:
    reordered = {"pages": PROFILE["pages"], "inputClass": PROFILE["inputClass"]}
    first = build_suffix(PROFILE, input_class=3, allowed_ops=ALLOWED)
    second = build_suffix(reordered, input_class=3, allowed_ops=ALLOWED)
    assert first == second
    assert "34.794" in first
    assert "class-3" in first
    assert "read.model_review" in first


# --- 严格解析 ---------------------------------------------------------------

def test_parse_route_rejects_bad_confidence_and_duplicate_pages() -> None:
    bad_confidence = _payload([{
        "page": 1, "ops": list(DEFAULT_OPS), "params": {}, "confidence": 1.7, "reasons": [],
    }])
    with pytest.raises(RouteSchemaError):
        parse_route(json.dumps(bad_confidence))
    duplicate = _payload([
        {"page": 1, "ops": list(DEFAULT_OPS), "params": {}, "confidence": 0.9, "reasons": []},
        {"page": 1, "ops": ["read.model_review"], "params": {}, "confidence": 0.8, "reasons": []},
    ])
    with pytest.raises(RouteSchemaError):
        parse_route(json.dumps(duplicate))


# --- L2 调用点：缓存 / 重试 / 失败语义（共享断言见 tests/fixtures/text_call.py） ---


def test_route_call_parses_and_writes_cache(tmp_path: Path) -> None:
    provider = RecordingProvider([json.dumps(_payload())])

    outcome = _call(provider, tmp_path)

    assert outcome.cached is False
    assert outcome.attempts == 1
    assert tuple(outcome.decision.pages[0].ops) == DEFAULT_OPS
    cache = _out(tmp_path) / "route" / _sha() / "route-2.json"
    assert cache.is_file()
    saved = json.loads(cache.read_text(encoding="utf-8"))
    assert saved["inputSha256"] == _sha()
    assert saved["routeVersion"] == "route-2"
    request = provider.requests[0]
    assert request.call_id == "route"
    assert request.images == ()
    assert request.prompt_prefix == load_prompt()
    assert request.prompt_version == "route-2"


def test_route_call_rejects_unknown_op_ids(tmp_path: Path) -> None:
    bad = json.dumps(_payload([{
        "page": 1, "ops": [*DEFAULT_OPS, "read.no_such_operation"], "params": {},
        "confidence": 0.5, "reasons": [],
    }]))
    provider = RecordingProvider([bad, bad])

    with pytest.raises(RouteError) as excinfo:
        _call(provider, tmp_path)

    assert excinfo.value.code is ErrorCode.E_VLM_SCHEMA
    assert "read.no_such_operation" in str(excinfo.value)
    assert provider.calls == 2


def test_route_call_raises_structured_error_after_retry(tmp_path: Path) -> None:
    provider = RecordingProvider(["oops", "still oops"])

    with pytest.raises(RouteError) as excinfo:
        _call(provider, tmp_path)

    assert excinfo.value.code is ErrorCode.E_VLM_SCHEMA
    assert excinfo.value.attempts == 2
    assert provider.calls == 2
    assert not (_out(tmp_path) / "route" / _sha() / "route-2.json").exists()


