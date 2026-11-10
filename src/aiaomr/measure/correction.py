"""纠错/整合调用（L2，计划 T6）：机器候选与证据 → 受限 `corrections[]`。

职责边界（规格 §2.0、§4.2、§2.11）：
- 本模块只做"机器事实表 → 一次文本模型调用 → 受限 schema 校验"。**不**采纳、**不**改读数、
  **不**发事件：采纳规则在 L3 `score/integrate.py`，事件与编排在 `cli/reread.py`。
- 盲读独立性：请求只带机器候选与证据（后缀），**不带第一次读出的音符**；不送任何图片。
- 输出只允许 `{corrections:[{measure,beat,field,value,reason}]}`；字段与取值是闭集（版本见
  `prompt_registry`；`mute` 自 correction-2 起），越界按 schema 失败处理（重试 ≤1 后抛
  `CorrectionError`）。

确定性口径（规格 §1.7）：缓存 + 幂等；同一 `inputSha256` + `correctionVersion` 命中磁盘缓存
不重复付费；重试只回传截断到 500 字以内的错误摘要。缓存信封与重试循环在 `text_call`。
"""

from __future__ import annotations

import json
from collections.abc import Mapping
from dataclasses import dataclass
from pathlib import Path
from typing import Any, Literal, get_args

from pydantic import BaseModel, ConfigDict, Field, ValidationError, model_validator

from ..kernel.errors import ErrorCode
from ..kernel.ir import Duration
from ..providers.base import VisionProvider
from . import prompt_registry
from .text_call import cache_path, call_with_retry, read_cache, write_cache

_PROMPT_PATH = Path(__file__).parent / "prompts" / "correction.md"
#: 整合回答很短（字段级修正，通常 0–个位数条），输出上限固定（§5.2 待登记）。
_CORRECTION_MAX_TOKENS = 800
_MAX_ATTEMPTS = 2
CACHE_DIR = "correction"
_VERSION_KEY = "correctionVersion"
_DURATIONS = frozenset(get_args(Duration))


class _Model(BaseModel):
    model_config = ConfigDict(extra="forbid")


class Correction(_Model):
    """一条受限修正：只改一个字段（§2.11 的 correction schema）。"""

    measure: int = Field(ge=1)
    beat: int = Field(ge=1)
    field: Literal["duration", "dots", "rest", "string", "fret", "tieFromPrevious", "mute"]
    value: Any
    reason: str = ""

    @model_validator(mode="after")
    def _value_shape(self) -> "Correction":
        if self.field == "duration" and self.value not in _DURATIONS:
            raise ValueError(f"duration 取值非法：{self.value!r}")
        if self.field == "dots" and (type(self.value) is not int or not 0 <= self.value <= 2):
            raise ValueError(f"dots 取值非法：{self.value!r}")
        if self.field in ("rest", "tieFromPrevious") and type(self.value) is not bool:
            raise ValueError(f"{self.field} 必须是布尔：{self.value!r}")
        if self.field == "string" and (type(self.value) is not int or self.value < 1):
            raise ValueError(f"string 取值非法：{self.value!r}")
        if self.field == "fret" and (type(self.value) is not int or self.value < 0):
            raise ValueError(f"fret 取值非法：{self.value!r}")
        if self.field == "mute" and type(self.value) is not bool:
            raise ValueError(f"mute 必须是布尔：{self.value!r}")
        return self


class CorrectionSet(_Model):
    """模型回答的唯一允许形状。"""

    corrections: list[Correction] = Field(default_factory=list)


class CorrectionSchemaError(ValueError):
    """模型回答不符合受限 correction schema。"""


class CorrectionError(RuntimeError):
    """纠错调用失败的结构化错误：带内核错误码、尝试次数与已发生的 usage（计费口径）。"""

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
class CorrectionOutcome:
    """一次整合调用的结果：修正列表、是否命中缓存、尝试次数、每次 usage。"""

    corrections: tuple[Correction, ...]
    cached: bool
    attempts: int
    usage: tuple[dict, ...] = ()


def load_prompt(version: str | None = None) -> str:
    """稳定前缀（逐字节不变，V-11）；版本从注册表取。"""
    version = version or prompt_registry.version_for("correction")
    return _PROMPT_PATH.read_text(encoding="utf-8").replace("{{promptVersion}}", version)


def build_suffix(facts: Mapping[str, Any]) -> str:
    """可变后缀：机器候选与证据（键排序，同输入同后缀；不含第一次读数）。"""
    payload = json.dumps(facts, ensure_ascii=False, sort_keys=True, default=str)
    return (
        "这是程序给出的机器候选与证据（没有图片，也不含第一次读出的音符）：\n"
        f"{payload}\n"
        "请只针对表里指出的冲突/候选输出 corrections；没有要改的就输出空数组。"
    )


def parse_corrections(raw: str) -> tuple[Correction, ...]:
    """严格 `json.loads` + 受限 schema 校验；失败抛 `CorrectionSchemaError`。"""
    if not raw or not raw.strip():
        raise CorrectionSchemaError("纠错返回为空")
    try:
        data = json.loads(raw)
    except json.JSONDecodeError as exc:
        raise CorrectionSchemaError(f"JSON 无法解析：{exc.msg}") from exc
    try:
        return tuple(CorrectionSet.model_validate(data).corrections)
    except ValidationError as exc:
        raise CorrectionSchemaError(f"结构不符：{exc.errors()[0].get('msg', '')}") from exc


def _decode_cache(raw: dict[str, Any]) -> tuple[Correction, ...]:
    """缓存载荷 → 修正元组；形状不符抛 `ValidationError`（由 `read_cache` 当未命中）。"""
    corrections = CorrectionSet.model_validate({"corrections": raw.get("corrections")})
    return tuple(corrections.corrections)


def _make_error(
    code: ErrorCode, message: str, attempts: int, usage: tuple[dict, ...]
) -> CorrectionError:
    return CorrectionError(code, message, attempts=attempts, usage=usage)


def request_corrections(
    facts: Mapping[str, Any],
    provider: VisionProvider,
    out_dir: str | Path,
    input_sha256: str,
    *,
    force: bool = False,
) -> CorrectionOutcome:
    """文本整合请求：缓存优先 → 调模型（重试 ≤1）→ 受限 schema → 落缓存。

    失败语义：provider 错误按错误码抛 `CorrectionError`（带已发生 usage）；两次形状校验都
    失败 → `E_VLM_SCHEMA`；两次都是空返回 → `E_VLM_EMPTY`。缓存命中时 `attempts=0`。
    """
    version = prompt_registry.version_for("correction")
    cache = cache_path(out_dir, CACHE_DIR, input_sha256, version)
    if not force:
        cached = read_cache(cache, _VERSION_KEY, version, _decode_cache)
        if cached is not None:
            return CorrectionOutcome(corrections=cached, cached=True, attempts=0)
    result = call_with_retry(
        provider,
        call_id="correction",
        prompt_prefix=load_prompt(version),
        base_suffix=build_suffix(facts),
        max_tokens=_CORRECTION_MAX_TOKENS,
        prompt_version=version,
        parse=parse_corrections,
        make_error=_make_error,
        default_message="纠错调用失败",
        max_attempts=_MAX_ATTEMPTS,
    )
    write_cache(
        cache,
        input_sha256=input_sha256,
        version_key=_VERSION_KEY,
        version=version,
        payload_key="corrections",
        payload=[item.model_dump(mode="json") for item in result.value],
        attempts=result.attempts,
        usage=result.usage,
    )
    return CorrectionOutcome(
        corrections=result.value, cached=False, attempts=result.attempts, usage=result.usage
    )
