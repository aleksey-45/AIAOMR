"""路由调用（L2，计划 T5）：零成本画像特征 → AI 选机械操作序列。

职责边界（规格 §2.0、§4.2）：

- 本模块只做"结构化输入 → 一次模型调用 → 结构化事实（形状校验）"。**不**决定默认管线、
  **不**发事件、**不**写 IR：默认路由、回落与 `route.proposed`/`route.skipped` 事件归 L3
  （`score/ai_router.py`）。opId 闭集由 L3 从 `score/route.py::OperationRegistry` 取后
  作为 `allowed_ops` 传进来（L2 不能 import score/，LAY-03）。
- 特征版优先：默认**不送任何图片**（缩略图版是规格未批准的例外，本模块不实现）。
- 干净语料短路归 L3：画像判干净时不调用本模块（0 调用）。

确定性口径（规格 §1.7）：采样参数不保证可复现，靠**缓存 + 幂等**——同一
`inputSha256` + `routeVersion` 命中磁盘缓存不重复付费；重试只回传截断到 500 字以内的
错误摘要；同输入两次运行返回同一份已校验决定。缓存信封与重试循环在 `text_call`。
"""

from __future__ import annotations

import json
import re
from collections.abc import Collection, Mapping
from dataclasses import dataclass
from pathlib import Path
from typing import Any

from pydantic import (
    BaseModel,
    ConfigDict,
    Field,
    ValidationError,
    field_validator,
    model_validator,
)

from ..kernel.errors import ErrorCode
from ..providers.base import VisionProvider
from . import prompt_registry
from .text_call import cache_path, call_with_retry, read_cache, write_cache

_PROMPT_PATH = Path(__file__).parent / "prompts" / "route.md"
#: 路由回答很短（每页一组 opId），输出上限固定（固定常量，规格 §5.2 待登记）。
_ROUTE_MAX_TOKENS = 600
_MAX_ATTEMPTS = 2
#: 缓存布局：`<out>/route/<inputSha256>/<routeVersion>.json`（计划 T5）。
CACHE_DIR = "route"
_VERSION_KEY = "routeVersion"
_OP_PATTERN = re.compile(r"^[a-z][a-z0-9_]*\.[a-z][a-z0-9_]*$")


class _Model(BaseModel):
    model_config = ConfigDict(extra="forbid")


class PageRoute(_Model):
    """一页的路由决定：opId 序列 + 参数 + 置信度 + 理由。"""

    page: int = Field(ge=1)
    ops: list[str] = Field(min_length=1)
    params: dict[str, Any] = Field(default_factory=dict)
    confidence: float = Field(ge=0.0, le=1.0)
    reasons: list[str] = Field(default_factory=list)

    @field_validator("ops")
    @classmethod
    def _ops_shape(cls, ops: list[str]) -> list[str]:
        for op in ops:
            if not _OP_PATTERN.match(op):
                raise ValueError(f"opId 形状非法：{op!r}")
        return ops


class RouteDecision(_Model):
    """模型的路由回答（唯一允许的形状）。"""

    inputClass: int = Field(ge=1, le=6)
    pages: list[PageRoute] = Field(min_length=1)

    @model_validator(mode="after")
    def _unique_pages(self) -> "RouteDecision":
        numbers = [page.page for page in self.pages]
        if len(numbers) != len(set(numbers)):
            raise ValueError("pages 编号重复")
        return self


class RouteSchemaError(ValueError):
    """模型回答不符合路由 schema（严格 `json.loads` + 形状校验）。"""


class RouteError(RuntimeError):
    """路由调用失败的结构化错误：带内核错误码、尝试次数与已发生的 usage（计费口径）。"""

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
class RouteOutcome:
    """一次路由调用的结果：决定、是否命中缓存、用了几个 attempt、每次 usage。"""

    decision: RouteDecision
    cached: bool
    attempts: int
    usage: tuple[dict, ...] = ()


def load_prompt(version: str | None = None) -> str:
    """稳定前缀（逐字节不变，为了命中缓存，V-11）；版本从注册表取。"""
    version = version or prompt_registry.version_for("route")
    return _PROMPT_PATH.read_text(encoding="utf-8").replace("{{promptVersion}}", version)


def _profile_json(profile: Mapping[str, Any] | Any) -> str:
    """画像特征 → 确定性 JSON：pydantic 模型先 dump，键排序，保证同输入同后缀。"""
    data = profile.model_dump(mode="json") if hasattr(profile, "model_dump") else profile
    return json.dumps(data, ensure_ascii=False, sort_keys=True, default=str)


def build_suffix(
    profile: Mapping[str, Any] | Any,
    *,
    input_class: int | None = None,
    allowed_ops: Collection[str] = (),
) -> str:
    """可变后缀：画像特征 + 输入类别提示 + 权威 opId 闭集（全部运行时变量，V-11）。"""
    class_hint = f"class-{input_class}" if input_class is not None else "未知（按画像判断）"
    ops = "、".join(sorted(allowed_ops)) if allowed_ops else "（未提供；只允许保守默认 op）"
    return (
        "这是程序从图像算出的零成本画像特征（没有送任何像素，不是图片）：\n"
        f"{_profile_json(profile)}\n"
        f"输入类别提示：{class_hint}。\n"
        f"允许的 opId 闭集（只能从这里选，越界一律非法）：{ops}\n"
        "请为 profile 里的每一页给出 ops 序列；页号必须逐一覆盖、不得重复。"
    )


