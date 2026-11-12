"""route/correction 两个 L2 文本调用入口的共享测试替身与断言（T-02 去重用）。"""

from __future__ import annotations

import json
from pathlib import Path

import pytest

from aiaomr.kernel.errors import ErrorCode
from aiaomr.providers.base import ProviderError, VisionResponse


class RecordingProvider:
    """按顺序返回预设内容；`error` 非空时每次调用都抛 provider 错误。

    `usage` 可覆盖（correction 入口的回放 usage 与 route 不同）；默认值锁 route 的缓存字节。
    """

    DEFAULT_USAGE = {"prompt_tokens": 11, "completion_tokens": 7,
                     "prompt_cache_miss_tokens": 11}

    def __init__(self, contents: list[str] | None = None, error: ProviderError | None = None,
                 usage: dict | None = None):
        self.contents = list(contents or [])
        self.error = error
        self.usage = dict(usage or self.DEFAULT_USAGE)
        self.calls = 0
        self.requests: list = []

    def read(self, request):
        self.calls += 1
        self.requests.append(request)
        if self.error is not None:
            raise self.error
        index = min(self.calls - 1, len(self.contents) - 1) if self.contents else 0
        content = self.contents[index] if self.contents else ""
        return VisionResponse(content=content, usage=dict(self.usage), duration_ms=1)


def assert_cache_reused(call, payload: dict, tmp_path: Path, *, usage: dict | None = None) -> None:
    """第一次调用写缓存；第二次的 provider 会抛错，但必须命中缓存、0 次 provider 调用。"""
    call(RecordingProvider([json.dumps(payload)], usage=usage), tmp_path)
    second = RecordingProvider(error=ProviderError(ErrorCode.E_VLM_HTTP, "不应被调用"))

    outcome = call(second, tmp_path)

    assert outcome.cached is True
    assert outcome.attempts == 0
    assert second.calls == 0


def assert_force_bypasses_cache(call, payload: dict, tmp_path: Path, *,
                                usage: dict | None = None) -> None:
    """`force=True` 时不读缓存：provider 被调用一次、结果不标 cached。"""
    call(RecordingProvider([json.dumps(payload)], usage=usage), tmp_path)
    second = RecordingProvider([json.dumps(payload)], usage=usage)

    outcome = call(second, tmp_path, force=True)

    assert outcome.cached is False
    assert second.calls == 1


def assert_retries_once_with_truncated_error(
    call, payload: dict, tmp_path: Path, base_suffix: str, garbage: str, *,
    usage: dict | None = None,
) -> None:
    """首次回复 schema 非法才重试一次：重试 suffix = 原 suffix + 截断到 500 字以内的错误摘要。"""
    provider = RecordingProvider([garbage, json.dumps(payload)], usage=usage)

    outcome = call(provider, tmp_path)

    assert outcome.attempts == 2
    assert provider.calls == 2
    retry_suffix = provider.requests[1].prompt_suffix
    assert retry_suffix.startswith(base_suffix)
    assert "校验" in retry_suffix
    assert len(retry_suffix) - len(base_suffix) <= 560


def assert_propagates_provider_error(call, tmp_path: Path, error_cls: type[Exception]) -> None:
    """provider 错误立刻按错误码抛出（不再重试），attempts 记 1。"""
    provider = RecordingProvider(error=ProviderError(ErrorCode.E_VLM_HTTP, "网络失败"))

    with pytest.raises(error_cls) as excinfo:
        call(provider, tmp_path)

    assert excinfo.value.code is ErrorCode.E_VLM_HTTP
    assert excinfo.value.attempts == 1
    assert provider.calls == 1
