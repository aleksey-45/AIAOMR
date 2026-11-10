"""纠错 prompt 与 L2 纠错调用点（T6）：稳定前缀、受限 schema、盲读输入、缓存、重试。

覆盖两件事：
1. `measure/prompts/correction.md` 的 prompt 契约（稳定前缀 + 变量后缀、json 示例、禁止真值）；
2. `measure/correction.py` 的 L2 行为（严格 `json.loads`、字段/取值闭集、重试 ≤1、
   `correction/<sha>/<version>.json` 缓存、失败抛带错误码与 usage 的 `CorrectionError`）。
"""

from __future__ import annotations

import json
from pathlib import Path

import pytest

from aiaomr.kernel.errors import ErrorCode
from aiaomr.measure import prompt_registry
from aiaomr.measure.correction import (
    CorrectionError,
    CorrectionSchemaError,
    build_suffix,
    load_prompt,
    parse_corrections,
    request_corrections,
)
from aiaomr.providers.base import ProviderError, VisionResponse

PROMPT_DIR = Path(__file__).resolve().parents[2] / "src" / "aiaomr" / "measure" / "prompts"
FORBIDDEN = ("真值", "truth", "accuracy", "评测")
FACTS = {
    "global": {"stringCount": 4, "tuning": [28, 33, 38, 43]},
    "measures": [{
        "measure": 12,
        "expectedTicks": 32,
        "beats": [{"beat": 1, "x": 500.0, "duration": "quarter", "dots": 0, "rest": False}],
        "tabBlocks": [{"block": 1, "string": 2, "tied": False, "fret": 9,
                       "label": "9", "score": 0.9, "margin": 0.1, "abstain": False}],
        "alarms": [{"rule": "A1", "claimed": 30, "expected": 32}],
    }],
}


def _payload(corrections: list[dict] | None = None) -> dict:
    return {"corrections": corrections if corrections is not None else [{
        "measure": 12, "beat": 1, "field": "duration", "value": "eighth",
        "reason": "机器节奏 evidence 为八分",
    }]}


class RecordingProvider:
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
        return VisionResponse(content=content,
                              usage={"prompt_tokens": 13, "completion_tokens": 6}, duration_ms=1)


def _out(tmp_path: Path) -> Path:
    return tmp_path / "out"


def _sha(char: str = "a") -> str:
    return char * 64


def _call(provider, tmp_path: Path, *, sha: str = "a", force: bool = False):
    return request_corrections(FACTS, provider, _out(tmp_path), _sha(sha), force=force)


# --- prompt 契约 -----------------------------------------------------------

def test_correction_prompt_file_is_registered() -> None:
    assert (PROMPT_DIR / "correction.md").is_file()
    assert prompt_registry.version_for("correction") == "correction-3"


def test_correction_prompt_prefix_is_byte_stable_and_versioned() -> None:
    first, second = load_prompt(), load_prompt()
    assert first == second
    assert "{{" not in first
    assert prompt_registry.PROMPT_VERSIONS["correction"] in first


def test_correction_prompt_has_json_literal_example_and_no_truth() -> None:
    text = load_prompt()
    assert "json" in text
    assert '{"' in text
    lowered = text.lower()
    for token in FORBIDDEN:
        assert token not in lowered, f"correction prompt 含 {token}"


def test_correction_prompt_forbids_note_tables_ir_and_files() -> None:
    text = load_prompt()
    assert "corrections" in text
    assert "音符表" in text
    assert "IR" in text
    assert "写文件" in text


def test_correction_prompt_lists_restricted_fields() -> None:
    text = load_prompt()
    for field in ("duration", "dots", "rest", "string", "fret", "tieFromPrevious", "mute"):
        assert field in text
    assert "不得" in text and "第一次" in text


def test_build_suffix_is_deterministic_and_contains_machine_facts() -> None:
    reordered = {"measures": FACTS["measures"], "global": FACTS["global"]}
    first = build_suffix(FACTS)
    second = build_suffix(reordered)
    assert first == second
    assert "expectedTicks" in first
    assert "tabBlocks" in first
    assert "A1" in first


