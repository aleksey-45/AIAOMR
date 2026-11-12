"""文本调用公共骨架（L2，规格 §2.12/RD-16）：磁盘缓存信封 + 重试循环 + usage 记账。

`measure/route.py` 与 `measure/correction.py` 的调用流程同构：缓存优先 → 调模型（重试 ≤1）
→ 严格校验 → 落缓存。两条入口共用的部分收在这里；prompt 前缀/后缀、schema 解析和错误
类型仍留在各自模块（两类 prompt 与版本物理隔离，规格 §2.12）。
"""

from __future__ import annotations

import json
from collections.abc import Callable
from dataclasses import dataclass
from pathlib import Path
from typing import Any, Generic, TypeVar

from pydantic import ValidationError

from ..kernel.errors import ErrorCode
from ..kernel.ir import SCHEMA_VERSION
from ..providers.base import ProviderError, VisionProvider, VisionRequest
from .schema import MAX_REPAIR_CHARS, REPAIR_SUFFIX

T = TypeVar("T")
#: 错误工厂：入口模块各造各的错误类型（公开字段与抛错时机保持不变）。
MakeError = Callable[[ErrorCode, str, int, tuple[dict, ...]], Exception]


class TextCallError(RuntimeError):
    """文本调用失败的结构化错误：带内核错误码、尝试次数与已发生的 usage（计费口径）。"""

    def __init__(
        self,
        code: ErrorCode,
        message: str,
        *,
        attempts: int = 1,
        usage: tuple[dict, ...] = (),
    ) -> None:
        super().__init__(message)
        self.code = code
        self.message = message
        self.attempts = attempts
        self.usage = usage


@dataclass(frozen=True)
class TextCallOutcome(Generic[T]):
    """一次文本调用的结果：已校验的值、尝试次数、每次 usage。"""

    value: T
    attempts: int
    usage: tuple[dict, ...] = ()


def cache_path(out_dir: str | Path, cache_dir: str, input_sha256: str, version: str) -> Path:
    """缓存路径：`<out>/<cacheDir>/<inputSha256>/<version>.json`（版本由入口从注册表取）。"""
    return Path(out_dir) / cache_dir / input_sha256 / f"{version}.json"


def read_cache(
    path: Path,
    version_key: str,
    version: str,
    decode: Callable[[dict[str, Any]], T],
) -> T | None:
    """读缓存信封；文件缺失/损坏、版本不符、载荷不符一律返回 None（按未命中处理）。"""
    try:
        raw = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError):
        return None
    if not isinstance(raw, dict) or raw.get(version_key) != version:
        return None
    try:
        return decode(raw)
    except ValidationError:
        return None


def write_cache(
    path: Path,
    *,
    input_sha256: str,
    version_key: str,
    version: str,
    payload_key: str,
    payload: Any,
    attempts: int,
    usage: tuple[dict, ...],
) -> None:
    """原子写缓存信封（先写同目录 `.tmp` 再改名）；键顺序保持两条入口的历史格式。"""
    path.parent.mkdir(parents=True, exist_ok=True)
    envelope = {
        "version": 1,
        "inputSha256": input_sha256,
        version_key: version,
        payload_key: payload,
        "attempts": attempts,
        "usage": list(usage),
    }
    temporary = path.with_name(path.name + ".tmp")
    temporary.write_text(json.dumps(envelope, ensure_ascii=False, indent=1), encoding="utf-8")
    temporary.replace(path)


def call_with_retry(
    provider: VisionProvider,
    *,
    call_id: str,
    prompt_prefix: str,
    base_suffix: str,
    max_tokens: int,
    prompt_version: str,
    parse: Callable[[str], T],
    make_error: MakeError,
    default_message: str,
    max_attempts: int = 2,
    make_failure: MakeError | None = None,
) -> TextCallOutcome[T]:
    """调模型并在 schema/闭集校验失败时重试（默认 ≤2 attempts）。

    provider 错误立即按错误码抛出（带已发生 usage）；重试只回传截断到 500 字以内的错误
    摘要。两次都不通过 → `E_VLM_SCHEMA`；两次都是空返回 → `E_VLM_EMPTY`。重试用尽的错误
    由 `make_failure` 构造（缺省与 `make_error` 相同），给入口保留各自的历史字段口径。
    """
    failure = make_failure or make_error
    suffix = base_suffix
    usages: list[dict] = []
    last_error = ""
    empty = False
    attempts = 0
    while attempts < max_attempts:
        attempts += 1
        request = VisionRequest(
            call_id=call_id,
            prompt_prefix=prompt_prefix,
            prompt_suffix=suffix,
            images=(),
            max_tokens=max_tokens,
            thinking=False,
            prompt_version=prompt_version,
            schema_version=SCHEMA_VERSION,
        )
        try:
            response = provider.read(request)
        except ProviderError as exc:
            raise make_error(exc.code, str(exc), attempts, tuple(usages)) from exc
        usages.append(dict(response.usage or {}))
        try:
            value = parse(response.content)
        except ValueError as exc:
            last_error = str(exc)[:MAX_REPAIR_CHARS]
            empty = not (response.content or "").strip()
            suffix = base_suffix + REPAIR_SUFFIX + last_error
            continue
        return TextCallOutcome(value=value, attempts=attempts, usage=tuple(usages))
    code = ErrorCode.E_VLM_EMPTY if empty else ErrorCode.E_VLM_SCHEMA
    raise failure(code, last_error or default_message, attempts, tuple(usages))