def parse_route(raw: str) -> RouteDecision:
    """严格 `json.loads` + pydantic 形状校验；失败抛 `RouteSchemaError`。"""
    if not raw or not raw.strip():
        raise RouteSchemaError("路由返回为空")
    try:
        data = json.loads(raw)
    except json.JSONDecodeError as exc:
        raise RouteSchemaError(f"JSON 无法解析：{exc.msg}") from exc
    try:
        return RouteDecision.model_validate(data)
    except ValidationError as exc:
        raise RouteSchemaError(f"结构不符：{exc.errors()[0].get('msg', '')}") from exc


def unknown_ops(decision: RouteDecision, allowed: Collection[str]) -> list[str]:
    """opId 闭集检查：返回不在 `allowed` 里的 opId（升序去重）。

    `allowed` 由 L3 从 `OperationRegistry` 传入（权威集合）；未知 opId 的处理（回落默认 +
    warning）由 L3 决定，本模块只报告。
    """
    known = set(allowed)
    return sorted({op for page in decision.pages for op in page.ops if op not in known})


def _decode_cache(raw: dict[str, Any]) -> RouteDecision:
    """缓存载荷 → 路由决定；形状不符抛 `ValidationError`（由 `read_cache` 当未命中）。"""
    return RouteDecision.model_validate(raw.get("decision"))


def _parse_closed(raw: str, allowed: tuple[str, ...]) -> RouteDecision:
    """严格 schema + opId 闭集校验；越界按 schema 失败处理（重试语义与入口一致）。"""
    decision = parse_route(raw)
    problems = unknown_ops(decision, allowed)
    if problems:
        raise RouteSchemaError(f"opId 不在闭集：{problems}")
    return decision


def _make_error(
    code: ErrorCode, message: str, attempts: int, usage: tuple[dict, ...]
) -> RouteError:
    return RouteError(code, message, attempts=attempts, usage=usage)


def _make_failure(
    code: ErrorCode, message: str, attempts: int, _usage: tuple[dict, ...]
) -> RouteError:
    """重试用尽的错误：沿用历史口径，不带 usage（只保 code/message/attempts）。"""
    return RouteError(code, message, attempts=attempts)


def route(
    profile: Mapping[str, Any] | Any,
    provider: VisionProvider,
    out_dir: str | Path,
    input_sha256: str,
    *,
    allowed_ops: Collection[str],
    input_class: int | None = None,
    force: bool = False,
) -> RouteOutcome:
    """特征版路由：缓存优先 → 调模型（重试 ≤1）→ 严格校验 → 落缓存。

    `profile` 是 JSON 可序列化的画像 mapping（或带 `model_dump` 的模型），由 L3 从
    `PageProfile` 传入；`allowed_ops` 是 L3 从 `OperationRegistry` 取的权威闭集，
    越界 opId 按 schema 失败处理（重试一次后仍越界 → `E_VLM_SCHEMA`）。
    本函数不送图片（缩略图版默认关闭，等规格批准）。
    失败语义：provider 错误按错误码抛 `RouteError`；两次形状校验/闭集校验都失败 →
    `E_VLM_SCHEMA`；两次都是空返回 → `E_VLM_EMPTY`。缓存命中时 `attempts=0` 且不调用 provider。
    """
    allowed = tuple(dict.fromkeys(allowed_ops))
    if not allowed:
        raise ValueError("allowed_ops 不能为空：opId 闭集必须由 L3 从 OperationRegistry 传入")
    version = prompt_registry.version_for("route")
    cache_file = cache_path(out_dir, CACHE_DIR, input_sha256, version)
    if not force:
        cached = read_cache(cache_file, _VERSION_KEY, version, _decode_cache)
        if cached is not None:
            return RouteOutcome(decision=cached, cached=True, attempts=0)
    result = call_with_retry(
        provider,
        call_id="route",
        prompt_prefix=load_prompt(version),
        base_suffix=build_suffix(profile, input_class=input_class, allowed_ops=allowed),
        max_tokens=_ROUTE_MAX_TOKENS,
        prompt_version=version,
        parse=lambda raw: _parse_closed(raw, allowed),
        make_error=_make_error,
        default_message="路由调用失败",
        max_attempts=_MAX_ATTEMPTS,
        make_failure=_make_failure,
    )
    write_cache(
        cache_file,
        input_sha256=input_sha256,
        version_key=_VERSION_KEY,
        version=version,
        payload_key="decision",
        payload=result.value.model_dump(mode="json"),
        attempts=result.attempts,
        usage=result.usage,
    )
    return RouteOutcome(
        decision=result.value, cached=False, attempts=result.attempts, usage=result.usage
    )
