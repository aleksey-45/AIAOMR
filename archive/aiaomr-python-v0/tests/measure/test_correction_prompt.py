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
from aiaomr.measure.correction import (
    CorrectionError,
    CorrectionSchemaError,
    build_suffix,
    load_prompt,
    parse_corrections,
    request_corrections,
)
from tests.fixtures.text_call import (
    RecordingProvider,
)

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


#: 本入口的回放 usage（缓存信封字节锁在这里；route 那份是 11/7/11）。
_USAGE = {"prompt_tokens": 13, "completion_tokens": 6}


def _out(tmp_path: Path) -> Path:
    return tmp_path / "out"


def _sha(char: str = "a") -> str:
    return char * 64


def _call(provider, tmp_path: Path, *, sha: str = "a", force: bool = False):
    return request_corrections(FACTS, provider, _out(tmp_path), _sha(sha), force=force)


# --- prompt 契约（通用前缀/禁令/版本注入由 test_prompts.py 的 LOADERS 覆盖） ---

def test_correction_prompt_forbids_note_tables_ir_and_files() -> None:
    text = load_prompt()
    assert "corrections" in text
    assert "音符表" in text
    assert "IR" in text
    assert "写文件" in text


def test_build_suffix_carries_no_first_read_notes() -> None:
    suffix = build_suffix(FACTS)
    payload = json.loads(suffix[suffix.index("{"):suffix.rindex("}") + 1])
    assert "notes" not in json.dumps(payload, ensure_ascii=False)
    assert "pitchClaim" not in suffix


# --- 受限 schema ------------------------------------------------------------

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


# --- L2 调用点：缓存 / 重试 / 失败语义 ---------------------------------------

def test_request_corrections_parses_and_writes_cache(tmp_path: Path) -> None:
    provider = RecordingProvider([json.dumps(_payload())], usage=_USAGE)

    outcome = _call(provider, tmp_path)

    assert outcome.cached is False
    assert outcome.attempts == 1
    assert len(outcome.corrections) == 1
    cache = _out(tmp_path) / "correction" / _sha() / "correction-3.json"
    assert cache.is_file()
    saved = json.loads(cache.read_text(encoding="utf-8"))
    assert saved["inputSha256"] == _sha()
    assert saved["correctionVersion"] == "correction-3"
    request = provider.requests[0]
    assert request.call_id == "correction"
    assert request.images == ()  # 文本整合请求：不送任何图片、不重读整段
    assert request.prompt_prefix == load_prompt()
    assert request.prompt_version == "correction-3"


def test_request_corrections_raises_structured_error_after_retry(tmp_path: Path) -> None:
    provider = RecordingProvider(["oops", "still oops"])

    with pytest.raises(CorrectionError) as excinfo:
        _call(provider, tmp_path)

    assert excinfo.value.code is ErrorCode.E_VLM_SCHEMA
    assert excinfo.value.attempts == 2
    assert len(excinfo.value.usage) == 2
    assert not (_out(tmp_path) / "correction" / _sha() / "correction-3.json").exists()


# --- correction-2 的 mute 字段与版本演进（当前 correction-3） -----------------

def test_correction1_cache_is_not_reused_after_version_bump(tmp_path: Path) -> None:
    """旧版本（correction-1）的缓存文件名/版本不兼容：必须重新调用并写 correction-3 缓存。"""
    sha = _sha()
    legacy = _out(tmp_path) / "correction" / sha / "correction-1.json"
    legacy.parent.mkdir(parents=True)
    legacy.write_text(json.dumps({
        "version": 1, "inputSha256": sha, "correctionVersion": "correction-1",
        "corrections": [], "attempts": 1, "usage": [],
    }), encoding="utf-8")
    provider = RecordingProvider([json.dumps(_payload())], usage=_USAGE)

    outcome = _call(provider, tmp_path)

    assert outcome.cached is False
    assert provider.calls == 1
    assert (_out(tmp_path) / "correction" / sha / "correction-3.json").is_file()