def test_build_suffix_carries_no_first_read_notes() -> None:
    suffix = build_suffix(FACTS)
    payload = json.loads(suffix[suffix.index("{"):suffix.rindex("}") + 1])
    assert "notes" not in json.dumps(payload, ensure_ascii=False)
    assert "pitchClaim" not in suffix


# --- 受限 schema ------------------------------------------------------------

def test_parse_corrections_accepts_restricted_schema() -> None:
    corrections = parse_corrections(json.dumps(_payload()))
    assert len(corrections) == 1
    assert corrections[0].field == "duration"
    assert corrections[0].value == "eighth"


def test_parse_corrections_accepts_empty_list() -> None:
    assert parse_corrections(json.dumps({"corrections": []})) == ()


def test_parse_corrections_rejects_unknown_field_and_extra_keys() -> None:
    with pytest.raises(CorrectionSchemaError):
        parse_corrections(json.dumps({"corrections": [{
            "measure": 1, "beat": 1, "field": "pitch", "value": 30, "reason": "",
        }]}))
    with pytest.raises(CorrectionSchemaError):
        parse_corrections(json.dumps({"corrections": [], "extra": 1}))


@pytest.mark.parametrize(
    ("field", "value"),
    [
        ("duration", "banana"),
        ("duration", 8),
        ("dots", 5),
        ("dots", "1"),
        ("rest", "yes"),
        ("string", 0),
        ("string", "1"),
        ("fret", -1),
        ("fret", "3"),
        ("tieFromPrevious", 1),
    ],
)
def test_parse_corrections_rejects_bad_values(field, value) -> None:
    payload = {"corrections": [{"measure": 1, "beat": 1, "field": field,
                                "value": value, "reason": ""}]}
    with pytest.raises(CorrectionSchemaError):
        parse_corrections(json.dumps(payload))


def test_parse_corrections_rejects_garbage_and_empty() -> None:
    with pytest.raises(CorrectionSchemaError):
        parse_corrections("")
    with pytest.raises(CorrectionSchemaError):
        parse_corrections("not json")


# --- L2 调用点：缓存 / 重试 / 失败语义 ---------------------------------------

def test_request_corrections_parses_and_writes_cache(tmp_path: Path) -> None:
    provider = RecordingProvider([json.dumps(_payload())])

    outcome = _call(provider, tmp_path)

    assert outcome.cached is False
    assert outcome.attempts == 1
    assert len(outcome.corrections) == 1
    cache = _out(tmp_path) / "correction" / _sha() / "correction-3.json"
    assert cache.is_file()
    saved = json.loads(cache.read_text(encoding="utf-8"))
    assert saved["inputSha256"] == _sha()
    assert saved["correctionVersion"] == "correction-3"
    assert saved["corrections"][0]["field"] == "duration"
    request = provider.requests[0]
    assert request.call_id == "correction"
    assert request.images == ()  # 文本整合请求：不送任何图片、不重读整段
    assert request.prompt_prefix == load_prompt()
    assert request.prompt_version == "correction-3"
    assert "expectedTicks" in request.prompt_suffix


def test_request_corrections_reuses_cache(tmp_path: Path) -> None:
    _call(RecordingProvider([json.dumps(_payload())]), tmp_path)
    second = RecordingProvider(error=ProviderError(ErrorCode.E_VLM_HTTP, "不应被调用"))

    outcome = _call(second, tmp_path)

    assert outcome.cached is True
    assert outcome.attempts == 0
    assert second.calls == 0


def test_request_corrections_force_bypasses_cache(tmp_path: Path) -> None:
    _call(RecordingProvider([json.dumps(_payload())]), tmp_path)
    second = RecordingProvider([json.dumps(_payload())])

    outcome = _call(second, tmp_path, force=True)

    assert outcome.cached is False
    assert second.calls == 1


