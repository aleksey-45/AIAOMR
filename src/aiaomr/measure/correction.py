"""纠错/整合调用（L2，计划 T6）：机器候选与证据 → 受限 `corrections[]`。

职责边界（规格 §2.0、§4.2、§2.11）：
- 本模块只做"机器事实表 → 一次文本模型调用 → 受限 schema 校验"。**不**采纳、**不**改读数、
  **不**发事件：采纳规则（机器不变量）在 L3 `score/integrate.py`，事件与编排在 `cli/reread.py`。
- 盲读独立性：请求只带机器候选与证据（后缀），**不带第一次读出的音符**；不送任何图片。
- 输出只允许 `{corrections:[{measure,beat,field,value,reason}]}`；字段与取值是闭集（correction-2 起含 `mute`），
  越界一律按 schema 失败处理（重试 ≤1 后抛 `CorrectionError`）。

确定性口径（规格 §1.7）：缓存 + 幂等；同一 `inputSha256` + `correctionVersion` 命中磁盘缓存
不重复付费；重试只回传截断到 500 字以内的错误摘要。
"""

from __future__ import annotations

import json
from collections.abc import Mapping
from dataclasses import dataclass
from pathlib import Path
from typing import Any, Literal, get_args

from pydantic import BaseModel, ConfigDict, Field, ValidationError, model_validator

from ..kernel.errors import ErrorCode
from ..kernel.ir import SCHEMA_VERSION, Duration
from ..providers.base import ProviderError, VisionProvider, VisionRequest
from . import prompt_registry

_PROMPT_PATH = Path(__file__).parent / "prompts" / "correction.md"
#: 整合回答很短（字段级修正，通常 0–个位数条），输出上限固定（§5.2 待登记）。
_CORRECTION_MAX_TOKENS = 800
_MAX_REPAIR_CHARS = 500
_MAX_ATTEMPTS = 2
CACHE_DIR = "correction"
_DURATIONS = frozenset(get_args(Duration))
_FIELDS = ("duration", "dots", "rest", "string", "fret", "tieFromPrevious", "mute")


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


def cache_path(out_dir: str | Path, input_sha256: str, version: str | None = None) -> Path:
    """缓存路径：`<out>/correction/<inputSha256>/<correctionVersion>.json`。"""
    version = version or prompt_registry.version_for("correction")
    return Path(out_dir) / CACHE_DIR / input_sha256 / f"{version}.json"


def _read_cache(path: Path) -> tuple[Correction, ...] | None:
    try:
        raw = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError):
        return None
    if not isinstance(raw, dict) or raw.get("correctionVersion") != prompt_registry.version_for("correction"):
        return None
    try:
        return tuple(CorrectionSet.model_validate({"corrections": raw.get("corrections")}).corrections)
    except ValidationError:
        return None


def _write_cache(
    path: Path, input_sha256: str, corrections: tuple[Correction, ...],
    attempts: int, usages: tuple[dict, ...],
) -> None:
    """原子写缓存（先写同目录 `.tmp` 再改名）。"""
    path.parent.mkdir(parents=True, exist_ok=True)
    payload = {
        "version": 1,
        "inputSha256": input_sha256,
        "correctionVersion": prompt_registry.version_for("correction"),
        "corrections": [item.model_dump(mode="json") for item in corrections],
        "attempts": attempts,
        "usage": list(usages),
    }
    temporary = path.with_name(path.name + ".tmp")
    temporary.write_text(json.dumps(payload, ensure_ascii=False, indent=1), encoding="utf-8")
    temporary.replace(path)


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
    cache = cache_path(out_dir, input_sha256, version)
    if not force:
        cached = _read_cache(cache)
        if cached is not None:
            return CorrectionOutcome(corrections=cached, cached=True, attempts=0)
    base_suffix = build_suffix(facts)
    suffix = base_suffix
    usages: list[dict] = []
    last_error = ""
    empty = False
    attempts = 0
    while attempts < _MAX_ATTEMPTS:
        attempts += 1
        request = VisionRequest(
            call_id="correction",
            prompt_prefix=load_prompt(version),
            prompt_suffix=suffix,
            images=(),
            max_tokens=_CORRECTION_MAX_TOKENS,
            thinking=False,
            prompt_version=version,
            schema_version=SCHEMA_VERSION,
        )
        try:
            response = provider.read(request)
        except ProviderError as exc:
            raise CorrectionError(exc.code, str(exc), attempts=attempts,
                                  usage=tuple(usages)) from exc
        usages.append(dict(response.usage or {}))
        try:
            corrections = parse_corrections(response.content)
        except CorrectionSchemaError as exc:
            last_error = str(exc)[:_MAX_REPAIR_CHARS]
            empty = not (response.content or "").strip()
            suffix = base_suffix + "\n上一次回复未通过校验，请只输出规定形状的 json：" + last_error
            continue
        outcome = CorrectionOutcome(corrections=corrections, cached=False,
                                    attempts=attempts, usage=tuple(usages))
        _write_cache(cache, input_sha256, corrections, attempts, outcome.usage)
        return outcome
    code = ErrorCode.E_VLM_EMPTY if empty else ErrorCode.E_VLM_SCHEMA
    raise CorrectionError(code, last_error or "纠错调用失败", attempts=attempts,
                          usage=tuple(usages))
