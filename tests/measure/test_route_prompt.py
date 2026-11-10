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
from aiaomr.measure import prompt_registry
from aiaomr.measure.route import (
    RouteDecision,
    RouteError,
    RouteSchemaError,
    build_suffix,
    load_prompt,
    parse_route,
    route,
    unknown_ops,
)
from aiaomr.providers.base import ProviderError, VisionResponse
from aiaomr.score.route import OperationRegistry

PROMPT_DIR = Path(__file__).resolve().parents[2] / "src" / "aiaomr" / "measure" / "prompts"
FORBIDDEN = ("真值", "truth", "accuracy", "评测")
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


class RecordingProvider:
    """按顺序返回预设内容；`error` 非空时每次调用都抛 provider 错误。"""

    def __init__(self, contents: list[str] | None = None, error: ProviderError | None = None):
        self.contents = list(contents or [])
        self.error = error
        self.calls = 0
        self.requests: list = []

    def read(self, request):
        self.calls += 1
        self.requests.append(request)
        if self.error is not None:
            raise self.error
        index = min(self.calls - 1, len(self.contents) - 1) if self.contents else 0
        content = self.contents[index] if self.contents else ""
        return VisionResponse(
            content=content,
            usage={"prompt_tokens": 11, "completion_tokens": 7, "prompt_cache_miss_tokens": 11},
            duration_ms=1,
        )


def _out(tmp_path: Path) -> Path:
    return tmp_path / "out"


def _sha(char: str = "a") -> str:
    return char * 64


def _call(provider, tmp_path: Path, *, force: bool = False, sha: str = "a"):
    return route(PROFILE, provider, _out(tmp_path), _sha(sha), allowed_ops=ALLOWED,
                 input_class=3, force=force)


# --- prompt 契约 -----------------------------------------------------------

def test_route_prompt_file_is_registered() -> None:
    assert (PROMPT_DIR / "route.md").is_file()
    assert prompt_registry.version_for("route") == "route-2"


def test_route_prompt_prefix_is_byte_stable_and_versioned() -> None:
    first, second = load_prompt(), load_prompt()
    assert first == second
    assert "{{" not in first
    assert prompt_registry.PROMPT_VERSIONS["route"] in first


def test_route_prompt_has_json_literal_example_and_no_truth() -> None:
    text = load_prompt()
    assert "json" in text
    assert '{"' in text
    lowered = text.lower()
    for token in FORBIDDEN:
        assert token not in lowered, f"route prompt 含 {token}"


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


def test_route_suffix_changes_with_profile_or_allowed_ops() -> None:
    degraded = json.loads(json.dumps(PROFILE))
    degraded["pages"][0]["skewDeg"] = 8.0
    base = build_suffix(PROFILE, input_class=3, allowed_ops=ALLOWED)
    assert base != build_suffix(degraded, input_class=3, allowed_ops=ALLOWED)
    assert base != build_suffix(PROFILE, input_class=3, allowed_ops=DEFAULT_OPS)


# --- 严格解析 ---------------------------------------------------------------

def test_parse_route_accepts_unique_pages_schema() -> None:
    decision = parse_route(json.dumps(_payload()))
    assert isinstance(decision, RouteDecision)
    assert decision.inputClass == 3
    assert tuple(decision.pages[0].ops) == DEFAULT_OPS
    assert decision.pages[0].confidence == pytest.approx(0.93)


def test_parse_route_rejects_empty_json_and_unknown_fields() -> None:
    with pytest.raises(RouteSchemaError):
        parse_route("")
    with pytest.raises(RouteSchemaError):
        parse_route(json.dumps({"inputClass": 3, "pages": [], "extra": 1}))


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


def test_parse_route_rejects_ops_with_bad_shape() -> None:
    bad_ops = _payload([{
        "page": 1, "ops": ["Read Geometry"], "params": {}, "confidence": 0.9, "reasons": [],
    }])
    with pytest.raises(RouteSchemaError):
        parse_route(json.dumps(bad_ops))


def test_registry_is_single_source_of_allowed_ops() -> None:
    prefixes = {op.split(".", 1)[0] for op in ALLOWED}
    assert prefixes == {"normalize", "locate", "read", "reject"}
    assert len(ALLOWED) == 11


def test_unknown_ops_reports_ids_outside_closed_set() -> None:
    decision = parse_route(json.dumps(_payload([{
        "page": 1, "ops": [*DEFAULT_OPS, "weird.op"], "params": {},
        "confidence": 0.5, "reasons": [],
    }])))
    assert unknown_ops(decision, ALLOWED) == ["weird.op"]
    assert unknown_ops(decision, allowed=DEFAULT_OPS) == ["weird.op"]


