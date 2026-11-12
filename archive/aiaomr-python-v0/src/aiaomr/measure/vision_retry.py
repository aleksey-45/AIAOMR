"""裁片模型调用骨架（L2）：裁片准入 + 构造 VisionRequest + schema 重试 + usage 记账。

`read.py::_read_one` 与 `rhythm_review.py::_review_one` 共用这套流程，只在 prompt/后缀、
校验+转换函数、返回 dataclass 与失败时的 usage 口径上不同（历史口径原样保留）。
"""

from __future__ import annotations

from collections.abc import Callable
from dataclasses import dataclass
from pathlib import Path
from typing import Generic, TypeVar

from ..kernel.contracts import MeasureTask
from ..kernel.errors import ErrorCode
from ..kernel.ir import SCHEMA_VERSION
from ..providers.base import ImageInput, ProviderError, VisionProvider, VisionRequest
from .schema import MAX_REPAIR_CHARS, SchemaError

T = TypeVar("T")
#: 重试时回传给模型的固定句；读链沿用原文案，缓存命中与重问行为都不变。
REPAIR_HINT = " The previous reply failed validation: "


@dataclass(frozen=True)
class VisionCallOutcome(Generic[T]):
    """一次裁片调用的结果：转换值（失败为 None）、累加 usage、错误码、尝试次数。"""

    value: T | None
    usage: dict[str, int]
    error_code: ErrorCode | None
    attempts: int


def require_crop(task: MeasureTask, rule_label: str) -> None:
    """裁片必须含完整谱号区（RD-04）：不含就不许送出去。"""
    if not task.crop.has_clef:
        raise ValueError(f"裁片不含谱号区，禁止送出（{rule_label}）：{task.callId}")


def load_crop_image(task: MeasureTask) -> ImageInput:
    """读裁片字节（PNG）；文件不存在抛 ValueError（读链既有口径）。"""
    image_path = Path(task.crop.path)
    if not image_path.exists():
        raise ValueError(f"裁片文件不存在：{image_path}")
    return ImageInput(image_path.read_bytes(), "image/png")


def call_with_schema_retry(
    provider: VisionProvider,
    *,
    task: MeasureTask,
    prompt_prefix: str,
    prompt_version: str,
    build_suffix: Callable[[], str],
    parse: Callable[[str], T],
    max_tokens: int,
    thinking: bool,
    image: ImageInput,
    max_attempts: int,
) -> VisionCallOutcome[T]:
    """调一次裁片模型；schema/转换失败用截断错误重问（≤max_attempts 次）。

    provider 错误立即早退（带已发生 usage）；每次响应都进 usage 累加（失败重试也进账）。
    """
    suffix = build_suffix()
    attempts = 0
    usage_total: dict[str, int] = {}
    while attempts < max_attempts:
        attempts += 1
        request = VisionRequest(
            call_id=task.callId,
            prompt_prefix=prompt_prefix,
            prompt_suffix=suffix,
            images=(image,),
            max_tokens=max_tokens,
            thinking=thinking,
            prompt_version=prompt_version,
            schema_version=SCHEMA_VERSION,
        )
        try:
            response = provider.read(request)
        except ProviderError as exc:
            return VisionCallOutcome(
                value=None, usage=usage_total, error_code=exc.code, attempts=attempts
            )
        for key, value in (response.usage or {}).items():
            if isinstance(value, int):
                usage_total[key] = usage_total.get(key, 0) + value
        try:
            converted = parse(response.content)
        except SchemaError as exc:
            suffix = build_suffix() + REPAIR_HINT + str(exc)[:MAX_REPAIR_CHARS]
            continue
        return VisionCallOutcome(
            value=converted, usage=usage_total, error_code=None, attempts=attempts
        )
    return VisionCallOutcome(
        value=None, usage=usage_total, error_code=ErrorCode.E_VLM_SCHEMA, attempts=attempts
    )