def test_request_corrections_retries_once_with_truncated_error(tmp_path: Path) -> None:
    provider = RecordingProvider(["坏 json" * 300, json.dumps(_payload())])

    outcome = _call(provider, tmp_path)

    assert outcome.attempts == 2
    assert provider.calls == 2
    base = build_suffix(FACTS)
    retry_suffix = provider.requests[1].prompt_suffix
    assert retry_suffix.startswith(base)
    assert "校验" in retry_suffix
    assert len(retry_suffix) - len(base) <= 560


def test_request_corrections_raises_structured_error_after_retry(tmp_path: Path) -> None:
    provider = RecordingProvider(["oops", "still oops"])

    with pytest.raises(CorrectionError) as excinfo:
        _call(provider, tmp_path)

    assert excinfo.value.code is ErrorCode.E_VLM_SCHEMA
    assert excinfo.value.attempts == 2
    assert len(excinfo.value.usage) == 2
    assert not (_out(tmp_path) / "correction" / _sha() / "correction-3.json").exists()


def test_request_corrections_maps_empty_to_vlm_empty(tmp_path: Path) -> None:
    with pytest.raises(CorrectionError) as excinfo:
        _call(RecordingProvider(["", "  "]), tmp_path)
    assert excinfo.value.code is ErrorCode.E_VLM_EMPTY


def test_request_corrections_propagates_provider_error(tmp_path: Path) -> None:
    provider = RecordingProvider(error=ProviderError(ErrorCode.E_VLM_HTTP, "网络失败"))

    with pytest.raises(CorrectionError) as excinfo:
        _call(provider, tmp_path)

    assert excinfo.value.code is ErrorCode.E_VLM_HTTP
    assert excinfo.value.attempts == 1
    assert provider.calls == 1


# --- correction-2 的 mute 字段与版本演进（当前 correction-3） -----------------

def test_parse_corrections_accepts_mute_field() -> None:
    payload = {"corrections": [{"measure": 1, "beat": 1, "field": "mute",
                                "value": True, "reason": "机器 X 标签"}]}

    corrections = parse_corrections(json.dumps(payload))

    assert corrections[0].field == "mute"
    assert corrections[0].value is True


@pytest.mark.parametrize("value", ["yes", 1, 0, None])
def test_parse_corrections_rejects_non_bool_mute(value) -> None:
    payload = {"corrections": [{"measure": 1, "beat": 1, "field": "mute",
                                "value": value, "reason": ""}]}
    with pytest.raises(CorrectionSchemaError):
        parse_corrections(json.dumps(payload))


def test_correction1_cache_is_not_reused_after_version_bump(tmp_path: Path) -> None:
    """旧版本（correction-1）的缓存文件名/版本不兼容：必须重新调用并写 correction-3 缓存。"""
    sha = _sha()
    legacy = _out(tmp_path) / "correction" / sha / "correction-1.json"
    legacy.parent.mkdir(parents=True)
    legacy.write_text(json.dumps({
        "version": 1, "inputSha256": sha, "correctionVersion": "correction-1",
        "corrections": [], "attempts": 1, "usage": [],
    }), encoding="utf-8")
    provider = RecordingProvider([json.dumps(_payload())])

    outcome = _call(provider, tmp_path)

    assert outcome.cached is False
    assert provider.calls == 1
    assert (_out(tmp_path) / "correction" / sha / "correction-3.json").is_file()


def test_correction_cache_envelope_is_byte_stable(tmp_path: Path) -> None:
    """缓存文件（键顺序、缩进、中文原样）逐字节锁死：text_call 抽出后不得漂移。"""
    _call(RecordingProvider([json.dumps(_payload())]), tmp_path)
    cache = _out(tmp_path) / "correction" / _sha() / "correction-3.json"
    expected = json.dumps({
        "version": 1,
        "inputSha256": _sha(),
        "correctionVersion": "correction-3",
        "corrections": _payload()["corrections"],
        "attempts": 1,
        "usage": [{"prompt_tokens": 13, "completion_tokens": 6}],
    }, ensure_ascii=False, indent=1)

    assert cache.read_text(encoding="utf-8") == expected