# --- L2 调用点：缓存 / 重试 / 失败语义 ---------------------------------------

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
    assert saved["decision"]["inputClass"] == 3
    request = provider.requests[0]
    assert request.call_id == "route"
    assert request.images == ()
    assert request.prompt_prefix == load_prompt()
    assert request.prompt_version == "route-2"
    assert request.max_tokens > 0
    assert "read.model_review" in request.prompt_suffix


def test_route_call_reuses_cache_without_provider_call(tmp_path: Path) -> None:
    first = RecordingProvider([json.dumps(_payload())])
    _call(first, tmp_path)
    second = RecordingProvider(error=ProviderError(ErrorCode.E_VLM_HTTP, "不应被调用"))

    outcome = _call(second, tmp_path)

    assert outcome.cached is True
    assert outcome.attempts == 0
    assert second.calls == 0


def test_route_call_force_bypasses_cache(tmp_path: Path) -> None:
    _call(RecordingProvider([json.dumps(_payload())]), tmp_path)
    second = RecordingProvider([json.dumps(_payload())])

    outcome = _call(second, tmp_path, force=True)

    assert outcome.cached is False
    assert second.calls == 1


def test_route_call_differs_by_input_sha(tmp_path: Path) -> None:
    provider = RecordingProvider([json.dumps(_payload())])
    _call(provider, tmp_path, sha="a")
    _call(provider, tmp_path, sha="b")
    assert provider.calls == 2
    assert (_out(tmp_path) / "route" / _sha("a") / "route-2.json").is_file()
    assert (_out(tmp_path) / "route" / _sha("b") / "route-2.json").is_file()


def test_route_call_ignores_corrupt_cache(tmp_path: Path) -> None:
    _call(RecordingProvider([json.dumps(_payload())]), tmp_path)
    cache = _out(tmp_path) / "route" / _sha() / "route-2.json"
    cache.write_text("not json", encoding="utf-8")
    again = RecordingProvider([json.dumps(_payload())])

    outcome = _call(again, tmp_path)

    assert outcome.cached is False
    assert again.calls == 1
    assert json.loads(cache.read_text(encoding="utf-8"))["routeVersion"] == "route-2"


def test_route_call_retries_once_with_truncated_error(tmp_path: Path) -> None:
    provider = RecordingProvider(["不是 json 的一大段话" * 200, json.dumps(_payload())])

    outcome = _call(provider, tmp_path)

    assert outcome.attempts == 2
    assert provider.calls == 2
    base = build_suffix(PROFILE, input_class=3, allowed_ops=ALLOWED)
    retry_suffix = provider.requests[1].prompt_suffix
    assert retry_suffix.startswith(base)
    assert "校验" in retry_suffix
    assert len(retry_suffix) - len(base) <= 560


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


def test_route_call_requires_non_empty_allowed_ops(tmp_path: Path) -> None:
    with pytest.raises(ValueError):
        route(PROFILE, RecordingProvider([]), _out(tmp_path), _sha(), allowed_ops=())


def test_route_call_raises_structured_error_after_retry(tmp_path: Path) -> None:
    provider = RecordingProvider(["oops", "still oops"])

    with pytest.raises(RouteError) as excinfo:
        _call(provider, tmp_path)

    assert excinfo.value.code is ErrorCode.E_VLM_SCHEMA
    assert excinfo.value.attempts == 2
    assert provider.calls == 2
    assert not (_out(tmp_path) / "route" / _sha() / "route-2.json").exists()


def test_route_call_maps_empty_response_to_vlm_empty(tmp_path: Path) -> None:
    provider = RecordingProvider(["", "  "])

    with pytest.raises(RouteError) as excinfo:
        _call(provider, tmp_path)

    assert excinfo.value.code is ErrorCode.E_VLM_EMPTY


def test_route_call_propagates_provider_error_code(tmp_path: Path) -> None:
    provider = RecordingProvider(error=ProviderError(ErrorCode.E_VLM_HTTP, "网络失败"))

    with pytest.raises(RouteError) as excinfo:
        _call(provider, tmp_path)

    assert excinfo.value.code is ErrorCode.E_VLM_HTTP
    assert excinfo.value.attempts == 1
    assert provider.calls == 1


def test_route_cache_envelope_is_byte_stable(tmp_path: Path) -> None:
    """缓存文件（键顺序、缩进、中文原样）逐字节锁死：text_call 抽出后不得漂移。"""
    _call(RecordingProvider([json.dumps(_payload())]), tmp_path)
    cache = _out(tmp_path) / "route" / _sha() / "route-2.json"
    expected = json.dumps({
        "version": 1,
        "inputSha256": _sha(),
        "routeVersion": "route-2",
        "decision": _payload(),
        "attempts": 1,
        "usage": [{"prompt_tokens": 11, "completion_tokens": 7,
                   "prompt_cache_miss_tokens": 11}],
    }, ensure_ascii=False, indent=1)

    assert cache.read_text(encoding="utf-8") == expected
