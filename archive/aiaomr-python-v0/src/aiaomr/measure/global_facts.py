"""全局事实读取（L2）：图像 → 拍号/调号/调弦/速度/曲名，以及调号窄图（规格 §2.2）。

模型访问只留在 L2（§2.0 LAY-04、§1.6）：L3 的骨架模块负责分级、兜底与事件，这里只做
"图像 → 结构化事实"——prompt、请求构造、严格 `json.loads`、pydantic 校验。这样换模型或
改 prompt 时不需要动 L3，§2.2 的兜底逻辑也与模型接入解耦。

对应接口：`read_header_facts` 返回 `(HeaderFacts | None, error)`；`read_key_facts` 返回
`(Guitar Pro 调号名 | None, error)`。失败不抛给业务层（文件不存在除外），由 L3 决定怎么兜底。
"""

from __future__ import annotations

import json
import re
from pathlib import Path

from pydantic import BaseModel, ConfigDict, Field, ValidationError

from ..kernel.contracts import Crop
from ..kernel.ir import SCHEMA_VERSION
from ..providers.base import ImageInput, ProviderError, VisionProvider, VisionRequest
from . import prompt_registry

_PROMPT_DIR = Path(__file__).parent / "prompts"
#: 骨架头部/调号窄图的输出上限（固定常量，规格 §5.2）：问题窄、回答短。
_SKELETON_MAX_TOKENS = 1500
_KEYSIG_MAX_TOKENS = 600


class HeaderFacts(BaseModel):
    """首页头部读到的全局参数；没印的字段是 None（"没印"不等于"默认值"）。"""

    model_config = ConfigDict(extra="ignore")

    timeSignature: dict | None = None
    keySignature: str | None = None
    tempo: int | None = Field(default=None, ge=20, le=320)
    tuning: list[int] | None = None
    stringCount: int | None = Field(default=None, ge=4, le=6)
    title: str | None = None
    artist: str | None = None


class KeyFacts(BaseModel):
    """调号窄问题的回答；`keySignature` 是模型写的调号原文。"""

    model_config = ConfigDict(extra="ignore")

    keySignature: str | None = None
    accidentals: dict | None = None
    reason: str | None = None


def load_header_prompt(version: str | None = None) -> str:
    version = version or prompt_registry.version_for("skeleton")
    return (_PROMPT_DIR / "skeleton.md").read_text(encoding="utf-8").replace(
        "{{promptVersion}}", version
    )


def load_keysig_prompt(version: str | None = None) -> str:
    version = version or prompt_registry.version_for("keysig")
    return (_PROMPT_DIR / "keysig.md").read_text(encoding="utf-8").replace(
        "{{promptVersion}}", version
    )


def parse_facts(raw: str) -> HeaderFacts:
    """严格解析模型输出；失败抛 `ValueError`（带截断原因）。"""
    if not raw or not raw.strip():
        raise ValueError("骨架返回为空")
    try:
        data = json.loads(raw)
    except json.JSONDecodeError as exc:
        raise ValueError(f"JSON 无法解析：{exc.msg}") from exc
    try:
        return HeaderFacts.model_validate(data)
    except ValidationError as exc:
        raise ValueError(f"结构不符：{exc.errors()[0].get('msg', '')}") from exc


def normalize_key(value: str) -> str:
    """把模型写的调号规范成 Guitar Pro 的名字：`Bb major` → `BbMajor`、`F# minor` → `F#Minor`。"""
    text = value.strip()
    match = re.match(r"^([A-Ga-g])([#b]?)\s*(major|minor)$", text)
    if not match:
        return text
    note = match.group(1).upper() + match.group(2)
    mode = "Major" if match.group(3).lower() == "major" else "Minor"
    return note + mode


def parse_key(raw: str) -> str | None:
    """严格解析调号回答；返回 Guitar Pro 名字（`BMajor`），没读到返回 None。"""
    if not raw or not raw.strip():
        return None
    try:
        facts = KeyFacts.model_validate(json.loads(raw))
    except (json.JSONDecodeError, ValidationError):
        return None
    if not facts.keySignature:
        return None
    return normalize_key(facts.keySignature)


def _image_input(crop: Crop) -> ImageInput:
    path = Path(crop.path)
    if not path.exists():
        raise FileNotFoundError(path)
    return ImageInput(path.read_bytes(), "image/png")


def read_header_facts(
    crop: Crop,
    provider: VisionProvider,
    *,
    call_id: str = "skeleton",
    page: int = 1,
    string_count: int = 4,
) -> tuple[HeaderFacts | None, str | None, dict]:
    """读首页头部。返回 `(facts, error, usage)`；失败时 `facts` 为 None，`error` 是原因。

    文件不存在时抛 `FileNotFoundError`（与原行为一致，由上层决定是否阻断）；
    模型失败或解析失败不抛，交给 L3 做分级兜底并记事件。`usage` 用于成本记账
    （骨架调用也要进预算闸，规格 §7）。
    """
    image = _image_input(crop)
    request = VisionRequest(
        call_id=call_id,
        prompt_prefix=load_header_prompt(),
        prompt_suffix=f"这是第 {page} 页第一个系统的头部；TAB 有 {string_count} 条线。",
        images=(image,),
        max_tokens=_SKELETON_MAX_TOKENS,
        thinking=False,
        prompt_version=prompt_registry.version_for("skeleton"),
        schema_version=SCHEMA_VERSION,
    )
    try:
        response = provider.read(request)
        return parse_facts(response.content), None, response.usage
    except (ProviderError, ValueError) as exc:
        return None, str(exc), {}


def read_key_facts(
    crop: Crop,
    provider: VisionProvider,
    *,
    call_id: str = "keysig",
) -> tuple[str | None, str | None, dict]:
    """调号窄图：只问"这张小图的调号是什么"。返回 `(key, error, usage)`。

    调号是骨架参数，必须在读小节之前定死。整页给模型看时它数不准升降号
    （打上花火五个升号读成 E 大调），所以这里是小图、单问题。
    """
    path = Path(crop.path)
    if not path.exists():
        return None, f"裁片不存在：{path}", {}
    request = VisionRequest(
        call_id=call_id,
        prompt_prefix=load_keysig_prompt(),
        prompt_suffix="这是第一个系统开头的谱号、调号、拍号区。",
        images=(ImageInput(path.read_bytes(), "image/png"),),
        max_tokens=_KEYSIG_MAX_TOKENS,
        thinking=False,
        prompt_version=prompt_registry.version_for("keysig"),
        schema_version=SCHEMA_VERSION,
    )
    try:
        response = provider.read(request)
        return parse_key(response.content), None, response.usage
    except ProviderError as exc:
        return None, str(exc), {}
